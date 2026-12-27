"""Write base classes that implement every ID3D11Device(Context) method as "not provided".

The layer overrides what the engine calls; anything else reports its name once
instead of failing silently. Generated from the installed SDK header.
"""

import argparse
from pathlib import Path
import re


def methods(source: str, name: str) -> tuple[str, list[tuple[str, str, str]]]:
    body = re.search(r'MIDL_INTERFACE\("[^"]+"\)\s*' + name + r" : public (\w+)\s*\{(.*?)\n    \};", source, re.S)
    found = re.findall(r"virtual\s+([\w ]+?\s*\*?)\s*STDMETHODCALLTYPE\s+(\w+)\s*\((.*?)\)\s*=\s*0;", body[2], re.S)
    strip = lambda text: re.sub(r"\s+", " ", re.sub(r"/\*.*?\*/|_\w+_(?:\((?:[^()]|\([^()]*\))*\))?(?=\s)", "", text, flags=re.S)).strip()
    return body[1], [(result.strip(), method, strip(arguments)) for result, method, arguments in found]


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--header", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()
    source = args.header.read_text(encoding="latin-1")
    text = ["#pragma once", "#include <d3d11.h>", "namespace Display { namespace Vulkan {",
            "void ReportMissing(const char* method);", ""]
    for name, base in (("ID3D11Device", "C_DeviceStubs"), ("ID3D11DeviceContext", "C_ContextStubs")):
        text.append(f"class {base} : public {name}\n{{\npublic:")
        for result, method, arguments in methods(source, name)[1]:
            arguments = "" if arguments == "void" else arguments
            value = {"void": "", "HRESULT": " return E_NOTIMPL;"}.get(result, " return {};")
            text.append(f'    {result} STDMETHODCALLTYPE {method}({arguments}) override '
                        f'{{ static bool once = (ReportMissing("{name}::{method}"), true); (void)once;{value} }}')
        text.append("};\n")
    text.append("} }")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text("\n".join(text) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
