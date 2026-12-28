// [Blur2PC][Vulkan] Draw the same scenes with the game's shaders on Microsoft's
// D3D11 and on the Vulkan layer and compare the images, then load every game
// effect on the layer. Usage: vulkan_draw_reference <_work/build/gen> [effects]
#include "Display/Device/Vulkan/VulkanLayer.h"
#include <d3dcompiler.h>
#include <d3dx11effect.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
typedef std::vector<char> C_Bytes;
static std::string g_root;
static const UINT Size = 96;

static C_Bytes File(const std::string& path) { std::ifstream file(path, std::ios::binary); return C_Bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>()); }

struct S_Vertex3D { float position[3]; unsigned char colour[4]; };
struct S_Vertex2D { float position[2]; float colour[4]; float uv[2]; };

struct C_Scene
{
    ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
    // Pairs the engine draws with; other pairs need not link.
    ComPtr<ID3D11VertexShader> vs3, vs2, vsUv; ComPtr<ID3D11PixelShader> colour3, colour, textured; ComPtr<ID3D11InputLayout> layout3, layout2, layoutUv;
    ComPtr<ID3D11Texture2D> target, depth; ComPtr<ID3D11RenderTargetView> rtv; ComPtr<ID3D11DepthStencilView> dsv;
    ComPtr<ID3D11Buffer> constants, alpha, dynamic;
    float data[256][4] = {};

    explicit C_Scene(ID3D11Device* d) : device(d)
    {
        device->GetImmediateContext(&context);
        const auto code = [](const char* name) { return File(g_root + "/dx11_builtins/display/" + name + ".cso"); };
        const C_Bytes v3 = code("vsBasicRenderColoured3D"), v2 = code("vsDefault_XYVertexColour"), pc = code("psDefaultVertexColour"), pt = code("psDefaultTexture"), p3 = code("psBasicRenderColoured"), vu = code("vsDefault_XY");
        device->CreateVertexShader(vu.data(), vu.size(), nullptr, &vsUv); device->CreatePixelShader(p3.data(), p3.size(), nullptr, &colour3);
        device->CreateVertexShader(v3.data(), v3.size(), nullptr, &vs3); device->CreateVertexShader(v2.data(), v2.size(), nullptr, &vs2);
        device->CreatePixelShader(pc.data(), pc.size(), nullptr, &colour); device->CreatePixelShader(pt.data(), pt.size(), nullptr, &textured);
        const D3D11_INPUT_ELEMENT_DESC e3[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"COLOR", 0, DXGI_FORMAT_B8G8R8A8_UNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0}};
        const D3D11_INPUT_ELEMENT_DESC e2[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0}};
        device->CreateInputLayout(e3, 2, v3.data(), v3.size(), &layout3); device->CreateInputLayout(e2, 3, v2.data(), v2.size(), &layout2);
        const D3D11_INPUT_ELEMENT_DESC eu[] = {{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0}, {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0}};
        device->CreateInputLayout(eu, 2, vu.data(), vu.size(), &layoutUv);
        D3D11_BUFFER_DESC buffer = {sizeof(data), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0}; device->CreateBuffer(&buffer, nullptr, &constants);
        buffer.ByteWidth = 16; device->CreateBuffer(&buffer, nullptr, &alpha);
        buffer = {65536, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_INDEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0}; device->CreateBuffer(&buffer, nullptr, &dynamic);
    }
    void Begin(DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM, UINT samples = 1)
    {
        context->ClearState();
        D3D11_TEXTURE2D_DESC desc = {Size, Size, 1, 1, format, {samples, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0};
        target.Reset(); rtv.Reset(); depth.Reset(); dsv.Reset();
        device->CreateTexture2D(&desc, nullptr, &target); device->CreateRenderTargetView(target.Get(), nullptr, &rtv);
        desc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; desc.BindFlags = D3D11_BIND_DEPTH_STENCIL; device->CreateTexture2D(&desc, nullptr, &depth); device->CreateDepthStencilView(depth.Get(), nullptr, &dsv);
        const float grey[4] = {.2f, .3f, .4f, .5f}; context->ClearRenderTargetView(rtv.Get(), grey); context->ClearDepthStencilView(dsv.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0);
        context->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
        const D3D11_VIEWPORT view = {0, 0, float(Size), float(Size), 0, 1}; context->RSSetViewports(1, &view);
        for (int m = 0; m < 2; ++m) for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) data[m * 4 + i][j] = i == j;
        data[29][0] = data[29][1] = 1; data[29][2] = data[29][3] = 0; // scale and offset of vsDefault_XY
        Constants(); context->PSSetConstantBuffers(13, 1, alpha.GetAddressOf()); Raster(D3D11_CULL_NONE);
    }
    void Constants() { context->UpdateSubresource(constants.Get(), 0, nullptr, data, 0, 0); context->VSSetConstantBuffers(0, 1, constants.GetAddressOf()); }
    void Raster(D3D11_CULL_MODE cull, bool scissor = false, bool ccw = false)
    { CD3D11_RASTERIZER_DESC desc(D3D11_DEFAULT); desc.CullMode = cull; desc.ScissorEnable = scissor; desc.FrontCounterClockwise = ccw; ComPtr<ID3D11RasterizerState> state; device->CreateRasterizerState(&desc, &state); context->RSSetState(state.Get()); }
    template<class T, size_t N> void Vertices(const T (&vertices)[N])
    {
        D3D11_MAPPED_SUBRESOURCE mapped; context->Map(dynamic.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped); memcpy(mapped.pData, vertices, sizeof(vertices)); context->Unmap(dynamic.Get(), 0);
        const UINT stride = sizeof(T), offset = 0; context->IASetVertexBuffers(0, 1, dynamic.GetAddressOf(), &stride, &offset);
    }
    void Triangle(float z, unsigned colourValue, float shift = 0, bool reverse = false)
    {
        S_Vertex3D v[3] = {{{-.8f + shift, -.7f, z}}, {{.1f + shift, .9f, z}}, {{.7f + shift, -.6f, z}}};
        for (auto& vertex : v) memcpy(vertex.colour, &colourValue, 4);
        if (reverse) std::swap(v[0], v[1]);
        Vertices(v); context->IASetInputLayout(layout3.Get()); context->VSSetShader(vs3.Get(), nullptr, 0); context->PSSetShader(colour3.Get(), nullptr, 0);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); context->Draw(3, 0);
    }
    void Quad(ID3D11PixelShader* pixel, float uv, D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP)
    {
        const S_Vertex2D v[4] = {{{-.9f, .9f}, {1, 0, 0, 1}, {0, 0}}, {{.9f, .9f}, {0, 1, 0, .5f}, {uv, 0}}, {{-.9f, -.9f}, {0, 0, 1, 0}, {0, uv}}, {{.9f, -.9f}, {1, 1, 0, 1}, {uv, uv}}};
        const bool uvOnly = pixel == textured.Get();
        Vertices(v); context->IASetInputLayout(uvOnly ? layoutUv.Get() : layout2.Get()); context->VSSetShader(uvOnly ? vsUv.Get() : vs2.Get(), nullptr, 0); context->PSSetShader(pixel, nullptr, 0);
        context->IASetPrimitiveTopology(topology); context->Draw(4, 0);
    }
    ComPtr<ID3D11ShaderResourceView> Texture(DXGI_FORMAT format, DXGI_FORMAT viewFormat)
    {
        std::vector<unsigned> memory[3]; D3D11_SUBRESOURCE_DATA initial[3]; const unsigned tints[3] = {0xffffffff, 0xff40c0ff, 0xffff4040};
        for (UINT m = 0; m < 3; ++m)
        {
            const UINT edge = 16 >> m;
            for (UINT i = 0; i < edge * edge; ++i) memory[m].push_back((((i % edge) * 255 / (edge - 1)) | ((i / edge) * 255 / (edge - 1)) << 8 | 0x80600000) & tints[m]);
            initial[m] = {memory[m].data(), edge * 4, 0};
        }
        const D3D11_TEXTURE2D_DESC desc = {16, 16, 3, 1, format, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
        ComPtr<ID3D11Texture2D> texture; device->CreateTexture2D(&desc, initial, &texture);
        D3D11_SHADER_RESOURCE_VIEW_DESC view = {}; view.Format = viewFormat; view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; view.Texture2D.MipLevels = 3;
        ComPtr<ID3D11ShaderResourceView> result; device->CreateShaderResourceView(texture.Get(), &view, &result); return result;
    }
    void Sampler(D3D11_FILTER filter, D3D11_TEXTURE_ADDRESS_MODE address)
    { CD3D11_SAMPLER_DESC desc(D3D11_DEFAULT); desc.Filter = filter; desc.AddressU = desc.AddressV = desc.AddressW = address; ComPtr<ID3D11SamplerState> state; device->CreateSamplerState(&desc, &state); context->PSSetSamplers(0, 1, state.GetAddressOf()); }
    C_Bytes Read()
    {
        D3D11_TEXTURE2D_DESC desc; target->GetDesc(&desc); ComPtr<ID3D11Texture2D> source = target, staging;
        if (desc.SampleDesc.Count > 1) { desc.SampleDesc.Count = 1; device->CreateTexture2D(&desc, nullptr, &source); context->ResolveSubresource(source.Get(), 0, target.Get(), 0, desc.Format); }
        desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ; device->CreateTexture2D(&desc, nullptr, &staging);
        context->CopyResource(staging.Get(), source.Get()); D3D11_MAPPED_SUBRESOURCE mapped; if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return {};
        C_Bytes result; for (UINT y = 0; y < Size; ++y) result.insert(result.end(), (char*)mapped.pData + y * mapped.RowPitch, (char*)mapped.pData + y * mapped.RowPitch + Size * 4);
        context->Unmap(staging.Get(), 0); return result;
    }
};

typedef std::map<std::string, C_Bytes> C_Images;
static C_Images Run(ID3D11Device* device, std::map<std::string, UINT64>& numbers)
{
    C_Images images; C_Scene s(device); ID3D11DeviceContext* context = s.context.Get();
    const auto blend = [&](D3D11_BLEND source, D3D11_BLEND target, D3D11_BLEND_OP operation, UINT8 mask = 15)
    { CD3D11_BLEND_DESC desc(D3D11_DEFAULT); auto& r = desc.RenderTarget[0]; r.BlendEnable = TRUE; r.SrcBlend = source; r.DestBlend = target; r.BlendOp = operation; r.SrcBlendAlpha = D3D11_BLEND_ONE; r.DestBlendAlpha = D3D11_BLEND_ZERO; r.RenderTargetWriteMask = mask;
      ComPtr<ID3D11BlendState> state; device->CreateBlendState(&desc, &state); const float factor[4] = {.25f, .5f, .75f, 1}; context->OMSetBlendState(state.Get(), factor, ~0u); };
    const auto depth = [&](bool enable, D3D11_COMPARISON_FUNC function, bool write, D3D11_COMPARISON_FUNC stencil, D3D11_STENCIL_OP pass, UINT reference)
    { CD3D11_DEPTH_STENCIL_DESC desc(D3D11_DEFAULT); desc.DepthEnable = enable; desc.DepthFunc = function; desc.DepthWriteMask = write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO; desc.StencilEnable = stencil != 0;
      if (stencil) { desc.FrontFace.StencilFunc = desc.BackFace.StencilFunc = stencil; desc.FrontFace.StencilPassOp = desc.BackFace.StencilPassOp = pass; }
      ComPtr<ID3D11DepthStencilState> state; device->CreateDepthStencilState(&desc, &state); context->OMSetDepthStencilState(state.Get(), reference); };
    const D3D11_COMPARISON_FUNC none = D3D11_COMPARISON_FUNC(0);

    s.Begin(); s.Triangle(.5f, 0xff3080ff); images["triangle"] = s.Read();
    s.Begin(); s.Quad(s.colour.Get(), 1); images["interpolated strip"] = s.Read();
    s.Begin(); s.Raster(D3D11_CULL_BACK); s.Triangle(.5f, 0xff00ff00, -.1f); s.Triangle(.4f, 0xffff0000, .1f, true); images["cull back"] = s.Read();
    s.Begin(); s.Raster(D3D11_CULL_FRONT); s.Triangle(.5f, 0xff00ff00, -.1f); s.Triangle(.4f, 0xffff0000, .1f, true); images["cull front"] = s.Read();
    s.Begin(); s.Raster(D3D11_CULL_BACK, false, true); s.Triangle(.5f, 0xff00ff00, -.1f); s.Triangle(.4f, 0xffff0000, .1f, true); images["counter-clockwise front"] = s.Read();
    s.Begin(); s.Raster(D3D11_CULL_NONE, true); const D3D11_RECT rect = {20, 30, 70, 61}; context->RSSetScissorRects(1, &rect); s.Triangle(.5f, 0xffffffff); images["scissor"] = s.Read();
    s.Begin(); const D3D11_VIEWPORT part = {10.5f, 20, 60, 40, 0, 1}; context->RSSetViewports(1, &part); s.Triangle(.5f, 0xffffffff); images["offset viewport"] = s.Read();
    s.Begin(); s.Triangle(.6f, 0xff0000ff, -.2f); s.Triangle(.3f, 0xff00ff00); s.Triangle(.5f, 0xffff0000, .2f); images["depth less"] = s.Read();
    s.Begin(); context->ClearDepthStencilView(s.dsv.Get(), D3D11_CLEAR_DEPTH, 0, 0); depth(true, D3D11_COMPARISON_GREATER_EQUAL, true, none, D3D11_STENCIL_OP_KEEP, 0);
    s.Triangle(.6f, 0xff0000ff, -.2f); s.Triangle(.3f, 0xff00ff00); s.Triangle(.8f, 0xffff0000, .2f); images["reversed depth"] = s.Read();
    s.Begin(); depth(false, D3D11_COMPARISON_ALWAYS, false, D3D11_COMPARISON_ALWAYS, D3D11_STENCIL_OP_INCR, 0); s.Triangle(.5f, 0xff101010, -.2f); s.Triangle(.5f, 0xff202020, .2f);
    depth(false, D3D11_COMPARISON_ALWAYS, false, D3D11_COMPARISON_EQUAL, D3D11_STENCIL_OP_KEEP, 2); s.Quad(s.colour.Get(), 1); images["stencil count"] = s.Read();
    const D3D11_BLEND modes[][2] = {{D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA}, {D3D11_BLEND_ONE, D3D11_BLEND_ONE}, {D3D11_BLEND_DEST_COLOR, D3D11_BLEND_ZERO}, {D3D11_BLEND_BLEND_FACTOR, D3D11_BLEND_INV_BLEND_FACTOR},
        {D3D11_BLEND_INV_DEST_ALPHA, D3D11_BLEND_DEST_ALPHA}, {D3D11_BLEND_INV_SRC_COLOR, D3D11_BLEND_SRC_COLOR}};
    for (int i = 0; i < 6; ++i) { s.Begin(); blend(modes[i][0], modes[i][1], D3D11_BLEND_OP_ADD); s.Quad(s.colour.Get(), 1); images["blend " + std::to_string(i)] = s.Read(); }
    s.Begin(); blend(D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_REV_SUBTRACT, 5); s.Quad(s.colour.Get(), 1); images["reverse subtract, masked"] = s.Read();

    const auto linear = s.Texture(DXGI_FORMAT_B8G8R8A8_TYPELESS, DXGI_FORMAT_B8G8R8A8_UNORM), gamma = s.Texture(DXGI_FORMAT_B8G8R8A8_TYPELESS, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB), opaque = s.Texture(DXGI_FORMAT_B8G8R8X8_UNORM, DXGI_FORMAT_B8G8R8X8_UNORM);
    s.Begin(); context->PSSetShaderResources(0, 1, linear.GetAddressOf()); s.Sampler(D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_WRAP); s.Quad(s.textured.Get(), 2.3f); images["point wrap"] = s.Read();
    s.Begin(); context->PSSetShaderResources(0, 1, linear.GetAddressOf()); s.Sampler(D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP); s.Quad(s.textured.Get(), 1.4f); images["linear clamp"] = s.Read();
    s.Begin(); context->PSSetShaderResources(0, 1, linear.GetAddressOf()); s.Sampler(D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_MIRROR); s.Quad(s.textured.Get(), 9.f); images["mips mirror"] = s.Read();
    s.Begin(); context->PSSetShaderResources(0, 1, gamma.GetAddressOf()); s.Sampler(D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP); s.Quad(s.textured.Get(), 1); images["sRGB texture"] = s.Read();
    s.Begin(); context->PSSetShaderResources(0, 1, opaque.GetAddressOf()); s.Sampler(D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP); s.Quad(s.textured.Get(), 1); images["X8 texture alpha"] = s.Read();
    s.Begin(); s.Sampler(D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP); s.Quad(s.textured.Get(), 1); images["unbound texture"] = s.Read();

    // Render into a texture, sample it, then draw to it again.
    // Linear, because this quad puts some samples exactly on texel borders, which point
    // sampling may round either way.
    s.Begin(); s.Triangle(.5f, 0xffffc020); ComPtr<ID3D11Texture2D> first = s.target; ComPtr<ID3D11RenderTargetView> firstView = s.rtv; ComPtr<ID3D11ShaderResourceView> read; device->CreateShaderResourceView(first.Get(), nullptr, &read);
    s.Begin(); context->PSSetShaderResources(0, 1, read.GetAddressOf()); s.Sampler(D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP); s.Quad(s.textured.Get(), 1);
    context->OMSetRenderTargets(1, firstView.GetAddressOf(), nullptr); s.Triangle(.5f, 0xff20ff20, .3f); context->OMSetRenderTargets(1, s.rtv.GetAddressOf(), nullptr);
    context->PSSetShaderResources(0, 1, read.GetAddressOf()); blend(D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD); s.Quad(s.textured.Get(), 1); images["render to texture"] = s.Read();

    s.Begin(); s.Raster(D3D11_CULL_NONE);
    for (int i = 0; i < 20; ++i) { s.data[0][0] = .3f; s.data[1][1] = .3f; s.data[3][0] = -.8f + .08f * i; s.data[3][1] = .7f - .07f * i; s.Constants(); s.Triangle(.9f - .04f * i, 0xff000000 | (i * 12) << 16 | (255 - i * 12)); }
    images["constants per draw"] = s.Read();
    s.Begin(); s.Quad(s.colour.Get(), 1, D3D11_PRIMITIVE_TOPOLOGY_LINELIST); images["lines"] = s.Read();
    {
        s.Begin(); struct S_Mesh { S_Vertex3D v[5]; unsigned short i[12]; } mesh = {{{{9, 9, 9}}, {{-.7f, -.7f, .5f}, {255, 0, 0, 255}}, {{-.7f, .7f, .5f}, {0, 255, 0, 255}}, {{.7f, .7f, .5f}, {0, 0, 255, 255}}, {{.7f, -.7f, .5f}, {255, 255, 255, 255}}}, {7, 7, 7, 0, 1, 2, 0, 2, 3}};
        D3D11_BUFFER_DESC desc = {sizeof(mesh), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_INDEX_BUFFER, 0, 0, 0}; const D3D11_SUBRESOURCE_DATA initial = {&mesh, 0, 0}; ComPtr<ID3D11Buffer> buffer; device->CreateBuffer(&desc, &initial, &buffer);
        const UINT stride = sizeof(S_Vertex3D), offset = 0; context->IASetVertexBuffers(0, 1, buffer.GetAddressOf(), &stride, &offset); context->IASetIndexBuffer(buffer.Get(), DXGI_FORMAT_R16_UINT, UINT(offsetof(S_Mesh, i)));
        context->IASetInputLayout(s.layout3.Get()); context->VSSetShader(s.vs3.Get(), nullptr, 0); context->PSSetShader(s.colour3.Get(), nullptr, 0); context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->DrawIndexed(6, 3, 1); images["indexed with base vertex"] = s.Read();
    }
    s.Begin(DXGI_FORMAT_R10G10B10A2_UNORM); s.Quad(s.colour.Get(), 1); images["10-bit target"] = s.Read();
    s.Begin(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB); blend(D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD); s.Quad(s.colour.Get(), 1); images["sRGB target blend"] = s.Read();
    s.Begin(DXGI_FORMAT_B8G8R8A8_UNORM, 4); s.Triangle(.5f, 0xffffffff); images["4x MSAA resolve"] = s.Read();

    // Clears the layer defers: never drawn to, repeated, inside a pass, and sampled before any draw.
    const float orange[4] = {.8f, .4f, .1f, .6f}, teal[4] = {.1f, .5f, .5f, 1};
    s.Begin(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB); context->ClearRenderTargetView(s.rtv.Get(), teal); context->ClearRenderTargetView(s.rtv.Get(), orange); images["clear without a draw"] = s.Read();
    s.Begin(); s.Triangle(.3f, 0xff0000ff, -.2f); context->ClearRenderTargetView(s.rtv.Get(), orange); s.Triangle(.6f, 0xff00ff00); images["colour clear in a pass"] = s.Read();
    s.Begin(); s.Triangle(.3f, 0xff0000ff, -.2f); context->ClearDepthStencilView(s.dsv.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0); s.Triangle(.6f, 0xff00ff00); images["depth clear in a pass"] = s.Read();
    s.Begin(); first = s.target; firstView = s.rtv; context->ClearRenderTargetView(firstView.Get(), teal); device->CreateShaderResourceView(first.Get(), nullptr, &read);
    s.Begin(); context->PSSetShaderResources(0, 1, read.GetAddressOf()); s.Sampler(D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP); s.Quad(s.textured.Get(), 1); images["sample a cleared texture"] = s.Read();
    s.Begin(); s.Triangle(.5f, 0xffffffff, -.2f); context->ClearRenderTargetView(firstView.Get(), orange); s.Triangle(.4f, 0xff20ff20, .2f); // a clear of something else must not disturb the pass
    context->PSSetShaderResources(0, 1, read.GetAddressOf()); blend(D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD); s.Quad(s.textured.Get(), 1); images["clear another texture in a pass"] = s.Read();

    s.Begin(); const D3D11_QUERY_DESC occlusion = {D3D11_QUERY_OCCLUSION, 0}; ComPtr<ID3D11Query> seen, hidden; device->CreateQuery(&occlusion, &seen); device->CreateQuery(&occlusion, &hidden);
    context->Begin(seen.Get()); s.Triangle(.5f, 0xffffffff); context->End(seen.Get()); context->Begin(hidden.Get()); s.Triangle(.7f, 0xffffffff); context->End(hidden.Get());
    UINT64 count = 0; while (context->GetData(seen.Get(), &count, sizeof(count), 0) == S_FALSE) {} numbers["visible samples"] = count;
    count = 77; while (context->GetData(hidden.Get(), &count, sizeof(count), 0) == S_FALSE) {} numbers["hidden samples"] = count;
    // A submit inside a query, as when a loader thread maps a staging resource, must not lose the samples on either side.
    s.Begin(); ComPtr<ID3D11Query> split, dropped; device->CreateQuery(&occlusion, &split); device->CreateQuery(&occlusion, &dropped);
    context->Begin(split.Get()); s.Triangle(.7f, 0xffffffff); context->Flush(); context->Flush(); s.Triangle(.3f, 0xffffffff, -.2f); context->End(split.Get());
    context->Begin(dropped.Get()); s.Triangle(.2f, 0xffffffff, -.3f); context->Flush(); dropped.Reset(); // released while open
    count = 77; const ULONGLONG limit = GetTickCount64() + 2000;
    while (context->GetData(split.Get(), &count, sizeof(count), 0) == S_FALSE && GetTickCount64() < limit) {} numbers["samples across a flush"] = count;
    context->ClearState(); context->Flush();
    return images;
}

int main(int argc, char** argv)
{
    if (argc < 2) { puts("usage: vulkan_draw_reference <gen> [effects|cache=<folder>]"); return 2; }
    g_root = argv[1];
    ComPtr<ID3D11Device> native; if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &native, nullptr, nullptr))) return 1;
    std::map<std::string, UINT64> expectedNumbers, actualNumbers;
    const C_Images expected = Run(native.Get(), expectedNumbers);
    Display::Vulkan::C_Core core; if (!core.Initialise(nullptr, true)) { printf("FAIL %s\n", core.Error()); return 1; }
    auto* device = new Display::Vulkan::C_LayerDevice(core, g_root + "/vulkan", argc > 2 && !strncmp(argv[2], "cache=", 6) ? argv[2] + 6 : "");
    int failures = 0;
    {
        const C_Images actual = Run(device, actualNumbers);
        for (const auto& item : expected)
        {
            const C_Bytes &a = item.second, &b = actual.at(item.first); size_t differ = 0; int worst = 0; bool flat = true;
            for (size_t i = 0; i < a.size() && i < b.size(); ++i) { const int d = abs((unsigned char)a[i] - (unsigned char)b[i]); differ += d > 1; worst = std::max(worst, d); flat &= a[i] == a[i % 4]; }
            const bool bad = a.empty() || a.size() != b.size() || differ; failures += bad;
            if (bad || flat) printf("%s %s: %zu of %zu bytes differ by more than 1, worst %d%s\n", bad ? "FAIL" : "NOTE", item.first.c_str(), differ, a.size(), worst, flat ? " (the D3D11 image is one flat colour)" : "");
        }
        for (const auto& item : expectedNumbers) if (actualNumbers[item.first] != item.second) { printf("FAIL %s: %llu, D3D11 has %llu\n", item.first.c_str(), actualNumbers[item.first], item.second); ++failures; }
        printf("%zu scenes and %zu counters compared, %zu pipelines\n", expected.size(), expectedNumbers.size(), device->PipelineCount());
    }
    if (argc > 2 && !strcmp(argv[2], "effects"))
    {
        unsigned loaded = 0, bad = 0;
        for (const auto& item : std::filesystem::recursive_directory_iterator(g_root + "/fx11/effects"))
        {
            if (item.path().extension() != ".fxo") continue;
            ComPtr<ID3DX11Effect> effect; const HRESULT result = D3DX11CreateEffectFromFile(item.path().c_str(), 0, device, &effect);
            if (SUCCEEDED(result)) { ++loaded; continue; }
            if (bad++ < 5) printf("FAIL effect %s: %08lx\n", item.path().filename().string().c_str(), result);
        }
        printf("%u game effects loaded on the layer, %u failed\n", loaded, bad); failures += bad;
    }
    const ULONG left = device->Release(); core.Shutdown();
    printf("%d failures; device references left %lu; validation errors %u; error \"%s\"\n", failures, left, core.ValidationErrors(), core.Error());
    return failures || left || core.ValidationErrors() || core.Error()[0] ? 1 : 0;
}
