"""Convert a generated FX5 effect (tools/dx11_fxcompile) to HLSL that DXC accepts.

The input is the *.fx5.fx text the D3D11 build already produces, so both back
ends share one preprocessed source. Only syntax that DXC removed is rewritten:
FX9 samplers and tex* intrinsics, annotations, techniques and legacy semantics.
"""

from __future__ import annotations

import re

PRELUDE = """
struct BlurSampler2D { Texture2D<float4> t; SamplerState s; };
struct BlurSampler3D { Texture3D<float4> t; SamplerState s; };
struct BlurSamplerCUBE { TextureCube<float4> t; SamplerState s; };
BlurSampler2D BlurMake2D(Texture2D<float4> t, SamplerState s) { BlurSampler2D r; r.t = t; r.s = s; return r; }
BlurSampler3D BlurMake3D(Texture3D<float4> t, SamplerState s) { BlurSampler3D r; r.t = t; r.s = s; return r; }
BlurSamplerCUBE BlurMakeCUBE(TextureCube<float4> t, SamplerState s) { BlurSamplerCUBE r; r.t = t; r.s = s; return r; }
#ifdef BLUR_VERTEX_STAGE
#define BLUR_SAMPLE(c) s.t.SampleLevel(s.s, c, 0)
#define BLUR_BIAS(c, b) s.t.SampleLevel(s.s, c, b)
#else
#define BLUR_SAMPLE(c) s.t.Sample(s.s, c)
#define BLUR_BIAS(c, b) s.t.SampleBias(s.s, c, b)
#endif
// Shared material code also names the implicit-derivative forms in vertex
// shaders, where they are unreachable but must still compile.
float4 BlurTex2Dbias(BlurSampler2D s, float4 c) { return BLUR_BIAS(c.xy, c.w); }
float4 BlurTexCUBEbias(BlurSamplerCUBE s, float4 c) { return BLUR_BIAS(c.xyz, c.w); }
float4 BlurTex2D(BlurSampler2D s, float2 c) { return BLUR_SAMPLE(c); }
float4 BlurTex3D(BlurSampler3D s, float3 c) { return BLUR_SAMPLE(c); }
float4 BlurTexCUBE(BlurSamplerCUBE s, float3 c) { return BLUR_SAMPLE(c); }
float4 BlurTex2Dlod(BlurSampler2D s, float4 c) { return s.t.SampleLevel(s.s, c.xy, c.w); }
float4 BlurTex3Dlod(BlurSampler3D s, float4 c) { return s.t.SampleLevel(s.s, c.xyz, c.w); }
float4 BlurTexCUBElod(BlurSamplerCUBE s, float4 c) { return s.t.SampleLevel(s.s, c.xyz, c.w); }
"""

ENTRY = re.compile(r"Set(Vertex|Pixel)Shader\(CompileShader\((\w+), (\w+)\(\)\)\)")
TECHNIQUE = re.compile(r"\btechnique11\s+(\w+)\s*(?:<[^>]*>)?\s*\{")
PASS = re.compile(r"\bpass\s+(\w+)\s*\{([^{}]*)\}")
KIND = {"texture": "2D", "texture2d": "2D", "texture3d": "3D", "texturecube": "CUBE"}
TEXTURE = {"2D": "Texture2D<float4>", "3D": "Texture3D<float4>", "CUBE": "TextureCube<float4>"}


def _block_end(source: str, start: int) -> int:
    depth, end = 1, start
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return end


def passes(source: str) -> list[tuple[str, str, str, str]]:
    """Return (technique, pass, vertex entry, pixel entry) in authored order."""
    result = []
    for match in TECHNIQUE.finditer(source):
        body = source[match.end():_block_end(source, match.end())]
        for item in PASS.finditer(body):
            entry = {stage: name for stage, _, name in ENTRY.findall(item[2])}
            result.append((match[1], item[1], entry.get("Vertex", ""), entry.get("Pixel", "")))
    return result


def _strip_annotations(source: str) -> str:
    # An annotation list is `< type name = value ; ... >`; comparisons never contain `;`
    # after an assignment inside angle brackets, and string values may contain < and >.
    return re.sub(r'<\s*(?:(?:string|bool|int|float\d?|half\d?)\s+\w+\s*=\s*(?:"[^"]*"|[^;"<>]*)\s*;\s*)+>', "", source)


def _legacy_semantics(source: str, vertex: set[str], pixel: set[str]) -> str:
    def rename(text: str, table: dict[str, str]) -> str:
        def one(match: re.Match[str]) -> str:
            base, index = re.fullmatch(r"([A-Za-z_]+?)(\d*)", match[2]).groups()
            new = table.get(base.upper())
            if not new:
                return match[0]
            return match[1] + new + (index or "0" if new == "SV_Target" else "")
        return re.sub(r"(:\s*)([A-Za-z_]\w*)(?=\s*[;,){])", one, text)

    outputs = {"COLOR": "SV_Target", "DEPTH": "SV_Depth"}
    position = {"POSITION": "SV_Position", "VPOS": "SV_Position"}
    for entries, table in ((vertex, position), (pixel, outputs)):
        for entry in entries:
            head = re.search(r"\b(\w+)\s+" + re.escape(entry) + r"\s*\(([^)]*)\)\s*(:\s*\w+)?\s*\{", source)
            if not head:
                raise ValueError(f"entry point {entry} not found")
            if head[3]:
                source = source[:head.start(3)] + rename(head[3] + "{", table)[:-1] + source[head.end(3):]
            structs = [(head[1], table)]
            if entries is pixel:
                structs += [(name, position) for name in re.findall(r"\b([A-Za-z_]\w*)\s+\w+\s*(?:,|$)", head[2])]
            for name, names in structs:
                body = re.search(r"\bstruct\s+" + re.escape(name) + r"\s*\{([^{}]*)\}", source)
                if body:
                    source = source[:body.start(1)] + rename(body[1], names) + source[body.end(1):]
    return source


def _sampler_parameters(source: str) -> str:
    # A `sampler` parameter takes the dimension its function samples it with, and
    # gets its own name: some share the name of a global sampler.
    header = re.compile(r"\([^(){};]*\bsampler(?:2D|3D|CUBE)?\s+\w+[^(){};]*\)\s*(?::\s*\w+\s*)?\{")
    position = 0
    while match := header.search(source, position):
        text = source[match.start():_block_end(source, match.end())]
        for declared, name in re.findall(r"\bsampler(2D|3D|CUBE)?\s+(\w+)", match[0]):
            use = re.search(r"\btex(2D|3D|CUBE)\w*\s*\(\s*" + name + r"\b", text)
            kind = declared or (use[1] if use else "2D")
            text = re.sub(r"\b" + name + r"\b", name + "__arg", text)
            text = re.sub(r"\bsampler(?:2D|3D|CUBE)?\s+" + name + "__arg", f"BlurSampler{kind} {name}__arg", text, count=1)
        source = source[:match.start()] + text + source[_block_end(source, match.end()):]
        position = match.start() + len(text)
    return source


def convert(source: str) -> tuple[str, list[tuple[str, str, str, str]]]:
    entries = passes(source)
    for match in reversed(list(TECHNIQUE.finditer(source))):
        source = source[:match.start()] + source[_block_end(source, match.end()):]
    source = _strip_annotations(source)

    # `texture` names no dimension: take it from how its sampler is used.
    used = {m[2]: m[1] for m in re.finditer(r"\btex(2D|3D|CUBE)\w*\s*\(\s*(\w+)", source)}
    inferred = {}
    for match in re.finditer(r"\bsampler(2D|3D|CUBE)?\s+(\w+)\s*=\s*sampler_state\s*\{([^{}]*)\}", source):
        name = re.search(r"\btexture\s*=\s*[<(]?\s*(\w+)", match[3], re.IGNORECASE)
        if name and (match[1] or match[2] in used):
            inferred[name[1]] = match[1] or used[match[2]]
    kinds: dict[str, str] = {}

    def texture(match: re.Match[str]) -> str:
        kind = match[1].lower()
        kinds[match[2]] = inferred.get(match[2], "2D") if kind == "texture" else KIND[kind]
        return ""

    source = re.sub(r"\b(texture(?:2D|3D|CUBE)?)\s+(\w+)\s*;", texture, source, flags=re.IGNORECASE)
    samplers: dict[str, str] = {}

    def sampler(match: re.Match[str]) -> str:
        name = re.search(r"\btexture\s*=\s*[<(]?\s*(\w+)", match[2], re.IGNORECASE)
        if not name or name[1] not in kinds:
            raise ValueError(f"sampler {match[1]} has no known texture")
        samplers[match[1]] = kinds[name[1]]
        # fxc gives each sampler its own texture register, named after the sampler.
        return f"{TEXTURE[kinds[name[1]]]} {match[1]}__tex; SamplerState {match[1]}__state;"

    source = re.sub(r"\bsampler(?:2D|3D|CUBE)?\s+(\w+)\s*=\s*sampler_state\s*\{([^{}]*)\}\s*;", sampler, source)

    source = _sampler_parameters(source)
    source = re.sub(r"\btex(2D|3D|CUBE)(lod|bias)?\s*\(", lambda m: f"BlurTex{m[1]}{m[2] or ''}(", source)
    for name, kind in samplers.items():
        source = re.sub(r"\b" + name + r"\b", f"BlurMake{kind}({name}__tex, {name}__state)", source)
    source = _legacy_semantics(source, {e[2] for e in entries if e[2]}, {e[3] for e in entries if e[3]})
    return PRELUDE + source, entries


def convert_builtin(source: str, stage: str) -> str:
    """Convert a built-in *.dx11.hlsl program, whose samplers carry s registers."""
    source = re.sub(r"(?m)^\s*#line[^\n]*$", "", source)
    used = {m[2]: m[1] for m in re.finditer(r"\btex(2D|3D|CUBE)\w*\s*\(\s*(\w+)", source)}
    globals_: dict[str, str] = {}

    def declare(match: re.Match[str]) -> str:
        kind = match[1] or used.get(match[2], "2D")
        globals_[match[2]] = kind
        return (f"{TEXTURE[kind]} {match[2]}__tex : register(t{match[3]});\n"
                f"SamplerState {match[2]}__state : register(s{match[3]});")

    source = re.sub(r"\b(?:uniform\s+)?sampler(2D|3D|CUBE)?\s+(\w+)\s*:\s*register\s*\(\s*s(\d+)\s*\)\s*;",
                    declare, source)

    # DXC wants packoffset members in ascending order; the offsets stay as authored.
    def ordered(match: re.Match[str]) -> str:
        members = re.findall(r"[^;]+;", match[2])
        members.sort(key=lambda text: int(re.search(r"packoffset\(c(\d+)\)", text)[1]))
        return match[1] + "".join(members) + "\n}"

    source = re.sub(r"(cbuffer LegacyConstants\d+ : register\(b\d+\) \{)([^}]*)\}", ordered, source)
    source = _sampler_parameters(source)
    source = re.sub(r"\btex(2D|3D|CUBE)(lod|bias)?\s*\(", lambda m: f"BlurTex{m[1]}{m[2] or ''}(", source)
    for name, kind in globals_.items():
        source = re.sub(r"\b" + name + r"\b", f"BlurMake{kind}({name}__tex, {name}__state)", source)
    # VFACE is a float sign; fxc reads it from SV_IsFrontFace as +1 or -1.
    face = re.search(r"\bmain\s*\([^)]*\bfloat\s+(\w+)\s*:\s*VFACE\s*\)\s*\{", source)
    if face:
        head = re.sub(r"\bfloat\s+\w+\s*:\s*VFACE", f"bool {face[1]}__front : SV_IsFrontFace", face[0])
        source = (source[:face.start()] + head + f" float {face[1]} = {face[1]}__front ? 1.0f : -1.0f;" +
                  source[face.end():])
        source = re.sub(r"(\bfloat\s+\w+)\s*:\s*VFACE", r"\1", source)
    entry = {"main"}
    return PRELUDE + _legacy_semantics(source, entry if stage == "vs" else set(), entry if stage == "ps" else set())
