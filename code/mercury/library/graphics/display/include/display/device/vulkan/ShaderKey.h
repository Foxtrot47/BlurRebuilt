#ifndef DISPLAY_DEVICE_VULKAN_SHADER_KEY_H
#define DISPLAY_DEVICE_VULKAN_SHADER_KEY_H

#include <cstddef>

namespace Display { namespace Vulkan {

// [Blur2PC][Vulkan] Identifies a D3D11 shader by its bytecode (64-bit FNV-1a).
inline unsigned long long ShaderKey(const void* code, size_t bytes)
{
    unsigned long long hash = 14695981039346656037ull;
    for (const unsigned char* at = static_cast<const unsigned char*>(code), *end = at + bytes; at != end; ++at) hash = (hash ^ *at) * 1099511628211ull;
    return hash;
}

} }

#endif
