// [Blur2PC][Vulkan] List every shader in the D3D11 effects and built-ins with
// its bytecode hash, resource registers and constant offsets, so that
// compile_spirv.py can give the SPIR-V twin the same interface.
// Usage: dump_dxbc <_work/build/gen> <out.txt>
#include "Display/Device/D3D11/D3D11HDRShaders.h"
#include "Display/Device/Vulkan/ShaderKey.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <d3dx11effect.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <unordered_set>
#include <vector>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

static std::unordered_set<unsigned long long> g_written;
static void Reflect(FILE* out, unsigned long long key, const void* code, size_t bytes)
{
    if (!g_written.insert(key).second) return;
    ComPtr<ID3D11ShaderReflection> reflection;
    if (FAILED(D3DReflect(code, bytes, __uuidof(ID3D11ShaderReflection), &reflection))) { fprintf(out, "bad\t%016llx\n", key); return; }
    D3D11_SHADER_DESC desc; reflection->GetDesc(&desc);
    fprintf(out, "shader\t%016llx\n", key);
    for (UINT i = 0; i < desc.BoundResources; ++i)
    {
        D3D11_SHADER_INPUT_BIND_DESC bind; reflection->GetResourceBindingDesc(i, &bind);
        fprintf(out, "bind\t%c\t%u\t%u\t%s\n", bind.Type == D3D_SIT_CBUFFER ? 'b' : bind.Type == D3D_SIT_SAMPLER ? 's' : bind.Type == D3D_SIT_TEXTURE ? 't' : '?', bind.BindPoint, bind.BindCount, bind.Name);
    }
    for (UINT i = 0; i < desc.ConstantBuffers; ++i)
    {
        ID3D11ShaderReflectionConstantBuffer* buffer = reflection->GetConstantBufferByIndex(i);
        D3D11_SHADER_BUFFER_DESC info; buffer->GetDesc(&info);
        for (UINT v = 0; v < info.Variables; ++v)
        {
            D3D11_SHADER_VARIABLE_DESC variable; buffer->GetVariableByIndex(v)->GetDesc(&variable);
            if (variable.uFlags & D3D_SVF_USED) fprintf(out, "const\t%s\t%u\t%u\t%s\n", info.Name, variable.StartOffset, variable.Size, variable.Name);
        }
    }
}

int main(int argc, char** argv)
{
    if (argc != 3) { puts("usage: dump_dxbc <gen> <out>"); return 2; }
    ComPtr<ID3D11Device> device;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr))) return 1;
    FILE* out = fopen(argv[2], "wb"); if (!out) return 1;
    unsigned effects = 0, failed = 0, builtins = 0;
    const fs::path root = fs::path(argv[1]) / "fx11" / "effects", native = fs::path(argv[1]) / "dx11_builtins";
    for (const auto& item : fs::recursive_directory_iterator(root))
    {
        if (item.path().extension() != ".fxo") continue;
        ++effects;
        ComPtr<ID3DX11Effect> effect; D3DX11_EFFECT_DESC desc;
        if (FAILED(D3DX11CreateEffectFromFile(item.path().c_str(), 0, device.Get(), &effect)) || FAILED(effect->GetDesc(&desc)))
        { printf("cannot load %s\n", item.path().string().c_str()); ++failed; continue; }
        const std::string name = fs::relative(item.path(), root).replace_extension().generic_string();
        for (UINT t = 0; t < desc.Techniques; ++t)
        {
            ID3DX11EffectTechnique* technique = effect->GetTechniqueByIndex(t);
            D3DX11_TECHNIQUE_DESC techniqueDesc; technique->GetDesc(&techniqueDesc);
            for (UINT p = 0; p < techniqueDesc.Passes; ++p)
                for (int pixel = 0; pixel < 2; ++pixel)
                {
                    D3DX11_PASS_SHADER_DESC shader = {}; D3DX11_EFFECT_SHADER_DESC code = {};
                    ID3DX11EffectPass* pass = technique->GetPassByIndex(p);
                    if (FAILED(pixel ? pass->GetPixelShaderDesc(&shader) : pass->GetVertexShaderDesc(&shader)) || !shader.pShaderVariable->IsValid() ||
                        FAILED(shader.pShaderVariable->GetShaderDesc(shader.ShaderIndex, &code)) || !code.BytecodeLength) continue;
                    const unsigned long long key = Display::Vulkan::ShaderKey(code.pBytecode, code.BytecodeLength);
                    fprintf(out, "use\t%s\t%s\t%u\t%s\t%016llx\n", name.c_str(), techniqueDesc.Name, p, pixel ? "ps" : "vs", key);
                    Reflect(out, key, code.pBytecode, code.BytecodeLength);
                }
        }
    }
    for (const auto& item : fs::recursive_directory_iterator(native))
    {
        if (item.path().extension() != ".cso") continue;
        ++builtins;
        std::ifstream file(item.path(), std::ios::binary);
        const std::vector<char> code((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        const unsigned long long key = Display::Vulkan::ShaderKey(code.data(), code.size());
        fprintf(out, "builtin\t%s\t%016llx\n", fs::relative(item.path(), native).replace_extension().generic_string().c_str(), key);
        Reflect(out, key, code.data(), code.size());
    }
    // The game compiles its HDR presenter at run time (D3D11HDROutput.h). Same
    // source, same call, same d3dcompiler, so the bytecode key is the same.
    fs::create_directories(fs::path(argv[1]) / "vulkan" / "runtime");
    for (int pixel = 0; pixel < 2; ++pixel)
    {
        ComPtr<ID3DBlob> code, errors; const char* entry = pixel ? "PS" : "VS";
        if (FAILED(D3DCompile(Display::D3D11::HDRPresentShader, strlen(Display::D3D11::HDRPresentShader), "HDRPresent", nullptr, nullptr, entry, pixel ? "ps_4_0" : "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors))) { ++failed; continue; }
        const unsigned long long key = Display::Vulkan::ShaderKey(code->GetBufferPointer(), code->GetBufferSize());
        const std::string name = std::string("HDRPresent.") + (pixel ? "ps" : "vs") + "." + entry;
        fprintf(out, "runtime\t%s\t%016llx\n", name.c_str(), key);
        Reflect(out, key, code->GetBufferPointer(), code->GetBufferSize());
        std::ofstream(fs::path(argv[1]) / "vulkan" / "runtime" / (name + ".hlsl"), std::ios::binary) << Display::D3D11::HDRPresentShader;
    }
    fclose(out);
    printf("%u effects (%u failed), %u built-ins, %zu unique shaders\n", effects, failed, builtins, g_written.size());
    return failed ? 1 : 0;
}
