#ifndef DISPLAY_DEVICE_VULKAN_LAYER_H
#define DISPLAY_DEVICE_VULKAN_LAYER_H

// [Blur2PC][Vulkan] ID3D11Device and ID3D11DeviceContext on VulkanCore, limited
// to what the engine calls. Ray tracing does not use this; it takes the
// underlying Vulkan images and buffers from the objects declared here.
#include "Display/Device/Vulkan/VulkanCore.h"
#include "Display/Device/Vulkan/VulkanFormats.h"
#include "D3D11Stubs.h"
#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <wrl/client.h>

namespace Display { namespace Vulkan {

class C_LayerDevice;
void ReportMissing(const char* method);

class C_PrivateData
{
public:
    ~C_PrivateData();
    HRESULT Get(REFGUID key, UINT* bytes, void* data);
    HRESULT Set(REFGUID key, UINT bytes, const void* data, IUnknown* object);
private:
    struct S_Item { GUID key; std::vector<char> bytes; IUnknown* object; };
    std::mutex m_Lock; std::vector<S_Item> m_Items;
};

// Reference counting and private data for one D3D11 child interface. A child
// keeps its device alive, as in D3D11.
template<class I, class... T_Bases> class C_Child : public I
{
public:
    explicit C_Child(C_LayerDevice* device);
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_References; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG left = --m_References; if (!left) delete this; return left; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override
    {
        if (!object) return E_POINTER;
        bool known = id == __uuidof(IUnknown) || id == __uuidof(ID3D11DeviceChild) || id == __uuidof(I);
        const bool bases[] = {false, (id == __uuidof(T_Bases))...};
        for (bool match : bases) known |= match;
        *object = known ? static_cast<I*>(this) : nullptr;
        if (!known) return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    void STDMETHODCALLTYPE GetDevice(ID3D11Device** device) override;
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID key, UINT* bytes, void* data) override { return m_Private.Get(key, bytes, data); }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID key, UINT bytes, const void* data) override { return m_Private.Set(key, bytes, data, nullptr); }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID key, const IUnknown* object) override { return m_Private.Set(key, 0, nullptr, const_cast<IUnknown*>(object)); }
protected:
    virtual ~C_Child();
    C_LayerDevice* const m_Owner;
private:
    std::atomic<ULONG> m_References{1};
    C_PrivateData m_Private;
};

class C_LayerBuffer : public C_Child<ID3D11Buffer, ID3D11Resource>
{
public:
    C_LayerBuffer(C_LayerDevice* device, const D3D11_BUFFER_DESC& desc) : C_Child(device), m_Desc(desc) {}
    HRESULT Create(const void* data);
    void STDMETHODCALLTYPE GetType(D3D11_RESOURCE_DIMENSION* type) override { *type = D3D11_RESOURCE_DIMENSION_BUFFER; }
    void STDMETHODCALLTYPE SetEvictionPriority(UINT) override {}
    UINT STDMETHODCALLTYPE GetEvictionPriority() override { return 0; }
    void STDMETHODCALLTYPE GetDesc(D3D11_BUFFER_DESC* desc) override { *desc = m_Desc; }

    // Constant buffers live in CPU memory. The first draw that uses new
    // contents in a frame copies them to upload memory; later draws share it.
    bool IsConstant() const { return (m_Desc.BindFlags & D3D11_BIND_CONSTANT_BUFFER) != 0; }
    void* Shadow() { m_SliceValue = 0; return m_Shadow.data(); }
    S_Slice ConstantSlice();

    VkBuffer Buffer() const { return m_Versions.empty() ? VK_NULL_HANDLE : m_Versions[m_Current].buffer.buffer; }
    HRESULT Map(D3D11_MAP mode, UINT flags, D3D11_MAPPED_SUBRESOURCE* mapped);
    void MarkUsed();
private:
    ~C_LayerBuffer() override;
    struct S_Version { S_Buffer buffer; uint64_t used; };
    bool AddVersion();
    D3D11_BUFFER_DESC m_Desc;
    std::vector<S_Version> m_Versions; size_t m_Current = 0;
    std::vector<char> m_Shadow; S_Slice m_Slice = {}; uint64_t m_SliceValue = 0;
};

// State shared by 2D, cube and 3D textures. A staging texture is one host
// buffer holding every subresource tightly packed.
class C_Texture
{
public:
    struct S_Placement { VkDeviceSize offset; UINT rowBytes, rows, sliceBytes, width, height, depth; };
    HRESULT CreateImage(C_LayerDevice* device, bool volume, VkExtent3D extent, UINT levels, UINT layers, DXGI_FORMAT format,
        UINT samples, D3D11_USAGE usage, UINT bind, UINT misc, const D3D11_SUBRESOURCE_DATA* data);
    void DestroyImage(C_LayerDevice* device);
    S_Placement Place(UINT subresource) const;
    bool IsStaging() const { return staging.buffer != VK_NULL_HANDLE; }
    UINT Subresources() const { return levels * layers; }
    // Moves the given subresources to a layout, skipping those already there.
    void Transition(VkCommandBuffer commands, VkImageLayout layout, UINT level, UINT levelCount, UINT layer, UINT layerCount);

    VkImage image = VK_NULL_HANDLE; VmaAllocation memory = nullptr;
    S_Buffer staging; uint64_t stagingUsed = 0;
    const S_Format* format = nullptr; DXGI_FORMAT dxgi = DXGI_FORMAT_UNKNOWN;
    VkExtent3D extent = {}; UINT levels = 1, layers = 1, samples = 1; bool volume = false;
    std::vector<VkImageLayout> layouts;
};

template<class I, class T_Desc, D3D11_RESOURCE_DIMENSION Dimension> class C_LayerTexture : public C_Child<I, ID3D11Resource>, public C_Texture
{
public:
    C_LayerTexture(C_LayerDevice* device, const T_Desc& desc) : C_Child<I, ID3D11Resource>(device), m_Desc(desc) {}
    void STDMETHODCALLTYPE GetType(D3D11_RESOURCE_DIMENSION* type) override { *type = Dimension; }
    void STDMETHODCALLTYPE SetEvictionPriority(UINT) override {}
    UINT STDMETHODCALLTYPE GetEvictionPriority() override { return 0; }
    void STDMETHODCALLTYPE GetDesc(T_Desc* desc) override { *desc = m_Desc; }
    T_Desc m_Desc;
private:
    ~C_LayerTexture() override { DestroyImage(this->m_Owner); }
};
typedef C_LayerTexture<ID3D11Texture2D, D3D11_TEXTURE2D_DESC, D3D11_RESOURCE_DIMENSION_TEXTURE2D> C_LayerTexture2D;
typedef C_LayerTexture<ID3D11Texture3D, D3D11_TEXTURE3D_DESC, D3D11_RESOURCE_DIMENSION_TEXTURE3D> C_LayerTexture3D;
C_Texture* TextureOf(ID3D11Resource* resource); // null for buffers

struct S_ViewRange { VkImageView view = VK_NULL_HANDLE; DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN; UINT level = 0, levels = 1, layer = 0, layers = 1; };
template<class I, class T_Desc> class C_LayerView : public C_Child<I, ID3D11View>
{
public:
    C_LayerView(C_LayerDevice* device, ID3D11Resource* resource, const T_Desc& desc, const S_ViewRange& range)
        : C_Child<I, ID3D11View>(device), m_Range(range), m_Texture(TextureOf(resource)), m_Resource(resource), m_Desc(desc) { resource->AddRef(); }
    void STDMETHODCALLTYPE GetResource(ID3D11Resource** resource) override { m_Resource->AddRef(); *resource = m_Resource; }
    void STDMETHODCALLTYPE GetDesc(T_Desc* desc) override { *desc = m_Desc; }
    const S_ViewRange m_Range; C_Texture* const m_Texture;
private:
    ~C_LayerView() override;
    ID3D11Resource* const m_Resource; const T_Desc m_Desc;
};
typedef C_LayerView<ID3D11ShaderResourceView, D3D11_SHADER_RESOURCE_VIEW_DESC> C_LayerShaderView;
typedef C_LayerView<ID3D11RenderTargetView, D3D11_RENDER_TARGET_VIEW_DESC> C_LayerTargetView;
typedef C_LayerView<ID3D11DepthStencilView, D3D11_DEPTH_STENCIL_VIEW_DESC> C_LayerDepthView;

// An immutable state object: the description is all the pipeline needs.
template<class I, class T_Desc> class C_LayerState : public C_Child<I>
{
public:
    C_LayerState(C_LayerDevice* device, const T_Desc& desc) : C_Child<I>(device), m_Desc(desc) {}
    void STDMETHODCALLTYPE GetDesc(T_Desc* desc) override { *desc = m_Desc; }
    const T_Desc m_Desc;
};
typedef C_LayerState<ID3D11BlendState, D3D11_BLEND_DESC> C_LayerBlend;
typedef C_LayerState<ID3D11DepthStencilState, D3D11_DEPTH_STENCIL_DESC> C_LayerDepth;
typedef C_LayerState<ID3D11RasterizerState, D3D11_RASTERIZER_DESC> C_LayerRaster;
class C_LayerSampler : public C_LayerState<ID3D11SamplerState, D3D11_SAMPLER_DESC>
{
public:
    using C_LayerState::C_LayerState;
    VkSampler m_Sampler = VK_NULL_HANDLE;
private:
    ~C_LayerSampler() override;
};

// One SPIR-V module and its interface, shared by every D3D11 shader object with
// the same bytecode. Lives as long as the device.
struct S_Shader
{
    struct S_Binding { uint32_t binding; VkDescriptorType type; VkImageViewType view; };
    VkShaderModule module = VK_NULL_HANDLE; std::string entry;
    std::vector<S_Binding> bindings;
    std::vector<uint32_t> inputs; // vertex input locations
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    uint32_t id = 0;
};
template<class I> class C_LayerShader : public C_Child<I>
{
public:
    C_LayerShader(C_LayerDevice* device, const S_Shader* shader) : C_Child<I>(device), m_Shader(shader) {}
    const S_Shader* const m_Shader;
};
typedef C_LayerShader<ID3D11VertexShader> C_LayerVertexShader;
typedef C_LayerShader<ID3D11PixelShader> C_LayerPixelShader;

class C_LayerInputLayout : public C_Child<ID3D11InputLayout>
{
public:
    explicit C_LayerInputLayout(C_LayerDevice* device);
    std::vector<VkVertexInputAttributeDescription> m_Attributes; uint32_t m_InstanceSlots = 0;
    const uint32_t m_Id;
};

class C_LayerQuery : public C_Child<ID3D11Query, ID3D11Asynchronous>
{
public:
    C_LayerQuery(C_LayerDevice* device, const D3D11_QUERY_DESC& desc) : C_Child(device), m_Desc(desc) {}
    UINT STDMETHODCALLTYPE GetDataSize() override;
    void STDMETHODCALLTYPE GetDesc(D3D11_QUERY_DESC* desc) override { *desc = m_Desc; }
    const D3D11_QUERY_DESC m_Desc;
    uint32_t m_Slot = UINT32_MAX; uint64_t m_Value = 0; bool m_Active = false;
private:
    ~C_LayerQuery() override;
};

class C_LayerContext : public C_ContextStubs
{
public:
    explicit C_LayerContext(C_LayerDevice* device) : m_Owner(device) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;
    void STDMETHODCALLTYPE GetDevice(ID3D11Device** device) override;
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID key, UINT* bytes, void* data) override { return m_Private.Get(key, bytes, data); }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID key, UINT bytes, const void* data) override { return m_Private.Set(key, bytes, data, nullptr); }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID key, const IUnknown* object) override { return m_Private.Set(key, 0, nullptr, const_cast<IUnknown*>(object)); }
    D3D11_DEVICE_CONTEXT_TYPE STDMETHODCALLTYPE GetType() override { return D3D11_DEVICE_CONTEXT_IMMEDIATE; }

    HRESULT STDMETHODCALLTYPE Map(ID3D11Resource* resource, UINT subresource, D3D11_MAP mode, UINT flags, D3D11_MAPPED_SUBRESOURCE* mapped) override;
    void STDMETHODCALLTYPE Unmap(ID3D11Resource*, UINT) override {} // host memory is coherent
    void STDMETHODCALLTYPE UpdateSubresource(ID3D11Resource* resource, UINT subresource, const D3D11_BOX* box, const void* data, UINT rowPitch, UINT depthPitch) override;
    void STDMETHODCALLTYPE CopyResource(ID3D11Resource* destination, ID3D11Resource* source) override;
    void STDMETHODCALLTYPE CopySubresourceRegion(ID3D11Resource* destination, UINT destinationSubresource, UINT x, UINT y, UINT z,
        ID3D11Resource* source, UINT sourceSubresource, const D3D11_BOX* box) override;
    void STDMETHODCALLTYPE ResolveSubresource(ID3D11Resource* destination, UINT destinationSubresource, ID3D11Resource* source, UINT sourceSubresource, DXGI_FORMAT format) override;
    void STDMETHODCALLTYPE ClearRenderTargetView(ID3D11RenderTargetView* view, const FLOAT colour[4]) override;
    void STDMETHODCALLTYPE ClearDepthStencilView(ID3D11DepthStencilView* view, UINT flags, FLOAT depth, UINT8 stencil) override;
    void STDMETHODCALLTYPE Flush() override;

    bool Present(ID3D11Texture2D* buffer, bool vsync, bool linear);

    void STDMETHODCALLTYPE ClearState() override;
    void STDMETHODCALLTYPE IASetInputLayout(ID3D11InputLayout* layout) override;
    void STDMETHODCALLTYPE IAGetInputLayout(ID3D11InputLayout** layout) override;
    void STDMETHODCALLTYPE IASetVertexBuffers(UINT start, UINT count, ID3D11Buffer* const* buffers, const UINT* strides, const UINT* offsets) override;
    void STDMETHODCALLTYPE IAGetVertexBuffers(UINT start, UINT count, ID3D11Buffer** buffers, UINT* strides, UINT* offsets) override;
    void STDMETHODCALLTYPE IASetIndexBuffer(ID3D11Buffer* buffer, DXGI_FORMAT format, UINT offset) override;
    void STDMETHODCALLTYPE IAGetIndexBuffer(ID3D11Buffer** buffer, DXGI_FORMAT* format, UINT* offset) override;
    void STDMETHODCALLTYPE IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY topology) override { C_Guard lock(m_Lock); m_Topology = topology; }
    void STDMETHODCALLTYPE IAGetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY* topology) override { C_Guard lock(m_Lock); *topology = m_Topology; }
    void STDMETHODCALLTYPE VSSetShader(ID3D11VertexShader* shader, ID3D11ClassInstance* const*, UINT) override { C_Guard lock(m_Lock); m_VertexShader = shader; m_Stages[0].setsDirty = true; }
    void STDMETHODCALLTYPE PSSetShader(ID3D11PixelShader* shader, ID3D11ClassInstance* const*, UINT) override { C_Guard lock(m_Lock); m_PixelShader = shader; m_Stages[1].setsDirty = true; }
    void STDMETHODCALLTYPE VSGetShader(ID3D11VertexShader** shader, ID3D11ClassInstance**, UINT*) override { C_Guard lock(m_Lock); m_VertexShader.CopyTo(shader); }
    void STDMETHODCALLTYPE PSGetShader(ID3D11PixelShader** shader, ID3D11ClassInstance**, UINT*) override { C_Guard lock(m_Lock); m_PixelShader.CopyTo(shader); }
    // The engine has no other stages; clearing them is a no-op.
    void STDMETHODCALLTYPE GSSetShader(ID3D11GeometryShader* shader, ID3D11ClassInstance* const*, UINT) override { if (shader) ReportMissing("GSSetShader"); }
    void STDMETHODCALLTYPE GSGetShader(ID3D11GeometryShader** shader, ID3D11ClassInstance**, UINT*) override { *shader = nullptr; }
#define BLUR_STAGE(Prefix, stage) \
    void STDMETHODCALLTYPE Prefix##SetShaderResources(UINT start, UINT count, ID3D11ShaderResourceView* const* views) override { SetViews(m_Stages[stage], start, count, views); } \
    void STDMETHODCALLTYPE Prefix##GetShaderResources(UINT start, UINT count, ID3D11ShaderResourceView** views) override { C_Guard lock(m_Lock); Fetch(m_Stages[stage].views, start, count, views); } \
    void STDMETHODCALLTYPE Prefix##SetSamplers(UINT start, UINT count, ID3D11SamplerState* const* samplers) override { C_Guard lock(m_Lock); Store(m_Stages[stage], m_Stages[stage].samplers, start, count, samplers); } \
    void STDMETHODCALLTYPE Prefix##GetSamplers(UINT start, UINT count, ID3D11SamplerState** samplers) override { C_Guard lock(m_Lock); Fetch(m_Stages[stage].samplers, start, count, samplers); } \
    void STDMETHODCALLTYPE Prefix##SetConstantBuffers(UINT start, UINT count, ID3D11Buffer* const* buffers) override { C_Guard lock(m_Lock); Store(m_Stages[stage], m_Stages[stage].constants, start, count, buffers); } \
    void STDMETHODCALLTYPE Prefix##GetConstantBuffers(UINT start, UINT count, ID3D11Buffer** buffers) override { C_Guard lock(m_Lock); Fetch(m_Stages[stage].constants, start, count, buffers); }
    BLUR_STAGE(VS, 0)
    BLUR_STAGE(PS, 1)
#undef BLUR_STAGE
    void STDMETHODCALLTYPE OMSetRenderTargets(UINT count, ID3D11RenderTargetView* const* targets, ID3D11DepthStencilView* depth) override;
    void STDMETHODCALLTYPE OMGetRenderTargets(UINT count, ID3D11RenderTargetView** targets, ID3D11DepthStencilView** depth) override;
    void STDMETHODCALLTYPE OMSetBlendState(ID3D11BlendState* state, const FLOAT factor[4], UINT mask) override;
    void STDMETHODCALLTYPE OMGetBlendState(ID3D11BlendState** state, FLOAT factor[4], UINT* mask) override;
    void STDMETHODCALLTYPE OMSetDepthStencilState(ID3D11DepthStencilState* state, UINT reference) override { C_Guard lock(m_Lock); m_Depth = state; m_StencilReference = reference; }
    void STDMETHODCALLTYPE OMGetDepthStencilState(ID3D11DepthStencilState** state, UINT* reference) override { C_Guard lock(m_Lock); if (state) m_Depth.CopyTo(state); if (reference) *reference = m_StencilReference; }
    void STDMETHODCALLTYPE RSSetState(ID3D11RasterizerState* state) override { C_Guard lock(m_Lock); m_Raster = state; }
    void STDMETHODCALLTYPE RSGetState(ID3D11RasterizerState** state) override { C_Guard lock(m_Lock); m_Raster.CopyTo(state); }
    void STDMETHODCALLTYPE RSSetViewports(UINT count, const D3D11_VIEWPORT* viewports) override;
    void STDMETHODCALLTYPE RSGetViewports(UINT* count, D3D11_VIEWPORT* viewports) override;
    void STDMETHODCALLTYPE RSSetScissorRects(UINT count, const D3D11_RECT* rects) override { C_Guard lock(m_Lock); if (count) m_Scissor = rects[0]; }
    void STDMETHODCALLTYPE Draw(UINT vertices, UINT start) override;
    void STDMETHODCALLTYPE DrawIndexed(UINT indices, UINT start, INT base) override;
    void STDMETHODCALLTYPE Begin(ID3D11Asynchronous* query) override;
    void STDMETHODCALLTYPE End(ID3D11Asynchronous* query) override;
    HRESULT STDMETHODCALLTYPE GetData(ID3D11Asynchronous* query, void* data, UINT bytes, UINT flags) override;

private:
    typedef std::lock_guard<std::recursive_mutex> C_Guard;
    template<class T> using C_Ref = Microsoft::WRL::ComPtr<T>;
    struct S_Stage
    {
        std::array<C_Ref<ID3D11ShaderResourceView>, 16> views;
        std::array<C_Ref<ID3D11SamplerState>, 16> samplers;
        std::array<C_Ref<ID3D11Buffer>, 14> constants;
        // The set is rebuilt when a binding changes, not when constants do:
        // those only move the dynamic offsets.
        bool setsDirty = true; uint64_t setValue = 0; VkDescriptorSet set = VK_NULL_HANDLE;
        const S_Shader* setShader = nullptr; std::array<VkBuffer, 14> setBuffers = {};
    };
    template<class T, size_t N> static void Fetch(const std::array<C_Ref<T>, N>& from, UINT start, UINT count, T** to)
    { for (UINT i = 0; i < count; ++i) { to[i] = nullptr; if (start + i < N) from[start + i].CopyTo(&to[i]); } }
    template<class T, size_t N> static void Store(S_Stage& stage, std::array<C_Ref<T>, N>& to, UINT start, UINT count, T* const* from)
    {
        for (UINT i = 0; i < count && start + i < N; ++i)
            if (to[start + i].Get() != (from ? from[i] : nullptr)) { to[start + i] = from ? from[i] : nullptr; stage.setsDirty = true; }
    }
    void SetViews(S_Stage& stage, UINT start, UINT count, ID3D11ShaderResourceView* const* views);
    bool IsTarget(const C_Texture* texture) const;
    void EndPass();
    bool PrepareDraw(VkCommandBuffer& commands);
    bool BindStage(VkCommandBuffer commands, VkPipelineLayout layout, UINT index, const S_Shader& shader);

    VkCommandBuffer Commands(); // starts a frame when none is recording; ends any render pass
    C_LayerDevice* const m_Owner;
    C_PrivateData m_Private;
    std::recursive_mutex m_Lock; // the engine enables ID3D11Multithread protection

    C_Ref<ID3D11VertexShader> m_VertexShader; C_Ref<ID3D11PixelShader> m_PixelShader; C_Ref<ID3D11InputLayout> m_Layout;
    S_Stage m_Stages[2];
    std::array<C_Ref<ID3D11Buffer>, 32> m_VertexBuffers; UINT m_Strides[32] = {}, m_Offsets[32] = {};
    C_Ref<ID3D11Buffer> m_IndexBuffer; DXGI_FORMAT m_IndexFormat = DXGI_FORMAT_UNKNOWN; UINT m_IndexOffset = 0;
    D3D11_PRIMITIVE_TOPOLOGY m_Topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    std::array<C_Ref<ID3D11RenderTargetView>, 8> m_Targets; C_Ref<ID3D11DepthStencilView> m_DepthTarget;
    C_Ref<ID3D11BlendState> m_Blend; C_Ref<ID3D11DepthStencilState> m_Depth; C_Ref<ID3D11RasterizerState> m_Raster;
    float m_BlendFactor[4] = {1, 1, 1, 1}; UINT m_SampleMask = ~0u, m_StencilReference = 0;
    std::vector<D3D11_VIEWPORT> m_Viewports; D3D11_RECT m_Scissor = {};
    bool m_InPass = false;
};

class C_LayerDevice : public C_DeviceStubs
{
public:
    // library is the output folder of compile_spirv.py.
    explicit C_LayerDevice(C_Core& core, const std::string& library = std::string());
    C_LayerDevice(std::unique_ptr<C_Core> core, const std::string& library) : C_LayerDevice(*core, library) { m_OwnedCore = std::move(core); }
    size_t ShaderCount() const { return m_ShaderNames.size(); }
    C_Core& Core() { return m_Core; }
    C_LayerContext& Context() { return m_Context; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override;
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_References; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG left = --m_References; if (!left) delete this; return left; }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID key, UINT* bytes, void* data) override { return m_Private.Get(key, bytes, data); }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID key, UINT bytes, const void* data) override { return m_Private.Set(key, bytes, data, nullptr); }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID key, const IUnknown* object) override { return m_Private.Set(key, 0, nullptr, const_cast<IUnknown*>(object)); }
    D3D_FEATURE_LEVEL STDMETHODCALLTYPE GetFeatureLevel() override { return D3D_FEATURE_LEVEL_11_0; }
    HRESULT STDMETHODCALLTYPE GetDeviceRemovedReason() override { return m_Core.Error()[0] ? DXGI_ERROR_DEVICE_HUNG : S_OK; }
    void STDMETHODCALLTYPE GetImmediateContext(ID3D11DeviceContext** context) override { AddRef(); *context = &m_Context; }

    HRESULT STDMETHODCALLTYPE CreateBuffer(const D3D11_BUFFER_DESC* desc, const D3D11_SUBRESOURCE_DATA* data, ID3D11Buffer** buffer) override;
    HRESULT STDMETHODCALLTYPE CreateTexture2D(const D3D11_TEXTURE2D_DESC* desc, const D3D11_SUBRESOURCE_DATA* data, ID3D11Texture2D** texture) override;
    HRESULT STDMETHODCALLTYPE CreateTexture3D(const D3D11_TEXTURE3D_DESC* desc, const D3D11_SUBRESOURCE_DATA* data, ID3D11Texture3D** texture) override;
    HRESULT STDMETHODCALLTYPE CreateShaderResourceView(ID3D11Resource* resource, const D3D11_SHADER_RESOURCE_VIEW_DESC* desc, ID3D11ShaderResourceView** view) override;
    HRESULT STDMETHODCALLTYPE CreateRenderTargetView(ID3D11Resource* resource, const D3D11_RENDER_TARGET_VIEW_DESC* desc, ID3D11RenderTargetView** view) override;
    HRESULT STDMETHODCALLTYPE CreateDepthStencilView(ID3D11Resource* resource, const D3D11_DEPTH_STENCIL_VIEW_DESC* desc, ID3D11DepthStencilView** view) override;

    HRESULT STDMETHODCALLTYPE CreateVertexShader(const void* code, SIZE_T bytes, ID3D11ClassLinkage*, ID3D11VertexShader** shader) override;
    HRESULT STDMETHODCALLTYPE CreatePixelShader(const void* code, SIZE_T bytes, ID3D11ClassLinkage*, ID3D11PixelShader** shader) override;
    HRESULT STDMETHODCALLTYPE CreateClassLinkage(ID3D11ClassLinkage** linkage) override;
    HRESULT STDMETHODCALLTYPE CreateInputLayout(const D3D11_INPUT_ELEMENT_DESC* elements, UINT count, const void* code, SIZE_T bytes, ID3D11InputLayout** layout) override;
    HRESULT STDMETHODCALLTYPE CreateBlendState(const D3D11_BLEND_DESC* desc, ID3D11BlendState** state) override;
    HRESULT STDMETHODCALLTYPE CreateDepthStencilState(const D3D11_DEPTH_STENCIL_DESC* desc, ID3D11DepthStencilState** state) override;
    HRESULT STDMETHODCALLTYPE CreateRasterizerState(const D3D11_RASTERIZER_DESC* desc, ID3D11RasterizerState** state) override;
    HRESULT STDMETHODCALLTYPE CreateSamplerState(const D3D11_SAMPLER_DESC* desc, ID3D11SamplerState** state) override;
    HRESULT STDMETHODCALLTYPE CreateQuery(const D3D11_QUERY_DESC* desc, ID3D11Query** query) override;
    HRESULT STDMETHODCALLTYPE CheckMultisampleQualityLevels(DXGI_FORMAT format, UINT samples, UINT* levels) override;

    // Everything a draw needs that is not dynamic state.
    struct S_PipelineKey
    {
        uint32_t vertex, pixel, layout, mask;
        VkFormat colours[8], depth; uint32_t samples, topologyClass;
        D3D11_BLEND_DESC blend; uint32_t fill, clip; float biasClamp;
        bool operator==(const S_PipelineKey& other) const { return !memcmp(this, &other, sizeof(other)); }
    };
    VkPipeline Pipeline(const S_PipelineKey& key, const S_Shader& vertex, const S_Shader* pixel, const C_LayerInputLayout* input);
    VkPipelineLayout ProgramLayout(const S_Shader& vertex, const S_Shader* pixel);
    size_t PipelineCount() const { return m_Pipelines.size(); }

    // Stand-ins for unbound slots, which D3D11 reads as zero.
    VkImageView NullView(VkImageViewType type) const { return type == VK_IMAGE_VIEW_TYPE_3D ? m_NullViews[2] : type == VK_IMAGE_VIEW_TYPE_CUBE ? m_NullViews[1] : m_NullViews[0]; }
    VkSampler NullSampler() const { return m_NullSampler; }
    VkBuffer NullBuffer() const { return m_NullBuffer.buffer; }
    VkQueryPool QueryPool(bool timestamp) const { return m_QueryPools[timestamp]; }
    uint32_t TakeQuery(bool timestamp);
    void ReturnQuery(bool timestamp, uint32_t slot);

private:
    virtual ~C_LayerDevice();
    bool CreateNullObjects();
    const S_Shader* FindShader(const void* code, size_t bytes);
    struct S_KeyHash { size_t operator()(const S_PipelineKey& key) const; };
    std::string m_Library; std::mutex m_ShaderLock;
    std::unordered_map<unsigned long long, std::string> m_ShaderNames; std::unordered_map<std::string, S_Shader*> m_Shaders;
    std::unordered_map<S_PipelineKey, VkPipeline, S_KeyHash> m_Pipelines; std::unordered_map<uint64_t, VkPipelineLayout> m_Layouts;
    VkDescriptorSetLayout m_EmptyLayout = VK_NULL_HANDLE;
    VkImage m_NullImages[2] = {}; VmaAllocation m_NullMemory[2] = {}; VkImageView m_NullViews[3] = {}; VkSampler m_NullSampler = VK_NULL_HANDLE; S_Buffer m_NullBuffer;
    std::mutex m_QueryLock; VkQueryPool m_QueryPools[2] = {}; std::vector<uint32_t> m_FreeQueries[2];
    HRESULT CreateView(const C_Texture& texture, VkImageViewType type, bool sampled, S_ViewRange& range);
    std::unique_ptr<C_Core> m_OwnedCore; // first, so that it outlives the other members
    C_Core& m_Core;
    std::atomic<ULONG> m_References{1};
    C_PrivateData m_Private;
    C_LayerContext m_Context;
};

template<class I, class... B> C_Child<I, B...>::C_Child(C_LayerDevice* device) : m_Owner(device) { device->AddRef(); }
template<class I, class... B> C_Child<I, B...>::~C_Child() { m_Owner->Release(); }
template<class I, class... B> void C_Child<I, B...>::GetDevice(ID3D11Device** device) { m_Owner->AddRef(); *device = m_Owner; }
template<class I, class T_Desc> C_LayerView<I, T_Desc>::~C_LayerView()
{
    const VkDevice device = this->m_Owner->Core().Device(); const VkImageView view = m_Range.view;
    this->m_Owner->Core().Release([=] { vkDestroyImageView(device, view, nullptr); });
    m_Resource->Release();
}

} }

#endif
