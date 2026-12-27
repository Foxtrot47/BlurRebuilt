"""Compile the D3D11 build's generated shader sources to one SPIR-V library.

Inputs are the *.fx5.fx effects and *.dx11.hlsl built-ins under _work/build/gen.
Outputs: spirv/<hash>.spv (identical programs stored once) and index.json.

Fixed interface, shared with the Vulkan back end:
  descriptor set 0 = vertex stage, set 1 = pixel stage
  binding = b register, 32 + t register, 96 + s register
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


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--gen", required=True, type=Path, help="_work/build/gen")
    parser.add_argument("--sdk", required=True, type=Path)
    parser.add_argument("--include", action="append", default=[], type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--jobs", type=int, default=6)
    args = parser.parse_args()
    dxc, validator = (str(args.sdk / "Bin" / name) for name in ("dxc.exe", "spirv-val.exe"))
    library = args.out / "spirv"
    library.mkdir(parents=True, exist_ok=True)
    temporary = Path(tempfile.mkdtemp(dir=args.out))

    index = {"effects": {}, "builtins": {}}
    programs: dict[tuple[str, str, str], str] = {}  # (source hash, stage, entry) -> hlsl text

    def request(text: str, stage: str, entry: str) -> str:
        key = hashlib.sha1(f"{stage}\0{entry}\0{text}".encode()).hexdigest()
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
        index["effects"][name] = [
            {"technique": t, "pass": p, "vs": request(text, "vs", v) if v else None,
             "ps": request(text, "ps", x) if x else None} for t, p, v, x in passes]
    builtins = args.gen / "dx11_builtins"
    for path in sorted(builtins.rglob("*.dx11.hlsl")):
        name = path.relative_to(builtins).as_posix()[:-len(".dx11.hlsl")]
        stage = "ps" if path.name.lower().startswith("ps") else "vs"
        index["builtins"][name] = request(convert_builtin(path.read_text(encoding="utf-8"), stage), stage, "main")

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
            output.write_bytes(assign_locations(output.read_bytes(), stage))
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
