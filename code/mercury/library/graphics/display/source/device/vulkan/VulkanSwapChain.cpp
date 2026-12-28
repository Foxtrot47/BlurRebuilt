// [Blur2PC][Vulkan] See VulkanSwapChain.h.
#include "Display/Device/Vulkan/VulkanSwapChain.h"
#include "Display/Device/Vulkan/VulkanLayer.h"
#include <dxgi1_6.h>

namespace Display { namespace Vulkan {

namespace
{
// The game draws to one ordinary texture. Present copies it to the image the
// window system hands out, so that image need not exist while minimised.
class C_SwapChain : public IDXGISwapChain3
{
public:
    C_SwapChain(C_LayerDevice* device, const DXGI_SWAP_CHAIN_DESC& desc) : m_Device(device), m_Desc(desc) { m_Device->AddRef(); }
    HRESULT Create()
    {
        if (!m_Desc.BufferDesc.Width || !m_Desc.BufferDesc.Height)
        {
            RECT client = {}; GetClientRect(m_Desc.OutputWindow, &client);
            if (!m_Desc.BufferDesc.Width) m_Desc.BufferDesc.Width = std::max(1l, client.right);
            if (!m_Desc.BufferDesc.Height) m_Desc.BufferDesc.Height = std::max(1l, client.bottom);
        }
        const D3D11_TEXTURE2D_DESC desc = {m_Desc.BufferDesc.Width, m_Desc.BufferDesc.Height, 1, 1, m_Desc.BufferDesc.Format, {1, 0}, D3D11_USAGE_DEFAULT,
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0};
        m_Buffer.Reset();
        return m_Device->CreateTexture2D(&desc, nullptr, &m_Buffer);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override
    {
        if (!object) return E_POINTER;
        const bool known = id == __uuidof(IUnknown) || id == __uuidof(IDXGIObject) || id == __uuidof(IDXGIDeviceSubObject) || id == __uuidof(IDXGISwapChain) ||
            id == __uuidof(IDXGISwapChain1) || id == __uuidof(IDXGISwapChain2) || id == __uuidof(IDXGISwapChain3);
        *object = known ? this : nullptr;
        if (known) AddRef();
        return known ? S_OK : E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_References; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG left = --m_References; if (!left) delete this; return left; }

    HRESULT STDMETHODCALLTYPE Present(UINT interval, UINT flags) override
    {
        if (flags & DXGI_PRESENT_TEST) return S_OK;
        return m_Device->Context().Present(m_Buffer.Get(), interval != 0, m_Linear) ? S_OK : DXGI_ERROR_DEVICE_REMOVED;
    }
    HRESULT STDMETHODCALLTYPE GetBuffer(UINT index, REFIID id, void** buffer) override { return index ? E_INVALIDARG : m_Buffer.CopyTo(id, buffer); }
    HRESULT STDMETHODCALLTYPE ResizeBuffers(UINT count, UINT width, UINT height, DXGI_FORMAT format, UINT flags) override
    {
        if (count) m_Desc.BufferCount = count;
        m_Desc.BufferDesc.Width = width; m_Desc.BufferDesc.Height = height; m_Desc.Flags = flags;
        if (format != DXGI_FORMAT_UNKNOWN) m_Desc.BufferDesc.Format = format;
        return Create();
    }
    HRESULT STDMETHODCALLTYPE GetDesc(DXGI_SWAP_CHAIN_DESC* desc) override { *desc = m_Desc; return S_OK; }
    HRESULT STDMETHODCALLTYPE CheckColorSpaceSupport(DXGI_COLOR_SPACE_TYPE space, UINT* support) override
    {
        const bool linear = space == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
        *support = space == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 || (linear && m_Device->Core().SupportsLinearOutput()) ? DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetColorSpace1(DXGI_COLOR_SPACE_TYPE space) override
    {
        UINT support; CheckColorSpaceSupport(space, &support);
        if (!support) return DXGI_ERROR_UNSUPPORTED;
        m_Linear = space == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
        return S_OK;
    }
    // The factory only serves MakeWindowAssociation here.
    HRESULT STDMETHODCALLTYPE GetParent(REFIID id, void** parent) override { return CreateDXGIFactory1(id, parent); }
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID id, void** device) override { return m_Device->QueryInterface(id, device); }
    HRESULT STDMETHODCALLTYPE GetFullscreenState(BOOL* fullscreen, IDXGIOutput** target) override { if (fullscreen) *fullscreen = FALSE; if (target) *target = nullptr; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetHwnd(HWND* window) override { *window = m_Desc.OutputWindow; return S_OK; }
    UINT STDMETHODCALLTYPE GetCurrentBackBufferIndex() override { return 0; }

#define BLUR_MISSING(...) { ReportMissing(__FUNCTION__); return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE SetFullscreenState(BOOL, IDXGIOutput*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE ResizeTarget(const DXGI_MODE_DESC*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE GetContainingOutput(IDXGIOutput**) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE GetFrameStatistics(DXGI_FRAME_STATISTICS*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE GetLastPresentCount(UINT*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE GetDesc1(DXGI_SWAP_CHAIN_DESC1*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE GetFullscreenDesc(DXGI_SWAP_CHAIN_FULLSCREEN_DESC*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE GetCoreWindow(REFIID, void**) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE Present1(UINT, UINT, const DXGI_PRESENT_PARAMETERS*) override BLUR_MISSING()
    BOOL STDMETHODCALLTYPE IsTemporaryMonoSupported() override { return FALSE; }
    HRESULT STDMETHODCALLTYPE GetRestrictToOutput(IDXGIOutput**) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE SetBackgroundColor(const DXGI_RGBA*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE GetBackgroundColor(DXGI_RGBA*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE SetRotation(DXGI_MODE_ROTATION) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE GetRotation(DXGI_MODE_ROTATION*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE SetSourceSize(UINT, UINT) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE GetSourceSize(UINT*, UINT*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE SetMaximumFrameLatency(UINT) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE GetMaximumFrameLatency(UINT*) override BLUR_MISSING()
    HANDLE STDMETHODCALLTYPE GetFrameLatencyWaitableObject() override { return nullptr; }
    HRESULT STDMETHODCALLTYPE SetMatrixTransform(const DXGI_MATRIX_3X2_F*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE GetMatrixTransform(DXGI_MATRIX_3X2_F*) override BLUR_MISSING()
    HRESULT STDMETHODCALLTYPE ResizeBuffers1(UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*) override BLUR_MISSING()
#undef BLUR_MISSING

private:
    virtual ~C_SwapChain()
    {
        // Objects bound to the context keep the device alive; D3D11 does not count those.
        m_Device->Context().ClearState();
        m_Buffer.Reset();
        m_Device->Release();
    }
    C_LayerDevice* const m_Device;
    DXGI_SWAP_CHAIN_DESC m_Desc;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_Buffer;
    std::atomic<ULONG> m_References{1};
    bool m_Linear = false;
};
}

HRESULT CreateDeviceAndSwapChain(const S_LayerOptions& options, const DXGI_SWAP_CHAIN_DESC& desc, IDXGISwapChain** chain, ID3D11Device** device)
{
    SetLog(options.log);
    std::unique_ptr<C_Core> core(new C_Core);
    if (!core->Initialise(desc.OutputWindow, options.validation)) { Log("Vulkan: %s", core->Error()); return DXGI_ERROR_UNSUPPORTED; }
    Log("Vulkan: %s, ray tracing %s", core->Name(), core->RayTracing() ? "available" : "not available");
    C_LayerDevice* created = new C_LayerDevice(std::move(core), options.library, options.cache);
    if (!created->ShaderCount()) { Log("Vulkan: no shader library at %s", options.library); created->Release(); return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND); }
    C_SwapChain* output = new C_SwapChain(created, desc);
    const HRESULT result = output->Create();
    if (FAILED(result)) { output->Release(); created->Release(); return result; }
    *chain = output; *device = created;
    return S_OK;
}

} }
