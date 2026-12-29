// [Blur2PC][Vulkan] Buffers, textures, views and the context calls that move
// data between them. See VulkanLayer.h.
#include "Display/Device/Vulkan/VulkanLayer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Display { namespace Vulkan {

void ReportMissing(const char* method) { Log("vulkan layer: %s is not provided", method); }

namespace
{
const VkImageLayout SampledLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
typedef std::lock_guard<C_ContextLock> C_Lock;

void MemoryBarrier(VkCommandBuffer commands)
{
    VkMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    barrier.srcStageMask = barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT; barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    VkDependencyInfo info = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; info.memoryBarrierCount = 1; info.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &info);
}

void HostBarrier(VkCommandBuffer commands)
{
    VkMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT; barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
    VkDependencyInfo info = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; info.memoryBarrierCount = 1; info.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &info);
}

void CopyRows(char* to, UINT toRow, UINT toSlice, const char* from, UINT fromRow, UINT fromSlice, UINT bytes, UINT rows, UINT slices)
{
    for (UINT z = 0; z < slices; ++z)
        for (UINT y = 0; y < rows; ++y)
            memcpy(to + size_t(z) * toSlice + size_t(y) * toRow, from + size_t(z) * fromSlice + size_t(y) * fromRow, bytes);
}

bool IsSrgb(DXGI_FORMAT format)
{
    return format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || format == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
}

// The part of a texture a copy touches, in buffer and image terms.
VkBufferImageCopy Region(const C_Texture& texture, UINT subresource, VkDeviceSize offset, const D3D11_BOX& box, UINT rowBytes, UINT sliceBytes)
{
    const S_Format& format = *texture.format;
    VkBufferImageCopy region = {};
    region.bufferOffset = offset;
    region.bufferRowLength = rowBytes / format.blockBytes * format.blockSize;
    region.bufferImageHeight = rowBytes ? sliceBytes / rowBytes * format.blockSize : 0;
    region.imageSubresource = {format.aspect & (VK_IMAGE_ASPECT_COLOR_BIT | VK_IMAGE_ASPECT_DEPTH_BIT), subresource % texture.levels, subresource / texture.levels, 1};
    region.imageOffset = {int32_t(box.left), int32_t(box.top), int32_t(box.front)};
    // Extents reach the mip's edge in texels, not in whole blocks.
    const C_Texture::S_Placement place = texture.Place(subresource);
    region.imageExtent = {std::min(box.right, place.width) - box.left, std::min(box.bottom, place.height) - box.top, box.back - box.front};
    return region;
}
}

// ---- private data ------------------------------------------------------------

C_PrivateData::~C_PrivateData() { for (S_Item& item : m_Items) if (item.object) item.object->Release(); }

HRESULT C_PrivateData::Get(REFGUID key, UINT* bytes, void* data)
{
    if (!bytes) return E_INVALIDARG;
    std::lock_guard<std::mutex> lock(m_Lock);
    for (S_Item& item : m_Items)
    {
        if (item.key != key) continue;
        const UINT size = item.object ? sizeof(void*) : UINT(item.bytes.size()), room = *bytes;
        *bytes = size;
        if (!data) return S_OK;
        if (room < size) return DXGI_ERROR_MORE_DATA;
        if (item.object) { item.object->AddRef(); memcpy(data, &item.object, sizeof(void*)); }
        else memcpy(data, item.bytes.data(), size);
        return S_OK;
    }
    *bytes = 0;
    return DXGI_ERROR_NOT_FOUND;
}

HRESULT C_PrivateData::Set(REFGUID key, UINT bytes, const void* data, IUnknown* object)
{
    IUnknown* old = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_Lock);
        const auto item = std::find_if(m_Items.begin(), m_Items.end(), [&](const S_Item& i) { return i.key == key; });
        if (item != m_Items.end()) { old = item->object; m_Items.erase(item); }
        if (object) { object->AddRef(); m_Items.push_back({key, {}, object}); }
        else if (data) m_Items.push_back({key, std::vector<char>(static_cast<const char*>(data), static_cast<const char*>(data) + bytes), nullptr});
    }
    if (old) old->Release(); // outside the lock: this can destroy another resource
    return S_OK;
}

// ---- buffers -----------------------------------------------------------------

bool C_LayerBuffer::AddVersion()
{
    VkBufferUsageFlags usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (m_Desc.BindFlags & D3D11_BIND_VERTEX_BUFFER) usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (m_Desc.BindFlags & D3D11_BIND_INDEX_BUFFER) usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    // Static geometry feeds the acceleration structures directly.
    if (m_Owner->Core().RayTracing() && m_Desc.Usage != D3D11_USAGE_STAGING && (m_Desc.BindFlags & (D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_INDEX_BUFFER)))
        usage |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
    const bool host = m_Desc.Usage == D3D11_USAGE_DYNAMIC || m_Desc.Usage == D3D11_USAGE_STAGING;
    if (m_Desc.Usage == D3D11_USAGE_DYNAMIC) usage &= ~VK_BUFFER_USAGE_TRANSFER_DST_BIT; // write-combined memory
    S_Version version = {};
    if (!m_Owner->Core().CreateBuffer(m_Desc.ByteWidth, usage, host, version.buffer)) return false;
    m_Versions.push_back(version);
    m_Current = m_Versions.size() - 1;
    return true;
}

HRESULT C_LayerBuffer::Create(const void* data)
{
    if (IsConstant())
    {
        m_Shadow.resize(m_Desc.ByteWidth);
        if (data) memcpy(m_Shadow.data(), data, m_Desc.ByteWidth);
        return S_OK;
    }
    if (!AddVersion()) return E_OUTOFMEMORY;
    C_Core& core = m_Owner->Core();
    S_Buffer& buffer = m_Versions[0].buffer;
    if (buffer.mapped)
    {
        if (data) memcpy(buffer.mapped, data, m_Desc.ByteWidth); else memset(buffer.mapped, 0, m_Desc.ByteWidth);
        return S_OK;
    }
    const VkBuffer target = buffer.buffer; const VkDeviceSize size = m_Desc.ByteWidth;
    if (!data) { core.Enqueue([=](VkCommandBuffer setup) { vkCmdFillBuffer(setup, target, 0, VK_WHOLE_SIZE, 0); MemoryBarrier(setup); }); return S_OK; }
    S_Buffer source;
    if (!core.CreateBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, source)) return E_OUTOFMEMORY;
    memcpy(source.mapped, data, size);
    const VkBuffer from = source.buffer;
    core.Enqueue([=](VkCommandBuffer setup) { const VkBufferCopy region = {0, 0, size}; vkCmdCopyBuffer(setup, from, target, 1, &region); MemoryBarrier(setup); });
    core.Destroy(source);
    return S_OK;
}

C_LayerBuffer::~C_LayerBuffer() { for (S_Version& version : m_Versions) m_Owner->Core().Destroy(version.buffer); }

void C_LayerBuffer::MarkUsed() { if (!m_Versions.empty()) m_Versions[m_Current].used = m_Owner->Core().RecordingValue(); }

S_Slice C_LayerBuffer::ConstantSlice()
{
    C_Core& core = m_Owner->Core();
    if (m_SliceValue != core.RecordingValue())
    {
        m_Slice = core.Upload(m_Shadow.size());
        if (m_Slice.data) memcpy(m_Slice.data, m_Shadow.data(), m_Shadow.size());
        m_SliceValue = core.RecordingValue();
    }
    return m_Slice;
}

HRESULT C_LayerBuffer::Map(D3D11_MAP mode, UINT flags, D3D11_MAPPED_SUBRESOURCE* mapped)
{
    mapped->RowPitch = mapped->DepthPitch = m_Desc.ByteWidth;
    if (IsConstant()) { mapped->pData = Shadow(); return S_OK; }
    C_Core& core = m_Owner->Core();
    if (!m_Versions[m_Current].buffer.mapped) return E_INVALIDARG;
    if (mode == D3D11_MAP_WRITE_DISCARD && !core.Completed(m_Versions[m_Current].used))
    {
        // Rename: reuse a version the GPU has finished with, or add one.
        size_t free = 0;
        while (free < m_Versions.size() && !core.Completed(m_Versions[free].used)) ++free;
        if (free < m_Versions.size()) m_Current = free;
        else if (!AddVersion()) return E_OUTOFMEMORY;
    }
    else if (m_Desc.Usage == D3D11_USAGE_STAGING && !core.Completed(m_Versions[m_Current].used))
    {
        if (m_Versions[m_Current].used == core.RecordingValue()) m_Owner->Context().Flush();
        if (flags & D3D11_MAP_FLAG_DO_NOT_WAIT) { if (!core.Completed(m_Versions[m_Current].used)) return DXGI_ERROR_WAS_STILL_DRAWING; }
        else if (!core.Wait(m_Versions[m_Current].used)) return DXGI_ERROR_DEVICE_REMOVED;
    }
    mapped->pData = m_Versions[m_Current].buffer.mapped;
    return S_OK;
}

// ---- textures ----------------------------------------------------------------

C_Texture* TextureOf(ID3D11Resource* resource)
{
    D3D11_RESOURCE_DIMENSION type; resource->GetType(&type);
    if (type == D3D11_RESOURCE_DIMENSION_TEXTURE2D) return static_cast<C_LayerTexture2D*>(static_cast<ID3D11Texture2D*>(resource));
    if (type == D3D11_RESOURCE_DIMENSION_TEXTURE3D) return static_cast<C_LayerTexture3D*>(static_cast<ID3D11Texture3D*>(resource));
    return nullptr;
}

C_Texture::S_Placement C_Texture::Place(UINT subresource) const
{
    S_Placement place = {};
    const auto fill = [&](UINT level)
    {
        place.width = std::max(1u, extent.width >> level); place.height = std::max(1u, extent.height >> level); place.depth = std::max(1u, extent.depth >> level);
        place.rowBytes = RowBytes(*format, place.width); place.rows = RowCount(*format, place.height); place.sliceBytes = place.rowBytes * place.rows;
    };
    VkDeviceSize offset = 0;
    for (UINT i = 0; i < subresource; ++i) { fill(i % levels); offset = (offset + VkDeviceSize(place.sliceBytes) * place.depth + 15) & ~VkDeviceSize(15); }
    fill(subresource % levels);
    place.offset = offset;
    return place;
}

// The stages and accesses that can touch an image in a layout. Undefined says
// nothing about earlier use, so it waits for everything.
struct S_Use { VkPipelineStageFlags2 stages; VkAccessFlags2 reads, writes; };
static S_Use Use(VkImageLayout layout)
{
    switch (layout)
    {
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL: return {VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL: return {VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL: return {VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 0};
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL: return {VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, 0};
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL: return {VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, 0, VK_ACCESS_2_TRANSFER_WRITE_BIT};
    default: return {VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT};
    }
}

void C_Texture::DeferClear(const S_Clear& clear)
{
    S_Clear entry = clear; VkImageLayout& layout = layouts[clear.subresource];
    entry.before = layout;
    for (S_Clear& waiting : clears)
        if (waiting.subresource == clear.subresource) { entry.before = waiting.before; waiting = entry; return; }
    clears.push_back(entry);
    layout = VK_IMAGE_LAYOUT_UNDEFINED; readable = false;
}

bool C_Texture::TakeClear(C_Recorder& recorder, VkImageLayout layout, UINT level, UINT layer, DXGI_FORMAT view, VkClearValue& value)
{
    const UINT subresource = layer * levels + level;
    for (size_t i = 0; i < clears.size(); ++i)
    {
        if (clears[i].subresource != subresource) continue;
        if (clears[i].view != view) return false;
        const S_Use from = Use(clears[i].before), to = Use(layout);
        VkImageMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2}; barrier.image = image; barrier.newLayout = layout; // the old contents are not needed
        barrier.srcStageMask = from.stages; barrier.srcAccessMask = from.writes; barrier.dstStageMask = to.stages; barrier.dstAccessMask = to.reads | to.writes;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; barrier.subresourceRange = {format->aspect, level, 1, layer, 1};
        recorder.Record([barrier](VkCommandBuffer commands)
        {
            VkDependencyInfo info = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; info.imageMemoryBarrierCount = 1; info.pImageMemoryBarriers = &barrier;
            vkCmdPipelineBarrier2(commands, &info);
        });
        value = clears[i].value; layouts[subresource] = layout; clears.erase(clears.begin() + i); NoteLayouts();
        return true;
    }
    return false;
}

void C_Texture::Transition(C_Recorder& recorder, VkImageLayout layout, UINT level, UINT levelCount, UINT layer, UINT layerCount)
{
    for (size_t i = 0; i < clears.size();)
    {
        const S_Clear clear = clears[i]; const UINT l = clear.subresource / levels, m = clear.subresource % levels;
        if (l < layer || l >= layer + layerCount || m < level || m >= level + levelCount) { ++i; continue; }
        clears.erase(clears.begin() + i);
        layouts[clear.subresource] = clear.before;
        Transition(recorder, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, m, 1, l, 1);
        const VkImageSubresourceRange range = {format->aspect, m, 1, l, 1};
        recorder.Record([image = image, value = clear.stored, range](VkCommandBuffer commands)
        {
            if (range.aspectMask & VK_IMAGE_ASPECT_COLOR_BIT) vkCmdClearColorImage(commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &value.color, 1, &range);
            else vkCmdClearDepthStencilImage(commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &value.depthStencil, 1, &range);
        });
        i = 0;
    }
    VkImageMemoryBarrier2 barriers[32]; uint32_t count = 0;
    const auto flush = [&]
    {
        if (!count) return;
        recorder.Record([count](VkCommandBuffer commands, const void* data)
        {
            VkDependencyInfo info = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; info.imageMemoryBarrierCount = count; info.pImageMemoryBarriers = static_cast<const VkImageMemoryBarrier2*>(data);
            vkCmdPipelineBarrier2(commands, &info);
        }, barriers, count * sizeof(barriers[0]));
        count = 0;
    };
    for (UINT l = layer; l < layer + layerCount; ++l)
        for (UINT m = level; m < level + levelCount; ++m)
        {
            VkImageLayout& current = layouts[l * levels + m];
            // A transfer after a transfer still needs ordering; reads do not.
            if (current == layout && layout != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) continue;
            if (count && barriers[count - 1].oldLayout == current && barriers[count - 1].subresourceRange.baseArrayLayer == l &&
                barriers[count - 1].subresourceRange.baseMipLevel + barriers[count - 1].subresourceRange.levelCount == m)
                ++barriers[count - 1].subresourceRange.levelCount;
            else
            {
                if (count == 32) flush();
                VkImageMemoryBarrier2& barrier = barriers[count++]; barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
                const S_Use from = Use(current), to = Use(layout);
                barrier.srcStageMask = from.stages; barrier.srcAccessMask = from.writes; barrier.dstStageMask = to.stages; barrier.dstAccessMask = to.reads | to.writes;
                barrier.oldLayout = current; barrier.newLayout = layout; barrier.image = image;
                barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.subresourceRange = {format->aspect, m, 1, l, 1};
            }
            current = layout;
        }
    flush();
    NoteLayouts();
}

HRESULT C_Texture::CreateImage(C_LayerDevice* device, bool isVolume, VkExtent3D size, UINT levelCount, UINT layerCount, DXGI_FORMAT wanted,
    UINT sampleCount, D3D11_USAGE usage, UINT bind, UINT misc, const D3D11_SUBRESOURCE_DATA* data)
{
    const bool depth = (bind & D3D11_BIND_DEPTH_STENCIL) != 0;
    format = FindFormat(wanted, depth);
    if (!format) { Log("vulkan layer: DXGI format %d is not mapped", int(wanted)); return E_INVALIDARG; }
    dxgi = wanted; volume = isVolume; extent = size; levels = levelCount; layers = layerCount; samples = sampleCount;
    C_Core& core = device->Core();
    const S_Placement last = Place(Subresources() - 1);
    const VkDeviceSize bytes = last.offset + VkDeviceSize(last.sliceBytes) * last.depth;
    const auto pack = [&](char* to)
    {
        for (UINT i = 0; i < Subresources(); ++i)
        {
            const S_Placement place = Place(i);
            CopyRows(to + place.offset, place.rowBytes, place.sliceBytes, static_cast<const char*>(data[i].pSysMem), data[i].SysMemPitch,
                data[i].SysMemSlicePitch, place.rowBytes, place.rows, place.depth);
        }
    };
    if (usage == D3D11_USAGE_STAGING)
    {
        if (!core.CreateBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, staging)) return E_OUTOFMEMORY;
        if (data) pack(static_cast<char*>(staging.mapped)); else memset(staging.mapped, 0, size_t(bytes));
        return S_OK;
    }

    VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D; info.format = format->format; info.extent = extent;
    info.mipLevels = levels; info.arrayLayers = layers; info.samples = VkSampleCountFlagBits(samples);
    info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    // Ray tracing passes read depth that the engine only ever draws to.
    if ((bind & D3D11_BIND_SHADER_RESOURCE) || (depth && device->Core().RayTracing())) info.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (bind & D3D11_BIND_RENDER_TARGET) info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (depth) info.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if (misc & D3D11_RESOURCE_MISC_TEXTURECUBE) info.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    // Naming the view formats lets the driver keep the image compressed.
    const VkFormat views[2] = {info.format, SrgbTwin(info.format)};
    VkImageFormatListCreateInfo list = {VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO}; list.viewFormatCount = 2; list.pViewFormats = views;
    if (!depth && HasFormatFamily(wanted)) { info.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT; if (views[1] != VK_FORMAT_UNDEFINED) info.pNext = &list; }
    VmaAllocationCreateInfo allocation = {}; allocation.usage = VMA_MEMORY_USAGE_AUTO;
    // Large targets get their own memory, which drivers can compress better.
    if (bind & (D3D11_BIND_RENDER_TARGET | D3D11_BIND_DEPTH_STENCIL)) allocation.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
    if (vmaCreateImage(core.Allocator(), &info, &allocation, &image, &memory, nullptr) != VK_SUCCESS) return E_OUTOFMEMORY;

    const VkImageLayout rest = (bind & D3D11_BIND_SHADER_RESOURCE) ? SampledLayout : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    layouts.assign(Subresources(), rest); NoteLayouts();
    std::vector<VkBufferImageCopy> regions;
    S_Buffer source;
    if (data)
    {
        if (!core.CreateBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, source)) return E_OUTOFMEMORY;
        pack(static_cast<char*>(source.mapped));
        for (UINT i = 0; i < Subresources(); ++i)
        {
            const S_Placement place = Place(i);
            regions.push_back(Region(*this, i, place.offset, {0, 0, 0, place.width, place.height, place.depth}, place.rowBytes, place.sliceBytes));
        }
    }
    // D3D11 resources start zeroed. Undefined contents have already shown up as
    // NaN in this engine on AMD (T308). Block-compressed images cannot be cleared.
    const VkImage target = image; const VkBuffer from = source.buffer; const VkImageAspectFlags aspect = format->aspect; const bool clear = !data && format->blockSize == 1;
    core.Enqueue([=](VkCommandBuffer setup)
    {
        const VkImageSubresourceRange range = {aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
        VkImageMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT; barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; barrier.image = target; barrier.subresourceRange = range;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dependency.imageMemoryBarrierCount = 1; dependency.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(setup, &dependency);
        const VkClearColorValue black = {}; const VkClearDepthStencilValue zero = {};
        if (!regions.empty()) vkCmdCopyBufferToImage(setup, from, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(regions.size()), regions.data());
        else if (clear && (aspect & VK_IMAGE_ASPECT_COLOR_BIT)) vkCmdClearColorImage(setup, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
        else if (clear) vkCmdClearDepthStencilImage(setup, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range);
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT; barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; barrier.newLayout = rest;
        vkCmdPipelineBarrier2(setup, &dependency);
    });
    core.Destroy(source);
    return S_OK;
}

void C_Texture::DestroyImage(C_LayerDevice* device)
{
    C_Core& core = device->Core();
    core.Destroy(staging);
    const VmaAllocator allocator = core.Allocator(); const VkImage old = image; const VmaAllocation allocation = memory;
    if (old) core.Release([=] { vmaDestroyImage(allocator, old, allocation); });
}

// ---- device ------------------------------------------------------------------

HRESULT C_LayerDevice::QueryInterface(REFIID id, void** object)
{
    if (!object) return E_POINTER;
    const bool known = id == __uuidof(IUnknown) || id == __uuidof(ID3D11Device);
    *object = known ? this : nullptr;
    if (!known) return E_NOINTERFACE;
    AddRef();
    return S_OK;
}

HRESULT C_LayerDevice::CreateBuffer(const D3D11_BUFFER_DESC* desc, const D3D11_SUBRESOURCE_DATA* data, ID3D11Buffer** buffer)
{
    if (!desc || !desc->ByteWidth) return E_INVALIDARG;
    if (!buffer) return S_FALSE;
    C_LayerBuffer* created = new C_LayerBuffer(this, *desc);
    const HRESULT result = created->Create(data ? data->pSysMem : nullptr);
    if (FAILED(result)) { created->Release(); *buffer = nullptr; return result; }
    *buffer = created;
    return S_OK;
}

HRESULT C_LayerDevice::CreateTexture2D(const D3D11_TEXTURE2D_DESC* desc, const D3D11_SUBRESOURCE_DATA* data, ID3D11Texture2D** texture)
{
    if (!desc || !desc->Width || !desc->Height) return E_INVALIDARG;
    if (!texture) return S_FALSE;
    D3D11_TEXTURE2D_DESC full = *desc;
    if (!full.MipLevels) full.MipLevels = 1 + UINT(std::log2(double(std::max(full.Width, full.Height))));
    C_LayerTexture2D* created = new C_LayerTexture2D(this, full);
    const HRESULT result = created->CreateImage(this, false, {full.Width, full.Height, 1}, full.MipLevels, full.ArraySize, full.Format,
        full.SampleDesc.Count, full.Usage, full.BindFlags, full.MiscFlags, data);
    if (FAILED(result)) { created->Release(); *texture = nullptr; return result; }
    *texture = created;
    return S_OK;
}

HRESULT C_LayerDevice::CreateTexture3D(const D3D11_TEXTURE3D_DESC* desc, const D3D11_SUBRESOURCE_DATA* data, ID3D11Texture3D** texture)
{
    if (!desc || !desc->Width || !desc->Height || !desc->Depth) return E_INVALIDARG;
    if (!texture) return S_FALSE;
    D3D11_TEXTURE3D_DESC full = *desc;
    if (!full.MipLevels) full.MipLevels = 1 + UINT(std::log2(double(std::max(std::max(full.Width, full.Height), full.Depth))));
    C_LayerTexture3D* created = new C_LayerTexture3D(this, full);
    const HRESULT result = created->CreateImage(this, true, {full.Width, full.Height, full.Depth}, full.MipLevels, 1, full.Format, 1, full.Usage, full.BindFlags, full.MiscFlags, data);
    if (FAILED(result)) { created->Release(); *texture = nullptr; return result; }
    *texture = created;
    return S_OK;
}

HRESULT C_LayerDevice::CreateView(const C_Texture& texture, VkImageViewType type, bool sampled, S_ViewRange& range)
{
    if (texture.IsStaging() || range.level >= texture.levels || range.layer >= texture.layers) return E_INVALIDARG;
    range.levels = std::min(range.levels, texture.levels - range.level); // -1 means all
    range.layers = std::min(range.layers, texture.layers - range.layer);
    if (range.format == DXGI_FORMAT_UNKNOWN) range.format = texture.dxgi;
    const bool depth = (texture.format->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
    const S_Format* format = depth ? texture.format : FindFormat(range.format);
    if (!format) return E_INVALIDARG;
    VkImageViewCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = texture.image; info.viewType = type; info.format = format->format;
    if (sampled) info.components = format->swizzle; // attachments must not be swizzled
    info.subresourceRange = {sampled && depth ? VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT) : format->aspect, range.level, range.levels, range.layer, range.layers};
    return vkCreateImageView(m_Core.Device(), &info, nullptr, &range.view) == VK_SUCCESS ? S_OK : E_FAIL;
}

HRESULT C_LayerDevice::CreateShaderResourceView(ID3D11Resource* resource, const D3D11_SHADER_RESOURCE_VIEW_DESC* desc, ID3D11ShaderResourceView** view)
{
    if (!resource) return E_INVALIDARG;
    const C_Texture* texture = TextureOf(resource);
    if (!texture) return E_NOTIMPL;
    D3D11_SHADER_RESOURCE_VIEW_DESC full = {};
    if (desc) full = *desc;
    else
    {
        full.Format = texture->dxgi;
        full.ViewDimension = texture->volume ? D3D11_SRV_DIMENSION_TEXTURE3D : texture->samples > 1 ? D3D11_SRV_DIMENSION_TEXTURE2DMS :
            texture->layers > 1 ? D3D11_SRV_DIMENSION_TEXTURE2DARRAY : D3D11_SRV_DIMENSION_TEXTURE2D;
        if (texture->layers > 1) { full.Texture2DArray.MipLevels = texture->levels; full.Texture2DArray.ArraySize = texture->layers; }
        else full.Texture2D.MipLevels = texture->levels;
    }
    S_ViewRange range; range.format = full.Format;
    VkImageViewType type = VK_IMAGE_VIEW_TYPE_2D;
    switch (full.ViewDimension)
    {
    case D3D11_SRV_DIMENSION_TEXTURE2D: range.level = full.Texture2D.MostDetailedMip; range.levels = full.Texture2D.MipLevels; break;
    case D3D11_SRV_DIMENSION_TEXTURE2DMS: break;
    case D3D11_SRV_DIMENSION_TEXTURE2DARRAY: type = VK_IMAGE_VIEW_TYPE_2D_ARRAY; range.level = full.Texture2DArray.MostDetailedMip; range.levels = full.Texture2DArray.MipLevels;
        range.layer = full.Texture2DArray.FirstArraySlice; range.layers = full.Texture2DArray.ArraySize; break;
    case D3D11_SRV_DIMENSION_TEXTURECUBE: type = VK_IMAGE_VIEW_TYPE_CUBE; range.level = full.TextureCube.MostDetailedMip; range.levels = full.TextureCube.MipLevels; range.layers = 6; break;
    case D3D11_SRV_DIMENSION_TEXTURE3D: type = VK_IMAGE_VIEW_TYPE_3D; range.level = full.Texture3D.MostDetailedMip; range.levels = full.Texture3D.MipLevels; break;
    default: return E_NOTIMPL;
    }
    if (!view) return S_FALSE;
    const HRESULT result = CreateView(*texture, type, true, range);
    *view = SUCCEEDED(result) ? new C_LayerShaderView(this, resource, full, range) : nullptr;
    return result;
}

HRESULT C_LayerDevice::CreateRenderTargetView(ID3D11Resource* resource, const D3D11_RENDER_TARGET_VIEW_DESC* desc, ID3D11RenderTargetView** view)
{
    if (!resource) return E_INVALIDARG;
    const C_Texture* texture = TextureOf(resource);
    if (!texture || texture->volume) return E_NOTIMPL;
    D3D11_RENDER_TARGET_VIEW_DESC full = {};
    if (desc) full = *desc;
    else { full.Format = texture->dxgi; full.ViewDimension = texture->samples > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D; }
    S_ViewRange range; range.format = full.Format;
    if (full.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D) range.level = full.Texture2D.MipSlice;
    else if (full.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2DARRAY)
    {
        if (full.Texture2DArray.ArraySize != 1) return E_NOTIMPL;
        range.level = full.Texture2DArray.MipSlice; range.layer = full.Texture2DArray.FirstArraySlice;
    }
    else if (full.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2DMS) return E_NOTIMPL;
    if (!view) return S_FALSE;
    const HRESULT result = CreateView(*texture, VK_IMAGE_VIEW_TYPE_2D, false, range);
    *view = SUCCEEDED(result) ? new C_LayerTargetView(this, resource, full, range) : nullptr;
    return result;
}

HRESULT C_LayerDevice::CreateDepthStencilView(ID3D11Resource* resource, const D3D11_DEPTH_STENCIL_VIEW_DESC* desc, ID3D11DepthStencilView** view)
{
    if (!resource) return E_INVALIDARG;
    const C_Texture* texture = TextureOf(resource);
    if (!texture || !(texture->format->aspect & VK_IMAGE_ASPECT_DEPTH_BIT)) return E_INVALIDARG;
    D3D11_DEPTH_STENCIL_VIEW_DESC full = {};
    if (desc) full = *desc;
    else { full.Format = texture->dxgi; full.ViewDimension = texture->samples > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D; }
    S_ViewRange range; range.format = full.Format;
    if (full.ViewDimension == D3D11_DSV_DIMENSION_TEXTURE2D) range.level = full.Texture2D.MipSlice;
    else if (full.ViewDimension == D3D11_DSV_DIMENSION_TEXTURE2DARRAY)
    {
        if (full.Texture2DArray.ArraySize != 1) return E_NOTIMPL;
        range.level = full.Texture2DArray.MipSlice; range.layer = full.Texture2DArray.FirstArraySlice;
    }
    else if (full.ViewDimension != D3D11_DSV_DIMENSION_TEXTURE2DMS) return E_NOTIMPL;
    if (!view) return S_FALSE;
    const HRESULT result = CreateView(*texture, VK_IMAGE_VIEW_TYPE_2D, false, range);
    *view = SUCCEEDED(result) ? new C_LayerDepthView(this, resource, full, range) : nullptr;
    return result;
}

// ---- context -----------------------------------------------------------------

HRESULT C_LayerContext::QueryInterface(REFIID id, void** object)
{
    if (!object) return E_POINTER;
    const bool known = id == __uuidof(IUnknown) || id == __uuidof(ID3D11DeviceChild) || id == __uuidof(ID3D11DeviceContext);
    *object = known ? this : nullptr;
    if (!known) return E_NOINTERFACE;
    AddRef();
    return S_OK;
}
ULONG C_LayerContext::AddRef() { return m_Owner->AddRef(); }
ULONG C_LayerContext::Release() { return m_Owner->Release(); }
void C_LayerContext::GetDevice(ID3D11Device** device) { m_Owner->AddRef(); *device = m_Owner; }

C_LayerContext::C_LayerContext(C_LayerDevice* device) : m_Recorder(device->Core().Recorder()), m_Owner(device) {}

bool C_LayerContext::Commands()
{
    EndPass();
    return StartFrame();
}

C_Recorder* C_LayerContext::BeginNative(std::unique_lock<C_ContextLock>& lock)
{
    lock = std::unique_lock<C_ContextLock>(m_Lock);
    m_Recorded.value = 0; m_Stages[0].setsDirty = m_Stages[1].setsDirty = true; // the pass may bind anything
    return Commands() ? &m_Recorder : nullptr;
}

bool C_LayerContext::StartFrame()
{
    if (m_Owner->Core().Commands()) return true;
    if (!m_Owner->Core().BeginFrame()) return false;
    for (C_LayerQuery* query : m_ActiveQueries) OpenQuery(*query);
    return true;
}

bool C_LayerContext::Submit()
{
    for (C_LayerQuery* query : m_ActiveQueries) CloseQuery(*query);
    return m_Owner->Core().EndFrame();
}

void C_LayerContext::Flush()
{
    C_Lock lock(m_Lock);
    if (Commands()) Submit(); // resources created since the last submit still need their setup
}

bool C_LayerContext::Present(ID3D11Texture2D* buffer, bool vsync, bool linear)
{
    C_Lock lock(m_Lock);
    C_Core& core = m_Owner->Core();
    if (!Commands()) return false;
    C_Texture& texture = *TextureOf(buffer);
    texture.Transition(m_Recorder, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0, 1, 0, 1);
    core.Present(texture.image, {texture.extent.width, texture.extent.height}, vsync, linear);
    return Submit();
}

HRESULT C_LayerContext::Map(ID3D11Resource* resource, UINT subresource, D3D11_MAP mode, UINT flags, D3D11_MAPPED_SUBRESOURCE* mapped)
{
    if (!resource || !mapped) return E_INVALIDARG;
    C_Lock lock(m_Lock);
    C_Texture* texture = TextureOf(resource);
    if (!texture) return static_cast<C_LayerBuffer*>(static_cast<ID3D11Buffer*>(resource))->Map(mode, flags, mapped);
    if (!texture->IsStaging() || subresource >= texture->Subresources()) return E_INVALIDARG;
    C_Core& core = m_Owner->Core();
    if (!core.Completed(texture->stagingUsed))
    {
        if (texture->stagingUsed == core.RecordingValue()) Flush();
        if (flags & D3D11_MAP_FLAG_DO_NOT_WAIT) { if (!core.Completed(texture->stagingUsed)) return DXGI_ERROR_WAS_STILL_DRAWING; }
        else if (!core.Wait(texture->stagingUsed)) return DXGI_ERROR_DEVICE_REMOVED;
    }
    const C_Texture::S_Placement place = texture->Place(subresource);
    *mapped = {static_cast<char*>(texture->staging.mapped) + place.offset, place.rowBytes, place.sliceBytes};
    return S_OK;
}

void C_LayerContext::UpdateSubresource(ID3D11Resource* resource, UINT subresource, const D3D11_BOX* box, const void* data, UINT rowPitch, UINT depthPitch)
{
    if (!resource || !data) return;
    C_Lock lock(m_Lock);
    C_Core& core = m_Owner->Core();
    C_Texture* texture = TextureOf(resource);
    if (!texture)
    {
        C_LayerBuffer* buffer = static_cast<C_LayerBuffer*>(static_cast<ID3D11Buffer*>(resource));
        D3D11_BUFFER_DESC desc; buffer->GetDesc(&desc);
        const UINT start = box ? box->left : 0, end = box ? std::min(box->right, desc.ByteWidth) : desc.ByteWidth;
        if (start >= end) return;
        if (buffer->IsConstant()) { memcpy(static_cast<char*>(buffer->Shadow()) + start, data, end - start); return; }
        if (!Commands()) return;
        const S_Slice slice = core.Upload(end - start, 16);
        if (!slice.data) return;
        memcpy(slice.data, data, end - start);
        const VkBufferCopy region = {slice.offset, start, end - start};
        m_Recorder.Record([region, from = slice.buffer, to = buffer->Buffer()](VkCommandBuffer commands) { MemoryBarrier(commands); vkCmdCopyBuffer(commands, from, to, 1, &region); MemoryBarrier(commands); });
        buffer->MarkUsed();
        return;
    }
    if (texture->IsStaging() || subresource >= texture->Subresources()) return;
    const C_Texture::S_Placement place = texture->Place(subresource);
    const D3D11_BOX whole = {0, 0, 0, place.width, place.height, place.depth}, area = box ? *box : whole;
    if (area.left >= area.right || area.top >= area.bottom || area.front >= area.back) return;
    const UINT rowBytes = RowBytes(*texture->format, area.right - area.left), rows = RowCount(*texture->format, area.bottom - area.top), depth = area.back - area.front;
    if (!Commands()) return;
    const S_Slice slice = core.Upload(VkDeviceSize(rowBytes) * rows * depth, texture->format->blockBytes * 4);
    if (!slice.data) return;
    CopyRows(static_cast<char*>(slice.data), rowBytes, rowBytes * rows, static_cast<const char*>(data), rowPitch, depthPitch, rowBytes, rows, depth);
    texture->Transition(m_Recorder, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, subresource % texture->levels, 1, subresource / texture->levels, 1);
    const VkBufferImageCopy region = Region(*texture, subresource, slice.offset, area, rowBytes, rowBytes * rows);
    m_Recorder.Record([region, from = slice.buffer, to = texture->image](VkCommandBuffer commands) { vkCmdCopyBufferToImage(commands, from, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region); });
}

void C_LayerContext::CopyResource(ID3D11Resource* destination, ID3D11Resource* source)
{
    if (!destination || !source || destination == source) return;
    C_Lock lock(m_Lock);
    const C_Texture* texture = TextureOf(source);
    const UINT count = texture ? texture->Subresources() : 1;
    for (UINT i = 0; i < count; ++i) CopySubresourceRegion(destination, i, 0, 0, 0, source, i, nullptr);
}

void C_LayerContext::CopySubresourceRegion(ID3D11Resource* destination, UINT destinationSubresource, UINT x, UINT y, UINT z,
    ID3D11Resource* source, UINT sourceSubresource, const D3D11_BOX* box)
{
    if (!destination || !source) return;
    C_Lock lock(m_Lock);
    C_Core& core = m_Owner->Core();
    C_Texture *to = TextureOf(destination), *from = TextureOf(source);
    if (!to != !from) return;
    if (!Commands()) return;
    if (!to)
    {
        C_LayerBuffer *target = static_cast<C_LayerBuffer*>(static_cast<ID3D11Buffer*>(destination)), *origin = static_cast<C_LayerBuffer*>(static_cast<ID3D11Buffer*>(source));
        D3D11_BUFFER_DESC desc; origin->GetDesc(&desc);
        const UINT start = box ? box->left : 0, end = box ? box->right : desc.ByteWidth;
        if (!target->Buffer() || !origin->Buffer() || start >= end) return;
        const VkBufferCopy region = {start, x, end - start};
        m_Recorder.Record([region, from = origin->Buffer(), to = target->Buffer()](VkCommandBuffer commands) { MemoryBarrier(commands); vkCmdCopyBuffer(commands, from, to, 1, &region); MemoryBarrier(commands); HostBarrier(commands); });
        origin->MarkUsed(); target->MarkUsed();
        return;
    }
    if (destinationSubresource >= to->Subresources() || sourceSubresource >= from->Subresources()) return;
    const C_Texture::S_Placement placeFrom = from->Place(sourceSubresource), placeTo = to->Place(destinationSubresource);
    const D3D11_BOX whole = {0, 0, 0, placeFrom.width, placeFrom.height, placeFrom.depth}, area = box ? *box : whole;
    if (area.left >= area.right || area.top >= area.bottom || area.front >= area.back) return;
    const S_Format& format = *from->format;
    const auto offsetIn = [&](const C_Texture::S_Placement& place, UINT left, UINT top, UINT front)
    { return place.offset + VkDeviceSize(front) * place.sliceBytes + VkDeviceSize(top / format.blockSize) * place.rowBytes + VkDeviceSize(left / format.blockSize) * format.blockBytes; };
    const D3D11_BOX target = {x, y, z, x + area.right - area.left, y + area.bottom - area.top, z + area.back - area.front};

    if (from->IsStaging() && to->IsStaging())
    {
        std::vector<VkBufferCopy> regions;
        for (UINT d = 0; d < area.back - area.front; ++d)
            for (UINT r = 0; r < RowCount(format, area.bottom - area.top); ++r)
                regions.push_back({offsetIn(placeFrom, area.left, area.top + r * format.blockSize, area.front + d),
                    offsetIn(placeTo, x, y + r * format.blockSize, z + d), RowBytes(format, area.right - area.left)});
        for (size_t at = 0, step = 512; at < regions.size(); at += step) // one copy per row can be more than the recorder takes at once
            m_Recorder.Record([source = from->staging.buffer, destination = to->staging.buffer, count = uint32_t(std::min(step, regions.size() - at))](VkCommandBuffer commands, const void* data)
            { vkCmdCopyBuffer(commands, source, destination, count, static_cast<const VkBufferCopy*>(data)); }, &regions[at], std::min(step, regions.size() - at) * sizeof(VkBufferCopy));
        m_Recorder.Record([](VkCommandBuffer commands) { HostBarrier(commands); });
        from->stagingUsed = to->stagingUsed = core.RecordingValue();
        return;
    }
    const auto use = [&](C_Texture& texture, UINT subresource, VkImageLayout layout)
    { texture.Transition(m_Recorder, layout, subresource % texture.levels, 1, subresource / texture.levels, 1); };
    if (to->IsStaging())
    {
        use(*from, sourceSubresource, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        const VkBufferImageCopy region = Region(*from, sourceSubresource, offsetIn(placeTo, x, y, z), area, placeTo.rowBytes, placeTo.sliceBytes);
        m_Recorder.Record([region, source = from->image, destination = to->staging.buffer](VkCommandBuffer commands)
        { vkCmdCopyImageToBuffer(commands, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, destination, 1, &region); HostBarrier(commands); });
        to->stagingUsed = core.RecordingValue();
        return;
    }
    if (from->IsStaging())
    {
        use(*to, destinationSubresource, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        const VkBufferImageCopy region = Region(*to, destinationSubresource, offsetIn(placeFrom, area.left, area.top, area.front), target, placeFrom.rowBytes, placeFrom.sliceBytes);
        m_Recorder.Record([region, source = from->staging.buffer, destination = to->image](VkCommandBuffer commands)
        { vkCmdCopyBufferToImage(commands, source, destination, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region); });
        from->stagingUsed = core.RecordingValue();
        return;
    }
    use(*from, sourceSubresource, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    use(*to, destinationSubresource, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageCopy region = {};
    region.srcSubresource = {from->format->aspect, sourceSubresource % from->levels, sourceSubresource / from->levels, 1};
    region.dstSubresource = {to->format->aspect, destinationSubresource % to->levels, destinationSubresource / to->levels, 1};
    region.srcOffset = {int32_t(area.left), int32_t(area.top), int32_t(area.front)}; region.dstOffset = {int32_t(x), int32_t(y), int32_t(z)};
    region.extent = {std::min(area.right, placeFrom.width) - area.left, std::min(area.bottom, placeFrom.height) - area.top, area.back - area.front};
    m_Recorder.Record([region, source = from->image, destination = to->image](VkCommandBuffer commands)
    { vkCmdCopyImage(commands, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, destination, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region); });
}

void C_LayerContext::ResolveSubresource(ID3D11Resource* destination, UINT destinationSubresource, ID3D11Resource* source, UINT sourceSubresource, DXGI_FORMAT)
{
    if (!destination || !source) return;
    C_Lock lock(m_Lock);
    C_Texture *to = TextureOf(destination), *from = TextureOf(source);
    if (!to || !from) return;
    if (from->samples == 1) { CopySubresourceRegion(destination, destinationSubresource, 0, 0, 0, source, sourceSubresource, nullptr); return; }
    if (!Commands()) return;
    from->Transition(m_Recorder, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, sourceSubresource % from->levels, 1, sourceSubresource / from->levels, 1);
    to->Transition(m_Recorder, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, destinationSubresource % to->levels, 1, destinationSubresource / to->levels, 1);
    VkImageResolve region = {};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, sourceSubresource % from->levels, sourceSubresource / from->levels, 1};
    region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, destinationSubresource % to->levels, destinationSubresource / to->levels, 1};
    const C_Texture::S_Placement place = from->Place(sourceSubresource); region.extent = {place.width, place.height, 1};
    m_Recorder.Record([region, source = from->image, destination = to->image](VkCommandBuffer commands)
    { vkCmdResolveImage(commands, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, destination, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region); });
}

// Clears a target the current pass draws to without ending the pass.
bool C_LayerContext::ClearInPass(const C_Texture& texture, const S_ViewRange& range, VkImageAspectFlags aspect, const VkClearValue& value)
{
    if (!m_InPass || m_PassArea.width != std::max(1u, texture.extent.width >> range.level) || m_PassArea.height != std::max(1u, texture.extent.height >> range.level)) return false;
    const auto same = [&](const C_Texture* other, const S_ViewRange& view)
    { return other == &texture && view.level == range.level && view.layer == range.layer && view.format == range.format; };
    VkClearAttachment attachment = {aspect, 0, value}; bool bound = false;
    if (aspect & VK_IMAGE_ASPECT_COLOR_BIT)
        for (uint32_t i = 0; i < 8 && !bound; ++i)
        {
            const auto* target = static_cast<C_LayerTargetView*>(m_Targets[i].Get());
            if (target && same(target->m_Texture, target->m_Range)) { attachment.colorAttachment = i; bound = true; }
        }
    else if (const auto* target = static_cast<C_LayerDepthView*>(m_DepthTarget.Get())) bound = same(target->m_Texture, target->m_Range);
    if (!bound) return false;
    const VkClearRect area = {{{0, 0}, m_PassArea}, 0, 1};
    m_Recorder.Record([attachment, area](VkCommandBuffer commands) { vkCmdClearAttachments(commands, 1, &attachment, 1, &area); });
    return true;
}

void C_LayerContext::ClearRenderTargetView(ID3D11RenderTargetView* target, const FLOAT colour[4])
{
    if (!target) return;
    C_Lock lock(m_Lock);
    const C_LayerTargetView* view = static_cast<C_LayerTargetView*>(target);
    C_Texture& texture = *view->m_Texture; const S_ViewRange& range = view->m_Range;
    C_Texture::S_Clear clear = {}; clear.subresource = range.layer * texture.levels + range.level; clear.view = range.format;
    memcpy(clear.value.color.float32, colour, sizeof(clear.value.color.float32)); clear.stored = clear.value;
    if (ClearInPass(texture, range, VK_IMAGE_ASPECT_COLOR_BIT, clear.value)) return;
    // The clear addresses the image, whose own format is not sRGB.
    if (IsSrgb(range.format) && !IsSrgb(texture.dxgi))
        for (int i = 0; i < 3; ++i)
        {
            const float c = std::min(1.f, std::max(0.f, colour[i]));
            clear.stored.color.float32[i] = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.f / 2.4f) - 0.055f;
        }
    if (m_InPass && IsTarget(&texture)) EndPass();
    texture.DeferClear(clear);
}

void C_LayerContext::ClearDepthStencilView(ID3D11DepthStencilView* target, UINT flags, FLOAT depth, UINT8 stencil)
{
    if (!target) return;
    C_Lock lock(m_Lock);
    const C_LayerDepthView* view = static_cast<C_LayerDepthView*>(target);
    C_Texture& texture = *view->m_Texture; const S_ViewRange& range = view->m_Range;
    VkImageAspectFlags aspect = 0;
    if (flags & D3D11_CLEAR_DEPTH) aspect |= VK_IMAGE_ASPECT_DEPTH_BIT;
    if (flags & D3D11_CLEAR_STENCIL) aspect |= texture.format->aspect & VK_IMAGE_ASPECT_STENCIL_BIT;
    if (!aspect) return;
    VkClearValue cleared = {}; cleared.depthStencil = {std::min(1.f, std::max(0.f, depth)), stencil};
    if (ClearInPass(texture, range, aspect, cleared)) return;
    if (aspect == texture.format->aspect)
    {
        if (m_InPass && IsTarget(&texture)) EndPass();
        C_Texture::S_Clear clear = {}; clear.subresource = range.layer * texture.levels + range.level; clear.view = range.format; clear.value = clear.stored = cleared;
        texture.DeferClear(clear);
        return;
    }
    if (!Commands()) return; // the other aspect must survive
    texture.Transition(m_Recorder, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, range.level, 1, range.layer, 1);
    const VkImageSubresourceRange area = {aspect, range.level, 1, range.layer, 1};
    m_Recorder.Record([image = texture.image, value = cleared.depthStencil, area](VkCommandBuffer commands) { vkCmdClearDepthStencilImage(commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &value, 1, &area); });
}

} }
