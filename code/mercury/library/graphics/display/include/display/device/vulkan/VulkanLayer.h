#ifndef DISPLAY_DEVICE_VULKAN_LAYER_H
#define DISPLAY_DEVICE_VULKAN_LAYER_H

// [Blur2PC][Vulkan] ID3D11Device and ID3D11DeviceContext on VulkanCore, limited
// to what the engine calls. Ray tracing does not use this; it takes the
// underlying Vulkan images and buffers from the objects declared here.
#include "Display/Device/Vulkan/VulkanCore.h"
#include "Display/Device/Vulkan/VulkanFormats.h"
#include "D3D11Stubs.h"
#include <atomic>
#include <cstring>
#include <mutex>
#include <vector>

namespace Display { namespace Vulkan {

class C_LayerDevice;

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

private:
    VkCommandBuffer Commands(); // starts a frame when none is recording
    C_LayerDevice* const m_Owner;
    C_PrivateData m_Private;
    std::recursive_mutex m_Lock; // the engine enables ID3D11Multithread protection
};

class C_LayerDevice : public C_DeviceStubs
{
public:
    explicit C_LayerDevice(C_Core& core) : m_Core(core), m_Context(this) {}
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

private:
    virtual ~C_LayerDevice() {}
    HRESULT CreateView(const C_Texture& texture, VkImageViewType type, bool sampled, S_ViewRange& range);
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
