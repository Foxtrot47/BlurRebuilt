"""Compile the D3D11 build's generated shader sources to one SPIR-V library.

Inputs are the *.fx5.fx effects and *.dx11.hlsl built-ins under _work/build/gen.
Outputs: spirv/<hash>.spv (identical programs stored once) and index.json.

Fixed interface, shared with the Vulkan back end:
  descriptor set 0 = vertex stage, set 1 = pixel stage
  binding = b register, 32 + t register, 96 + s register, taken by name from the
    D3D11 twin that dump_dxbc.cpp reflected; constant offsets must agree
  varyings and vertex inputs: location from the HLSL semantic (LOCATIONS)
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import tempfile

from fx_to_hlsl import convert, convert_builtin

T_SHIFT, S_SHIFT = 32, 96
LOCATIONS = {"TEXCOORD": (0, 16), "COLOR": (16, 4), "POSITION": (20, 2), "NORMAL": (22, 2), "TANGENT": (24, 2),
             "BINORMAL": (26, 2), "BLENDWEIGHT": (28, 1), "BLENDINDICES": (29, 1), "PSIZE": (30, 1), "FOG": (31, 1)}
OP_DECORATE, OP_DECORATE_STRING, LOCATION, USER_SEMANTIC = 71, 5632, 30, 5635
OP_EXTENSION, OP_MEMBER_DECORATE_STRING = 10, 5633
OP_NAME, OP_MEMBER_NAME, OP_MEMBER_DECORATE, BINDING, OFFSET = 5, 6, 72, 33, 35
OP_TYPE_IMAGE, OP_TYPE_SAMPLER, OP_TYPE_POINTER, OP_VARIABLE = 25, 26, 32, 59


def location(semantic: str) -> int:
    name, index = re.fullmatch(r"(.*?)(\d*)", semantic.upper()).groups()
    if name not in LOCATIONS or int(index or 0) >= LOCATIONS[name][1]:
        raise ValueError(f"semantic {semantic} has no fixed location")
    return LOCATIONS[name][0] + int(index or 0)


def assign_locations(module: bytes, stage: str) -> bytes:
    """Replace DXC's declaration-order locations with the semantic table's."""
    words = list(struct.unpack(f"<{len(module) // 4}I", module))
    semantics, places, position = {}, {}, 5
    while position < len(words):
        count, op = words[position] >> 16, words[position] & 0xFFFF
        if op == OP_DECORATE and words[position + 2] == LOCATION:
            places[words[position + 1]] = position + 3
        elif op == OP_DECORATE_STRING and words[position + 2] == USER_SEMANTIC:
            raw = struct.pack(f"<{count - 3}I", *words[position + 3:position + count])
            semantics[words[position + 1]] = raw.split(b"\0")[0].decode()
        position += count
    for variable, place in places.items():
        semantic = semantics.get(variable, "")
        if stage == "vs" and semantic.upper() == "SV_POSITION":
            semantic = "POSITION0"  # an input sharing its struct with the output
        if semantic.upper().startswith("SV_") or not semantic:
            continue
        words[place] = location(semantic)
    # The names were only needed here. Shipping them would require two optional
    # GOOGLE device extensions.
    kept, position = words[:5], 5
    while position < len(words):
        count, op = words[position] >> 16, words[position] & 0xFFFF
        text = b""
        if op == OP_EXTENSION:
            text = struct.pack(f"<{count - 1}I", *words[position + 1:position + count]).split(b"\0")[0]
        if op not in (OP_DECORATE_STRING, OP_MEMBER_DECORATE_STRING) and not text.startswith(b"SPV_GOOGLE_"):
            kept += words[position:position + count]
        position += count
    return struct.pack(f"<{len(kept)}I", *kept)


def read_dxbc(path: Path) -> tuple[dict, dict, dict, dict]:
    """Return shader interfaces, effect uses and built-ins listed by dump_dxbc."""
    shaders, uses, builtins, runtime = {}, {}, {}, {}
    for line in path.read_text(encoding="utf-8").splitlines():
        kind, *field = line.split("\t")
        if kind == "shader":
            current = shaders[field[0]] = {"bind": {}, "const": {}}
        elif kind == "bind":
            current["bind"][field[0], field[3]] = int(field[1])
        elif kind == "const":
            current["const"][field[3]] = int(field[1])
        elif kind == "use":
            uses[field[0], field[1], int(field[2]), field[3]] = field[4]
        elif kind == "builtin":
            builtins[field[0]] = field[1]
        elif kind == "runtime":
            runtime[field[0]] = field[1]
    return shaders, uses, builtins, runtime


def match_interface(module: bytes, twin: dict) -> bytes:
    """Give resources the twin's registers and check its constant offsets."""
    words = list(struct.unpack(f"<{len(module) // 4}I", module))
    names, members, bindings, offsets, position = {}, {}, {}, {}, 5
    types, pointers, variables = {}, {}, {}
    while position < len(words):
        count, op = words[position] >> 16, words[position] & 0xFFFF
        operands = words[position + 1:position + count]
        text = lambda skip: struct.pack(f"<{len(operands) - skip}I", *operands[skip:]).split(b"\0")[0].decode()
        if op == OP_NAME:
            names[operands[0]] = text(1)
        elif op == OP_MEMBER_NAME:
            members[operands[0], operands[1]] = text(2)
        elif op == OP_DECORATE and operands[1] == BINDING:
            bindings[operands[0]] = position + 3
        elif op == OP_MEMBER_DECORATE and operands[2] == OFFSET:
            offsets[operands[0], operands[1]] = operands[3]
        elif op in (OP_TYPE_IMAGE, OP_TYPE_SAMPLER):
            types[operands[0]] = ("t", T_SHIFT) if op == OP_TYPE_IMAGE else ("s", S_SHIFT)
        elif op == OP_TYPE_POINTER:
            pointers[operands[0]] = operands[2]
        elif op == OP_VARIABLE:
            variables[operands[1]] = operands[0]
        position += count
    for variable, place in bindings.items():
        name = names[variable]
        kind, shift = types.get(pointers[variables[variable]], ("b", 0))
        register = twin["bind"].get((kind, re.sub(r"__(tex|state)$", "", name)))
        if register is None:
            raise ValueError(f"{kind} resource '{name}' is not in the D3D11 shader")
        words[place] = shift + register
    for member, offset in offsets.items():
        name = members.get(member, "")
        if name in twin["const"] and twin["const"][name] != offset:
            raise ValueError(f"constant '{name}' is at '{offset}', D3D11 has it at '{twin['const'][name]}'")
    found = {members.get(member, "") for member in offsets}
    missing = [name for name in twin["const"] if name not in found]
    if missing:
        raise ValueError(f"constant '{missing[0]}' is missing")
    return struct.pack(f"<{len(words)}I", *words)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--gen", required=True, type=Path, help="_work/build/gen")
    parser.add_argument("--sdk", required=True, type=Path)
    parser.add_argument("--include", action="append", default=[], type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--dxbc", required=True, type=Path, help="output of vulkan_dump_dxbc")
    parser.add_argument("--jobs", type=int, default=6)
    args = parser.parse_args()
    dxc, validator = (str(args.sdk / "Bin" / name) for name in ("dxc.exe", "spirv-val.exe"))
    library = args.out / "spirv"
    library.mkdir(parents=True, exist_ok=True)
    temporary = Path(tempfile.mkdtemp(dir=args.out))

    shaders, uses, native, runtime = read_dxbc(args.dxbc)
    twins: dict[str, str] = {}  # program -> D3D11 shader
    index = {"effects": {}, "builtins": {}}
    programs: dict[str, tuple[str, str, str]] = {}  # hash -> stage, entry, HLSL

    def request(text: str, stage: str, entry: str, twin: str) -> str:
        key = hashlib.sha1(f"{stage}\0{entry}\0{twin}\0{text}".encode()).hexdigest()
        twins[key] = twin
        programs[key] = (stage, entry, text)
        return key

    failures = []
    effects = args.gen / "fx11" / "effects"
    for path in sorted(effects.rglob("*.fx5.fx")):
        name = path.relative_to(effects).as_posix()[:-len(".fx5.fx")]
        try:
            text, passes = convert(path.read_text(encoding="utf-8", errors="replace"))
        except ValueError as error:
            failures.append((name, str(error)))
            continue
        entries, order = [], {}
        for technique, label, vertex, pixel in passes:
            number = order[technique] = order.get(technique, -1) + 1
            entry = {"technique": technique, "pass": label}
            for stage, function in (("vs", vertex), ("ps", pixel)):
                twin = uses.get((name.removesuffix(".retail"), technique, number, stage))
                entry[stage] = request(text, stage, function, twin) if function and twin else None
                if function and not twin:
                    failures.append((f"{name} {technique} {number}", f"{stage} has no D3D11 twin"))
            entries.append(entry)
        index["effects"][name] = entries
    builtins = args.gen / "dx11_builtins"
    for path in sorted(builtins.rglob("*.dx11.hlsl")):
        name = path.relative_to(builtins).as_posix()[:-len(".dx11.hlsl")]
        stage = "ps" if path.name.lower().startswith("ps") else "vs"
        index["builtins"][name] = request(convert_builtin(path.read_text(encoding="utf-8"), stage), stage, "main", native[name])

    # Shaders the game compiles itself are already plain HLSL: <name>.<stage>.<entry>.
    for name, twin in runtime.items():
        _, stage, entry = name.split(".")
        request((args.gen / "vulkan" / "runtime" / f"{name}.hlsl").read_text(encoding="utf-8"), stage, entry, twin)

    def build(item):
        key, (stage, entry, text) = item
        source, output = temporary / f"{key}.hlsl", temporary / f"{key}.spv"
        source.write_text(text, encoding="utf-8")
        command = [dxc, "-spirv", "-HV", "2016", "-Zpr", "-T", f"{stage}_6_0", "-E", entry, "-Wno-everything",
                   "-fspv-target-env=vulkan1.3", "-fspv-reflect", "-fvk-use-dx-layout",
                   "-fvk-t-shift", str(T_SHIFT), "all", "-fvk-s-shift", str(S_SHIFT), "all",
                   "-fvk-auto-shift-bindings", "-auto-binding-space", "0" if stage == "vs" else "1"]
        if stage == "vs":
            command += ["-DBLUR_VERTEX_STAGE=1"]
        for include in args.include:
            command += ["-I", str(include)]
        result = subprocess.run(command + ["-Fo", str(output), str(source)], capture_output=True, text=True)
        if result.returncode:
            return key, None, result.stderr
        try:
            output.write_bytes(match_interface(assign_locations(output.read_bytes(), stage), shaders[twins[key]]))
        except ValueError as error:
            return key, None, str(error)
        check = subprocess.run([validator, "--target-env", "vulkan1.3", "--scalar-block-layout", str(output)],
                               capture_output=True, text=True)
        if check.returncode:
            return key, None, "validator: " + check.stdout + check.stderr
        module = output.read_bytes()
        digest = hashlib.sha1(module).hexdigest()
        (library / f"{digest}.spv").write_bytes(module)
        source.unlink(), output.unlink()
        return key, digest, ""

    # A program's key covers its converted text; the stamp covers this tool and DXC.
    stamp = hashlib.sha1(Path(__file__).read_bytes() + dxc.encode()).hexdigest()
    for include in args.include:
        for header in sorted(include.rglob("*.h")):
            stamp = hashlib.sha1(stamp.encode() + header.read_bytes()).hexdigest()
    cache_path = args.out / "cache.json"
    cache = json.loads(cache_path.read_text(encoding="utf-8")) if cache_path.exists() else {}
    known = cache.get("programs", {}) if cache.get("stamp") == stamp else {}
    modules = {key: known[key] for key in programs
               if key in known and (library / f"{known[key]}.spv").exists()}
    pending = [(key, program) for key, program in programs.items() if key not in modules]
    with ThreadPoolExecutor(args.jobs) as pool:
        for key, digest, error in pool.map(build, pending):
            modules[key] = digest
            if error:
                failures.append((f"{programs[key][0]} {programs[key][1]} {temporary / key}.hlsl", error))
    cache_path.write_text(json.dumps({"stamp": stamp, "programs": {k: v for k, v in modules.items() if v}}), encoding="utf-8")
    for entries in index["effects"].values():
        for entry in entries:
            entry["vs"], entry["ps"] = modules.get(entry["vs"]), modules.get(entry["ps"])
    index["builtins"] = {name: modules[key] for name, key in index["builtins"].items()}
    # The run-time lookup: D3D11 bytecode key -> SPIR-V module.
    lookup: dict[str, str] = {}
    for key, digest in modules.items():
        if digest and lookup.setdefault(twins[key], digest) != digest:
            index.setdefault("ambiguous", []).append([twins[key], lookup[twins[key]], digest])
    (args.out / "shaders.txt").write_text("".join(f"{a} {b}\n" for a, b in sorted(lookup.items())), encoding="utf-8", newline="\n")
    print(f"D3D11 shaders with a SPIR-V twin: {len(lookup)} of {len(shaders)}; more than one candidate: {len(index.get('ambiguous', []))}")
    (args.out / "index.json").write_text(json.dumps(index, indent=1), encoding="utf-8")
    for leftover in temporary.glob("*"):
        if not failures:
            leftover.unlink()
    if not failures:
        temporary.rmdir()
    print(f"SPIR-V: {len(index['effects'])} effects, {len(index['builtins'])} built-ins, {len(programs)} programs ({len(pending)} compiled), "
          f"{len({m for m in modules.values() if m})} unique modules, {len(failures)} failed")
    reasons: dict[str, list] = {}
    for name, error in failures:
        match = re.search(r"error: (.*)", error)
        reasons.setdefault(re.sub(r"'[^']*'", "X", match[1] if match else error[:160]), []).append((name, error))
    for reason, items in sorted(reasons.items(), key=lambda x: -len(x[1]))[:12]:
        print(f"{len(items)}x {reason}\n    {items[0][0]}\n    " + items[0][1][:500].replace("\n", "\n    "))
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
