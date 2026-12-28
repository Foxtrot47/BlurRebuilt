#ifndef DISPLAY_DEVICE_VULKAN_FORMATS_H
#define DISPLAY_DEVICE_VULKAN_FORMATS_H

// [Blur2PC][Vulkan] The DXGI formats the engine creates, as Vulkan formats.
#include <dxgiformat.h>
#include <volk.h>

namespace Display { namespace Vulkan {

struct S_Format
{
    VkFormat format;
    unsigned blockBytes;   // bytes per texel, or per 4x4 block
    unsigned blockSize;    // 1 or 4
    VkImageAspectFlags aspect;
    VkComponentMapping swizzle;
};

// Typeless formats return the UNORM or FLOAT member of their family; a depth
// family returns the depth format when `depth` is set. Null when unsupported.
const S_Format* FindFormat(DXGI_FORMAT format, bool depth = false);
// True when views may need another format of the same family (UNORM and sRGB).
bool HasFormatFamily(DXGI_FORMAT format);
// The sRGB twin of an UNORM format, or undefined.
VkFormat SrgbTwin(VkFormat format);

inline unsigned RowBytes(const S_Format& f, unsigned width) { return (width + f.blockSize - 1) / f.blockSize * f.blockBytes; }
inline unsigned RowCount(const S_Format& f, unsigned height) { return (height + f.blockSize - 1) / f.blockSize; }

} }

#endif
