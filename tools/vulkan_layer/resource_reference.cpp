// [Blur2PC][Vulkan] Run the same D3D11 resource calls on Microsoft's D3D11 and
// on the Vulkan layer, and compare every byte read back. Exit code 0 = equal.
#include "Display/Device/Vulkan/VulkanLayer.h"
#include <cstdio>
#include <map>
#include <string>
#include <thread>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
typedef std::vector<unsigned char> C_Bytes;
typedef std::map<std::string, C_Bytes> C_Results;

static C_Bytes Pattern(size_t bytes, unsigned seed)
{
    C_Bytes data(bytes);
    for (auto& value : data) { seed = seed * 1664525u + 1013904223u; value = (unsigned char)(seed >> 24); }
    return data;
}
static UINT BlockBytes(DXGI_FORMAT format, UINT& block) { const auto* f = Display::Vulkan::FindFormat(format); block = f->blockSize; return f->blockBytes; }

static C_Bytes Read(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Resource* resource, UINT subresource)
{
    D3D11_RESOURCE_DIMENSION type; resource->GetType(&type);
    ComPtr<ID3D11Resource> staging; UINT width, height, depth = 1; DXGI_FORMAT format;
    if (type == D3D11_RESOURCE_DIMENSION_BUFFER)
    {
        D3D11_BUFFER_DESC desc; static_cast<ID3D11Buffer*>(resource)->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = desc.MiscFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Buffer> buffer; if (FAILED(device->CreateBuffer(&desc, nullptr, &buffer))) return {};
        context->CopyResource(buffer.Get(), resource);
        D3D11_MAPPED_SUBRESOURCE mapped; if (FAILED(context->Map(buffer.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return {};
        C_Bytes result((unsigned char*)mapped.pData, (unsigned char*)mapped.pData + desc.ByteWidth);
        context->Unmap(buffer.Get(), 0); return result;
    }
    UINT level;
    if (type == D3D11_RESOURCE_DIMENSION_TEXTURE2D)
    {
        D3D11_TEXTURE2D_DESC desc; static_cast<ID3D11Texture2D*>(resource)->GetDesc(&desc); level = subresource % desc.MipLevels;
        width = desc.Width; height = desc.Height; format = desc.Format;
        desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.MiscFlags &= D3D11_RESOURCE_MISC_TEXTURECUBE; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> texture; if (FAILED(device->CreateTexture2D(&desc, nullptr, &texture))) return {}; staging = texture;
    }
    else
    {
        D3D11_TEXTURE3D_DESC desc; static_cast<ID3D11Texture3D*>(resource)->GetDesc(&desc); level = subresource;
        width = desc.Width; height = desc.Height; depth = std::max(1u, desc.Depth >> level); format = desc.Format;
        desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture3D> texture; if (FAILED(device->CreateTexture3D(&desc, nullptr, &texture))) return {}; staging = texture;
    }
    context->CopySubresourceRegion(staging.Get(), subresource, 0, 0, 0, resource, subresource, nullptr);
    D3D11_MAPPED_SUBRESOURCE mapped; if (FAILED(context->Map(staging.Get(), subresource, D3D11_MAP_READ, 0, &mapped))) return {};
    UINT block; const UINT bytes = BlockBytes(format, block);
    const UINT row = (std::max(1u, width >> level) + block - 1) / block * bytes, rows = (std::max(1u, height >> level) + block - 1) / block;
    C_Bytes result;
    for (UINT z = 0; z < depth; ++z) for (UINT y = 0; y < rows; ++y)
    { const unsigned char* from = (unsigned char*)mapped.pData + size_t(z) * mapped.DepthPitch + size_t(y) * mapped.RowPitch; result.insert(result.end(), from, from + row); }
    context->Unmap(staging.Get(), subresource);
    return result;
}

static C_Results Run(ID3D11Device* device)
{
    C_Results results;
    ComPtr<ID3D11DeviceContext> context; device->GetImmediateContext(&context);
    const auto keep = [&](const std::string& name, ID3D11Resource* resource, UINT subresource) { results[name] = resource ? Read(device, context.Get(), resource, subresource) : C_Bytes(); };
    const auto texture = [&](UINT w, UINT h, UINT levels, UINT layers, DXGI_FORMAT format, UINT bind, UINT misc, bool data)
    {
        D3D11_TEXTURE2D_DESC desc = {w, h, levels, layers, format, {1, 0}, D3D11_USAGE_DEFAULT, bind, 0, misc};
        std::vector<C_Bytes> memory; std::vector<D3D11_SUBRESOURCE_DATA> initial;
        for (UINT i = 0; data && i < levels * layers; ++i)
        {
            UINT block; const UINT bytes = BlockBytes(format, block), mip = i % levels;
            const UINT pitch = (std::max(1u, w >> mip) + block - 1) / block * bytes + 12, rows = (std::max(1u, h >> mip) + block - 1) / block; // padded rows
            memory.push_back(Pattern(size_t(pitch) * rows, i * 77 + w)); initial.push_back({memory.back().data(), pitch, pitch * rows});
        }
        ComPtr<ID3D11Texture2D> created; device->CreateTexture2D(&desc, data ? initial.data() : nullptr, &created); return created;
    };

    const DXGI_FORMAT formats[] = {DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_A8_UNORM, DXGI_FORMAT_R8G8_UNORM, DXGI_FORMAT_B5G6R5_UNORM, DXGI_FORMAT_R10G10B10A2_UNORM,
        DXGI_FORMAT_R16G16B16A16_UNORM, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_BC1_UNORM, DXGI_FORMAT_BC2_UNORM, DXGI_FORMAT_BC3_TYPELESS, DXGI_FORMAT_B8G8R8A8_TYPELESS};
    for (DXGI_FORMAT format : formats)
    {
        // Integer-like patterns only: NaN bit patterns need not survive a copy.
        auto created = texture(52, 36, 4, 1, format, D3D11_BIND_SHADER_RESOURCE, 0, true);
        for (UINT level = 0; level < 4; ++level) keep("format " + std::to_string(format) + " mip " + std::to_string(level), created.Get(), level);
    }
    auto cube = texture(16, 16, 3, 6, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_TEXTURECUBE, true);
    for (UINT i : {0u, 5u, 17u}) keep("cube " + std::to_string(i), cube.Get(), i);

    const C_Bytes volume = Pattern(9 * 7 * 5 * 4, 5);
    D3D11_TEXTURE3D_DESC volumeDesc = {9, 7, 5, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    const D3D11_SUBRESOURCE_DATA volumeData = {volume.data(), 9 * 4, 9 * 7 * 4};
    ComPtr<ID3D11Texture3D> solid; device->CreateTexture3D(&volumeDesc, &volumeData, &solid);
    const C_Bytes patch = Pattern(4096, 9);
    const D3D11_BOX volumeBox = {2, 1, 1, 6, 4, 3}; context->UpdateSubresource(solid.Get(), 0, &volumeBox, patch.data(), 20, 100);
    keep("volume with a boxed update", solid.Get(), 0);

    auto target = texture(64, 48, 3, 1, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, false);
    keep("new texture is zero", target.Get(), 1);
    const D3D11_BOX box = {5, 6, 0, 37, 20, 1}; context->UpdateSubresource(target.Get(), 0, &box, patch.data(), 140, 0);
    auto other = texture(64, 48, 3, 1, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, 0, true);
    const D3D11_BOX from = {3, 4, 0, 19, 14, 1}; context->CopySubresourceRegion(target.Get(), 0, 40, 30, 0, other.Get(), 0, &from);
    context->CopySubresourceRegion(target.Get(), 1, 0, 0, 0, other.Get(), 1, nullptr);
    keep("boxed update and copy", target.Get(), 0); keep("copied mip", target.Get(), 1);
    auto blocks = texture(32, 32, 1, 1, DXGI_FORMAT_BC1_UNORM, D3D11_BIND_SHADER_RESOURCE, 0, true);
    const D3D11_BOX blockBox = {8, 4, 0, 24, 16, 1}; context->UpdateSubresource(blocks.Get(), 0, &blockBox, patch.data(), 40, 0); keep("boxed BC1 update", blocks.Get(), 0);

    const float colour[4] = {.25f, .5f, 1.f, .75f};
    auto linear = texture(8, 8, 2, 1, DXGI_FORMAT_R8G8B8A8_TYPELESS, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, false);
    D3D11_RENDER_TARGET_VIEW_DESC viewDesc = {}; viewDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    for (int i = 0; i < 2; ++i)
    {
        viewDesc.Format = i ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM; viewDesc.Texture2D.MipSlice = i;
        ComPtr<ID3D11RenderTargetView> view; device->CreateRenderTargetView(linear.Get(), &viewDesc, &view);
        if (view) context->ClearRenderTargetView(view.Get(), colour);
        keep(i ? "sRGB clear" : "linear clear", linear.Get(), i);
    }
    auto half = texture(4, 4, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET, 0, false);
    ComPtr<ID3D11RenderTargetView> halfView; device->CreateRenderTargetView(half.Get(), nullptr, &halfView);
    const float bright[4] = {8.f, -2.f, .125f, 1.f}; if (halfView) context->ClearRenderTargetView(halfView.Get(), bright); keep("float clear", half.Get(), 0);

    const C_Bytes words = Pattern(1024, 3);
    D3D11_BUFFER_DESC bufferDesc = {1024, D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0}; const D3D11_SUBRESOURCE_DATA bufferData = {words.data(), 0, 0};
    ComPtr<ID3D11Buffer> fixed; device->CreateBuffer(&bufferDesc, &bufferData, &fixed);
    const D3D11_BOX span = {100, 0, 0, 356, 1, 1}; context->UpdateSubresource(fixed.Get(), 0, &span, patch.data(), 0, 0); keep("buffer with a boxed update", fixed.Get(), 0);
    bufferDesc.Usage = D3D11_USAGE_DYNAMIC; bufferDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ComPtr<ID3D11Buffer> dynamic; device->CreateBuffer(&bufferDesc, &bufferData, &dynamic);
    bufferDesc.Usage = D3D11_USAGE_DEFAULT; bufferDesc.CPUAccessFlags = 0;
    ComPtr<ID3D11Buffer> copies[4];
    for (int i = 0; i < 4; ++i)
    {
        // Each copy must see its own contents although the GPU has not run yet.
        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (SUCCEEDED(context->Map(dynamic.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) { memcpy(mapped.pData, Pattern(1024, 40 + i).data(), 1024); context->Unmap(dynamic.Get(), 0); }
        device->CreateBuffer(&bufferDesc, nullptr, &copies[i]); context->CopyResource(copies[i].Get(), dynamic.Get());
    }
    for (int i = 0; i < 4; ++i) keep("dynamic buffer version " + std::to_string(i), copies[i].Get(), 0);

    ComPtr<ID3D11Texture2D> loaded[4][24]; std::vector<std::thread> loaders;
    for (UINT t = 0; t < 4; ++t) loaders.emplace_back([&, t] { for (UINT i = 0; i < 24; ++i) loaded[t][i] = texture(20 + t * 4 + i, 24, 2, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, 0, true); });
    for (int i = 0; i < 50; ++i) context->Flush();
    for (auto& loader : loaders) loader.join();
    for (UINT t = 0; t < 4; ++t) for (UINT i = 0; i < 24; ++i) keep("loader " + std::to_string(t) + "/" + std::to_string(i), loaded[t][i].Get(), 1);

    const GUID key = {1, 2, 3, {4}}; const int stored = 1234; int fetched = 0; UINT size = sizeof(fetched);
    fixed->SetPrivateData(key, sizeof(stored), &stored); fixed->GetPrivateData(key, &size, &fetched);
    fixed->SetPrivateDataInterface(key, dynamic.Get()); ID3D11Buffer* object = nullptr; UINT pointer = sizeof(object); fixed->GetPrivateData(key, &pointer, &object);
    const bool same = object == dynamic.Get(); if (object) object->Release();
    results["private data"] = {(unsigned char)(fetched == stored), (unsigned char)size, (unsigned char)same, (unsigned char)pointer};
    ComPtr<ID3D11Resource> base; results["query interface"] = {(unsigned char)SUCCEEDED(fixed.As(&base)), (unsigned char)(FAILED(fixed.CopyTo(__uuidof(ID3D11Texture2D), (void**)base.ReleaseAndGetAddressOf())))};
    return results;
}

int main()
{
    ComPtr<ID3D11Device> native;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &native, nullptr, nullptr))) { puts("FAIL no D3D11 device"); return 1; }
    const C_Results expected = Run(native.Get());
    Display::Vulkan::C_Core core;
    if (!core.Initialise(nullptr, true)) { printf("FAIL %s\n", core.Error()); return 1; }
    auto* device = new Display::Vulkan::C_LayerDevice(core);
    const C_Results actual = Run(device);
    const ULONG left = device->Release();
    int failures = 0;
    for (const auto& item : expected)
    {
        const auto found = actual.find(item.first); size_t at = 0;
        if (found != actual.end() && !item.second.empty() && found->second == item.second) continue;
        ++failures;
        if (found == actual.end()) { printf("FAIL %s: missing\n", item.first.c_str()); continue; }
        while (at < item.second.size() && at < found->second.size() && item.second[at] == found->second[at]) ++at;
        printf("FAIL %s: %zu and %zu bytes, first difference at %zu", item.first.c_str(), item.second.size(), found->second.size(), at);
        if (at < item.second.size() && at < found->second.size()) printf(" (%d, %d)", item.second[at], found->second[at]);
        puts("");
    }
    core.Shutdown();
    printf("%zu comparisons, %d differ; device references left %lu; validation errors %u; error \"%s\"\n", expected.size(), failures, left, core.ValidationErrors(), core.Error());
    return failures || left || core.ValidationErrors() || core.Error()[0] ? 1 : 0;
}
