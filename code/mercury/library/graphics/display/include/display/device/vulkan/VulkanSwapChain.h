#ifndef DISPLAY_DEVICE_VULKAN_SWAP_CHAIN_H
#define DISPLAY_DEVICE_VULKAN_SWAP_CHAIN_H

// [Blur2PC][Vulkan] The game's entry to the Vulkan renderer. Kept free of
// Vulkan headers because the engine's own translation units include it.
#include <d3d11.h>
#include "Display/Device/RayScene.h"

namespace Display { namespace Vulkan {

struct S_LayerOptions
{
    const char* library;             // output folder of compile_spirv.py
    const char* cache;               // folder that keeps pipelines between runs; may be empty
    bool validation;                 // Khronos validation layer
    void (*log)(const char* text);   // may be null; can be called from any thread
};

// Counterpart of D3D11CreateDeviceAndSwapChain for one windowed swap chain.
HRESULT CreateDeviceAndSwapChain(const S_LayerOptions& options, const DXGI_SWAP_CHAIN_DESC& desc, IDXGISwapChain** chain, ID3D11Device** device);
I_RayScene* CreateRayScene(ID3D11Device* device); // a device from above; null without ray tracing

} }

#endif
