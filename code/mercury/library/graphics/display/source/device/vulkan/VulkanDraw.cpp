// [Blur2PC][Vulkan] Shaders, state objects, pipelines, draws and queries of
// VulkanLayer.h.
#include "Display/Device/Vulkan/VulkanLayer.h"
#include "Display/Device/Vulkan/ShaderKey.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>

namespace Display { namespace Vulkan {

namespace
{
typedef std::lock_guard<std::recursive_mutex> C_Lock;
// Feeds inputs a layout leaves out. The engine binds slots from 0 up and its own
// constant streams at 29 to 31 (D3D11InputLayout.cpp).
const uint32_t ZeroSlot = 28;
// compile_spirv.py: binding = b register, 32 + t register, 96 + s register.
const uint32_t TextureShift = 32, SamplerShift = 96, VertexSlots = 32, QuerySlots = 4096;

// LOCATIONS in compile_spirv.py.
bool SemanticLocation(const char* name, UINT index, uint32_t& location)
{
    static const struct { const char* name; uint32_t first, count; } table[] = {{"TEXCOORD", 0, 16}, {"COLOR", 16, 4}, {"POSITION", 20, 2}, {"NORMAL", 22, 2},
        {"TANGENT", 24, 2}, {"BINORMAL", 26, 2}, {"BLENDWEIGHT", 28, 1}, {"BLENDINDICES", 29, 1}, {"PSIZE", 30, 1}, {"FOG", 31, 1}, {"SV_POSITION", 20, 1}};
    for (const auto& item : table)
        if (!_stricmp(item.name, name) && index < item.count) { location = item.first + index; return true; }
    return false;
}

VkCompareOp Compare(D3D11_COMPARISON_FUNC function) { return VkCompareOp(std::max(1, int(function)) - 1); } // same order
VkStencilOp Stencil(D3D11_STENCIL_OP operation)
{
    switch (operation)
    {
    case D3D11_STENCIL_OP_ZERO: return VK_STENCIL_OP_ZERO;
    case D3D11_STENCIL_OP_REPLACE: return VK_STENCIL_OP_REPLACE;
    case D3D11_STENCIL_OP_INCR_SAT: return VK_STENCIL_OP_INCREMENT_AND_CLAMP;
    case D3D11_STENCIL_OP_DECR_SAT: return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
    case D3D11_STENCIL_OP_INVERT: return VK_STENCIL_OP_INVERT;
    case D3D11_STENCIL_OP_INCR: return VK_STENCIL_OP_INCREMENT_AND_WRAP;
    case D3D11_STENCIL_OP_DECR: return VK_STENCIL_OP_DECREMENT_AND_WRAP;
    default: return VK_STENCIL_OP_KEEP;
    }
}
VkBlendFactor Factor(D3D11_BLEND blend)
{
    switch (blend)
    {
    case D3D11_BLEND_ONE: return VK_BLEND_FACTOR_ONE;
    case D3D11_BLEND_SRC_COLOR: return VK_BLEND_FACTOR_SRC_COLOR;
    case D3D11_BLEND_INV_SRC_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case D3D11_BLEND_SRC_ALPHA: return VK_BLEND_FACTOR_SRC_ALPHA;
    case D3D11_BLEND_INV_SRC_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case D3D11_BLEND_DEST_ALPHA: return VK_BLEND_FACTOR_DST_ALPHA;
    case D3D11_BLEND_INV_DEST_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case D3D11_BLEND_DEST_COLOR: return VK_BLEND_FACTOR_DST_COLOR;
    case D3D11_BLEND_INV_DEST_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case D3D11_BLEND_SRC_ALPHA_SAT: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    case D3D11_BLEND_BLEND_FACTOR: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    case D3D11_BLEND_INV_BLEND_FACTOR: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
    default: return VK_BLEND_FACTOR_ZERO;
    }
}
VkBlendOp Operation(D3D11_BLEND_OP operation) { return VkBlendOp(std::max(1, int(operation)) - 1); } // same order

VkPrimitiveTopology Topology(D3D11_PRIMITIVE_TOPOLOGY topology)
{
    switch (topology)
    {
    case D3D11_PRIMITIVE_TOPOLOGY_POINTLIST: return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    case D3D11_PRIMITIVE_TOPOLOGY_LINELIST: return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    case D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP: return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
    case D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    default: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    }
}
uint32_t TopologyClass(VkPrimitiveTopology topology) { return topology == VK_PRIMITIVE_TOPOLOGY_POINT_LIST ? 0 : topology <= VK_PRIMITIVE_TOPOLOGY_LINE_STRIP ? 1 : 2; }

class C_ClassLinkage : public C_Child<ID3D11ClassLinkage>
{
public:
    using C_Child::C_Child;
    HRESULT STDMETHODCALLTYPE GetClassInstance(LPCSTR, UINT, ID3D11ClassInstance**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateClassInstance(LPCSTR, UINT, UINT, UINT, UINT, ID3D11ClassInstance**) override { return E_NOTIMPL; }
};

void ReadInterface(const std::vector<uint32_t>& words, S_Shader& shader)
{
    enum { EntryPoint = 15, TypeImage = 25, TypeSampler = 26, TypePointer = 32, Variable = 59, Decorate = 71, Location = 30, Binding = 33, Input = 1 };
    std::unordered_map<uint32_t, uint32_t> bindings, locations, pointers; std::unordered_map<uint32_t, VkImageViewType> images; std::vector<uint32_t> samplers;
    for (size_t at = 5; at < words.size(); at += words[at] >> 16)
    {
        const uint32_t* w = &words[at];
        switch (w[0] & 0xffff)
        {
        case EntryPoint: shader.entry = reinterpret_cast<const char*>(w + 3); break;
        case Decorate: if (w[2] == Binding) bindings[w[1]] = w[3]; else if (w[2] == Location) locations[w[1]] = w[3]; break;
        case TypeImage: images[w[1]] = w[3] == 2 ? VK_IMAGE_VIEW_TYPE_3D : w[3] == 3 ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D; break;
        case TypeSampler: samplers.push_back(w[1]); break;
        case TypePointer: pointers[w[1]] = w[3]; break;
        case Variable:
            if (bindings.count(w[2]))
            {
                const uint32_t type = pointers[w[1]];
                S_Shader::S_Binding item = {bindings[w[2]], VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, VK_IMAGE_VIEW_TYPE_2D};
                if (images.count(type)) { item.type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; item.view = images[type]; }
                else if (std::find(samplers.begin(), samplers.end(), type) != samplers.end()) item.type = VK_DESCRIPTOR_TYPE_SAMPLER;
                shader.bindings.push_back(item);
            }
            else if (w[3] == Input && locations.count(w[2])) shader.inputs.push_back(locations[w[2]]);
            break;
        }
        if (!(words[at] >> 16)) break;
    }
    // Dynamic offsets are consumed in binding order.
    std::sort(shader.bindings.begin(), shader.bindings.end(), [](const S_Shader::S_Binding& a, const S_Shader::S_Binding& b) { return a.binding < b.binding; });
}
}

// ---- device objects ------------------------------------------------------------

C_LayerDevice::C_LayerDevice(C_Core& core, const std::string& library) : m_Core(core), m_Library(library), m_Context(this)
{
    std::ifstream list(library + "/shaders.txt");
    std::string key, name;
    while (list >> key >> name) m_ShaderNames[std::stoull(key, nullptr, 16)] = name;
    CreateNullObjects();
}

bool C_LayerDevice::CreateNullObjects()
{
    const VkDevice device = m_Core.Device();
    VkDescriptorSetLayoutCreateInfo layout = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    vkCreateDescriptorSetLayout(device, &layout, nullptr, &m_EmptyLayout);
    for (int i = 0; i < 2; ++i)
    {
        VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; info.imageType = i ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D; info.format = VK_FORMAT_R8G8B8A8_UNORM;
        info.extent = {1, 1, 1}; info.mipLevels = 1; info.arrayLayers = i ? 1 : 6; info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT; if (!i) info.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        VmaAllocationCreateInfo memory = {}; memory.usage = VMA_MEMORY_USAGE_AUTO;
        if (vmaCreateImage(m_Core.Allocator(), &info, &memory, &m_NullImages[i], &m_NullMemory[i], nullptr) != VK_SUCCESS) return false;
    }
    const VkImageViewType types[3] = {VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_VIEW_TYPE_CUBE, VK_IMAGE_VIEW_TYPE_3D};
    for (int i = 0; i < 3; ++i)
    {
        VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; view.image = m_NullImages[i == 2]; view.viewType = types[i]; view.format = VK_FORMAT_R8G8B8A8_UNORM;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, i == 1 ? 6u : 1u};
        vkCreateImageView(device, &view, nullptr, &m_NullViews[i]);
    }
    VkSamplerCreateInfo sampler = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR; sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; sampler.maxLod = VK_LOD_CLAMP_NONE;
    vkCreateSampler(device, &sampler, nullptr, &m_NullSampler);
    m_Core.CreateBuffer(65536, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true, m_NullBuffer);
    if (m_NullBuffer.mapped) memset(m_NullBuffer.mapped, 0, 65536);
    for (int i = 0; i < 2; ++i)
    {
        VkQueryPoolCreateInfo pool = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; pool.queryType = i ? VK_QUERY_TYPE_TIMESTAMP : VK_QUERY_TYPE_OCCLUSION; pool.queryCount = QuerySlots;
        vkCreateQueryPool(device, &pool, nullptr, &m_QueryPools[i]);
        for (uint32_t slot = QuerySlots; slot-- > 0;) m_FreeQueries[i].push_back(slot);
    }
    const VkImage images[2] = {m_NullImages[0], m_NullImages[1]};
    m_Core.Enqueue([=](VkCommandBuffer setup)
    {
        const VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, VK_REMAINING_ARRAY_LAYERS}; const VkClearColorValue zero = {};
        for (VkImage image : images)
        {
            VkImageMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2}; barrier.image = image; barrier.subresourceRange = range;
            barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT; barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT; barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            VkDependencyInfo info = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; info.imageMemoryBarrierCount = 1; info.pImageMemoryBarriers = &barrier;
            vkCmdPipelineBarrier2(setup, &info);
            vkCmdClearColorImage(setup, image, barrier.newLayout, &zero, 1, &range);
            barrier.srcStageMask = barrier.dstStageMask; barrier.srcAccessMask = barrier.dstAccessMask; barrier.oldLayout = barrier.newLayout;
            barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT; barrier.dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT; barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            vkCmdPipelineBarrier2(setup, &info);
        }
    });
    return true;
}

C_LayerDevice::~C_LayerDevice()
{
    m_Core.WaitIdle();
    const VkDevice device = m_Core.Device();
    for (auto& item : m_Pipelines) vkDestroyPipeline(device, item.second, nullptr);
    for (auto& item : m_Layouts) vkDestroyPipelineLayout(device, item.second, nullptr);
    for (auto& item : m_Shaders) { vkDestroyShaderModule(device, item.second->module, nullptr); vkDestroyDescriptorSetLayout(device, item.second->layout, nullptr); delete item.second; }
    vkDestroyDescriptorSetLayout(device, m_EmptyLayout, nullptr);
    for (VkImageView view : m_NullViews) vkDestroyImageView(device, view, nullptr);
    for (int i = 0; i < 2; ++i) { vmaDestroyImage(m_Core.Allocator(), m_NullImages[i], m_NullMemory[i]); vkDestroyQueryPool(device, m_QueryPools[i], nullptr); }
    vkDestroySampler(device, m_NullSampler, nullptr);
    m_Core.Destroy(m_NullBuffer);
}

const S_Shader* C_LayerDevice::FindShader(const void* code, size_t bytes)
{
    std::lock_guard<std::mutex> lock(m_ShaderLock);
    const auto name = m_ShaderNames.find(ShaderKey(code, bytes));
    if (name == m_ShaderNames.end()) { Log("vulkan layer: shader %016llx is not in the SPIR-V library", ShaderKey(code, bytes)); return nullptr; }
    S_Shader*& shader = m_Shaders[name->second];
    if (shader) return shader;
    std::ifstream file(m_Library + "/spirv/" + name->second + ".spv", std::ios::binary);
    const std::vector<char> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (data.size() < 20 || data.size() % 4) { m_Shaders.erase(name->second); return nullptr; }
    std::vector<uint32_t> words(data.size() / 4); memcpy(words.data(), data.data(), data.size());
    shader = new S_Shader; shader->id = uint32_t(m_Shaders.size());
    ReadInterface(words, *shader);
    VkShaderModuleCreateInfo info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; info.codeSize = data.size(); info.pCode = words.data();
    vkCreateShaderModule(m_Core.Device(), &info, nullptr, &shader->module);
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    for (const auto& item : shader->bindings) bindings.push_back({item.binding, item.type, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
    VkDescriptorSetLayoutCreateInfo layout = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; layout.bindingCount = uint32_t(bindings.size()); layout.pBindings = bindings.data();
    vkCreateDescriptorSetLayout(m_Core.Device(), &layout, nullptr, &shader->layout);
    return shader;
}

HRESULT C_LayerDevice::CreateVertexShader(const void* code, SIZE_T bytes, ID3D11ClassLinkage*, ID3D11VertexShader** shader)
{
    const S_Shader* found = FindShader(code, bytes);
    if (!found) return E_INVALIDARG;
    if (shader) *shader = new C_LayerVertexShader(this, found);
    return shader ? S_OK : S_FALSE;
}
HRESULT C_LayerDevice::CreatePixelShader(const void* code, SIZE_T bytes, ID3D11ClassLinkage*, ID3D11PixelShader** shader)
{
    const S_Shader* found = FindShader(code, bytes);
    if (!found) return E_INVALIDARG;
    if (shader) *shader = new C_LayerPixelShader(this, found);
    return shader ? S_OK : S_FALSE;
}
HRESULT C_LayerDevice::CreateClassLinkage(ID3D11ClassLinkage** linkage) { *linkage = new C_ClassLinkage(this); return S_OK; } // FX11 creates one it never uses

static std::atomic<uint32_t> g_layoutIds{0};
C_LayerInputLayout::C_LayerInputLayout(C_LayerDevice* device) : C_Child(device), m_Id(++g_layoutIds) {}

HRESULT C_LayerDevice::CreateInputLayout(const D3D11_INPUT_ELEMENT_DESC* elements, UINT count, const void*, SIZE_T, ID3D11InputLayout** layout)
{
    if (!elements || !layout) return E_INVALIDARG;
    C_LayerInputLayout* created = new C_LayerInputLayout(this);
    UINT ends[VertexSlots] = {};
    for (UINT i = 0; i < count; ++i)
    {
        const D3D11_INPUT_ELEMENT_DESC& element = elements[i];
        const S_Format* format = FindFormat(element.Format); uint32_t location;
        if (!format || element.InputSlot >= VertexSlots || element.InstanceDataStepRate > 1 || !SemanticLocation(element.SemanticName, element.SemanticIndex, location))
        { Log("vulkan layer: vertex element %s%u format %d is not mapped", element.SemanticName, element.SemanticIndex, int(element.Format)); created->Release(); return E_INVALIDARG; }
        const UINT align = std::min(4u, format->blockBytes);
        const UINT offset = element.AlignedByteOffset == D3D11_APPEND_ALIGNED_ELEMENT ? (ends[element.InputSlot] + align - 1) / align * align : element.AlignedByteOffset;
        ends[element.InputSlot] = offset + format->blockBytes;
        if (element.InputSlotClass == D3D11_INPUT_PER_INSTANCE_DATA) created->m_InstanceSlots |= 1u << element.InputSlot;
        created->m_Attributes.push_back({location, element.InputSlot, format->format, offset});
    }
    *layout = created;
    return S_OK;
}

HRESULT C_LayerDevice::CreateBlendState(const D3D11_BLEND_DESC* desc, ID3D11BlendState** state) { if (state) *state = new C_LayerBlend(this, *desc); return S_OK; }
HRESULT C_LayerDevice::CreateDepthStencilState(const D3D11_DEPTH_STENCIL_DESC* desc, ID3D11DepthStencilState** state) { if (state) *state = new C_LayerDepth(this, *desc); return S_OK; }
HRESULT C_LayerDevice::CreateRasterizerState(const D3D11_RASTERIZER_DESC* desc, ID3D11RasterizerState** state) { if (state) *state = new C_LayerRaster(this, *desc); return S_OK; }

HRESULT C_LayerDevice::CreateSamplerState(const D3D11_SAMPLER_DESC* desc, ID3D11SamplerState** state)
{
    if (!desc) return E_INVALIDARG;
    if (!state) return S_FALSE;
    const auto address = [](D3D11_TEXTURE_ADDRESS_MODE mode)
    {
        return mode == D3D11_TEXTURE_ADDRESS_WRAP ? VK_SAMPLER_ADDRESS_MODE_REPEAT : mode == D3D11_TEXTURE_ADDRESS_MIRROR ? VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT :
            mode == D3D11_TEXTURE_ADDRESS_BORDER ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    };
    const UINT filter = desc->Filter;
    VkSamplerCreateInfo info = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    info.minFilter = (filter & 0x10) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST; info.magFilter = (filter & 0x4) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    info.mipmapMode = (filter & 0x1) ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.addressModeU = address(desc->AddressU); info.addressModeV = address(desc->AddressV); info.addressModeW = address(desc->AddressW);
    info.mipLodBias = std::min(std::max(desc->MipLODBias, -m_Core.Limits().maxSamplerLodBias), m_Core.Limits().maxSamplerLodBias);
    info.anisotropyEnable = (filter & 0x40) != 0; info.maxAnisotropy = std::min(float(std::max(1u, desc->MaxAnisotropy)), m_Core.Limits().maxSamplerAnisotropy);
    info.compareEnable = (filter & 0x80) != 0; info.compareOp = Compare(desc->ComparisonFunc);
    info.minLod = std::max(0.f, desc->MinLOD); info.maxLod = std::max(info.minLod, std::min(desc->MaxLOD, VK_LOD_CLAMP_NONE));
    const float* border = desc->BorderColor;
    info.borderColor = border[0] > .5f ? VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE : border[3] > .5f ? VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    C_LayerSampler* created = new C_LayerSampler(this, *desc);
    if (vkCreateSampler(m_Core.Device(), &info, nullptr, &created->m_Sampler) != VK_SUCCESS) { created->Release(); return E_FAIL; }
    *state = created;
    return S_OK;
}
C_LayerSampler::~C_LayerSampler()
{
    const VkDevice device = m_Owner->Core().Device(); const VkSampler sampler = m_Sampler;
    m_Owner->Core().Release([=] { vkDestroySampler(device, sampler, nullptr); });
}

HRESULT C_LayerDevice::CheckMultisampleQualityLevels(DXGI_FORMAT format, UINT samples, UINT* levels)
{
    if (!levels) return E_INVALIDARG;
    *levels = 0;
    const S_Format* found = FindFormat(format);
    if (!found || !samples || samples > 16 || (samples & (samples - 1))) return S_OK;
    VkImageFormatProperties properties;
    const VkImageUsageFlags usage = (found->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (vkGetPhysicalDeviceImageFormatProperties(m_Core.Physical(), found->format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, 0, &properties) == VK_SUCCESS)
        *levels = (properties.sampleCounts & samples) ? 1 : 0;
    return S_OK;
}

// ---- pipelines -----------------------------------------------------------------

size_t C_LayerDevice::S_KeyHash::operator()(const S_PipelineKey& key) const { return size_t(ShaderKey(&key, sizeof(key))); }

VkPipelineLayout C_LayerDevice::ProgramLayout(const S_Shader& vertex, const S_Shader* pixel)
{
    VkPipelineLayout& layout = m_Layouts[uint64_t(vertex.id) << 32 | (pixel ? pixel->id : 0)];
    if (layout) return layout;
    const VkDescriptorSetLayout sets[2] = {vertex.layout, pixel ? pixel->layout : m_EmptyLayout};
    VkPipelineLayoutCreateInfo info = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; info.setLayoutCount = 2; info.pSetLayouts = sets;
    vkCreatePipelineLayout(m_Core.Device(), &info, nullptr, &layout);
    return layout;
}

VkPipeline C_LayerDevice::Pipeline(const S_PipelineKey& key, const S_Shader& vertex, const S_Shader* pixel, const C_LayerInputLayout* input)
{
    const auto found = m_Pipelines.find(key);
    if (found != m_Pipelines.end()) return found->second;

    std::vector<VkVertexInputAttributeDescription> attributes; std::vector<VkVertexInputBindingDescription> streams; uint32_t slots = 0;
    for (uint32_t location : vertex.inputs)
    {
        VkVertexInputAttributeDescription attribute = {location, ZeroSlot, VK_FORMAT_R32G32B32A32_SFLOAT, 0};
        if (input) for (const auto& item : input->m_Attributes) if (item.location == location) attribute = item;
        attributes.push_back(attribute); slots |= 1u << attribute.binding;
    }
    for (uint32_t slot = 0; slot < VertexSlots; ++slot)
        if (slots & (1u << slot)) streams.push_back({slot, 0, input && (input->m_InstanceSlots & (1u << slot)) ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX});
    VkPipelineVertexInputStateCreateInfo vertexInput = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vertexInput.vertexAttributeDescriptionCount = uint32_t(attributes.size()); vertexInput.pVertexAttributeDescriptions = attributes.data();
    vertexInput.vertexBindingDescriptionCount = uint32_t(streams.size()); vertexInput.pVertexBindingDescriptions = streams.data();

    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = vertex.module; stages[0].pName = vertex.entry.c_str();
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = pixel ? pixel->module : VK_NULL_HANDLE; stages[1].pName = pixel ? pixel->entry.c_str() : nullptr;
    VkPipelineInputAssemblyStateCreateInfo assembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = key.topologyClass == 0 ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST : key.topologyClass == 1 ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; viewport.viewportCount = viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; raster.lineWidth = 1;
    raster.polygonMode = key.fill == D3D11_FILL_WIREFRAME ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL; raster.depthClampEnable = !key.clip;
    VkPipelineMultisampleStateCreateInfo samples = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VkSampleCountFlagBits(key.samples); samples.pSampleMask = &key.mask; samples.alphaToCoverageEnable = key.blend.AlphaToCoverageEnable != 0;
    VkPipelineDepthStencilStateCreateInfo depth = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO}; depth.maxDepthBounds = 1;
    VkPipelineColorBlendAttachmentState blends[8] = {}; uint32_t colours = 0;
    for (uint32_t i = 0; i < 8; ++i)
    {
        if (key.colours[i]) colours = i + 1;
        const D3D11_RENDER_TARGET_BLEND_DESC& from = key.blend.RenderTarget[key.blend.IndependentBlendEnable ? i : 0];
        blends[i] = {VkBool32(from.BlendEnable != 0), Factor(from.SrcBlend), Factor(from.DestBlend), Operation(from.BlendOp),
            Factor(from.SrcBlendAlpha), Factor(from.DestBlendAlpha), Operation(from.BlendOpAlpha), from.RenderTargetWriteMask};
    }
    VkPipelineColorBlendStateCreateInfo blending = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; blending.attachmentCount = colours; blending.pAttachments = blends;
    const VkDynamicState dynamics[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS, VK_DYNAMIC_STATE_STENCIL_REFERENCE,
        VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE, VK_DYNAMIC_STATE_CULL_MODE,
        VK_DYNAMIC_STATE_FRONT_FACE, VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY, VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
        VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, VK_DYNAMIC_STATE_STENCIL_OP, VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE};
    VkPipelineDynamicStateCreateInfo dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO}; dynamic.dynamicStateCount = uint32_t(std::size(dynamics)); dynamic.pDynamicStates = dynamics;
    VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO}; rendering.colorAttachmentCount = colours; rendering.pColorAttachmentFormats = key.colours;
    rendering.depthAttachmentFormat = key.depth; rendering.stencilAttachmentFormat = key.depth == VK_FORMAT_D32_SFLOAT_S8_UINT ? key.depth : VK_FORMAT_UNDEFINED;
    VkGraphicsPipelineCreateInfo info = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &rendering};
    info.stageCount = pixel ? 2 : 1; info.pStages = stages; info.pVertexInputState = &vertexInput; info.pInputAssemblyState = &assembly; info.pViewportState = &viewport;
    info.pRasterizationState = &raster; info.pMultisampleState = &samples; info.pDepthStencilState = &depth; info.pColorBlendState = &blending; info.pDynamicState = &dynamic;
    info.layout = ProgramLayout(vertex, pixel);
    VkPipeline pipeline = VK_NULL_HANDLE;
    const VkResult result = vkCreateGraphicsPipelines(m_Core.Device(), m_Core.PipelineCache(), 1, &info, nullptr, &pipeline);
    if (result != VK_SUCCESS) Log("vulkan layer: pipeline creation failed (%d)", int(result));
    m_Pipelines[key] = pipeline; // a failure is remembered, not retried every draw
    return pipeline;
}

// ---- context state ---------------------------------------------------------------

void C_LayerContext::ClearState()
{
    C_Lock lock(m_Lock);
    EndPass();
    m_VertexShader = nullptr; m_PixelShader = nullptr; m_Layout = nullptr; m_IndexBuffer = nullptr; m_Blend = nullptr; m_Depth = nullptr; m_Raster = nullptr; m_DepthTarget = nullptr;
    for (S_Stage& stage : m_Stages) stage = S_Stage();
    for (auto& buffer : m_VertexBuffers) buffer = nullptr;
    for (auto& target : m_Targets) target = nullptr;
    m_Topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED; m_SampleMask = ~0u; m_StencilReference = 0; m_Viewports.clear(); m_Scissor = {};
    for (float& value : m_BlendFactor) value = 1;
}

void C_LayerContext::IASetInputLayout(ID3D11InputLayout* layout) { C_Lock lock(m_Lock); m_Layout = layout; }
void C_LayerContext::IAGetInputLayout(ID3D11InputLayout** layout) { C_Lock lock(m_Lock); m_Layout.CopyTo(layout); }
void C_LayerContext::IASetVertexBuffers(UINT start, UINT count, ID3D11Buffer* const* buffers, const UINT* strides, const UINT* offsets)
{
    C_Lock lock(m_Lock);
    for (UINT i = 0; i < count && start + i < VertexSlots; ++i) { m_VertexBuffers[start + i] = buffers[i]; m_Strides[start + i] = strides[i]; m_Offsets[start + i] = offsets[i]; }
}
void C_LayerContext::IAGetVertexBuffers(UINT start, UINT count, ID3D11Buffer** buffers, UINT* strides, UINT* offsets)
{
    C_Lock lock(m_Lock);
    if (buffers) Fetch(m_VertexBuffers, start, count, buffers);
    for (UINT i = 0; i < count && start + i < VertexSlots; ++i) { if (strides) strides[i] = m_Strides[start + i]; if (offsets) offsets[i] = m_Offsets[start + i]; }
}
void C_LayerContext::IASetIndexBuffer(ID3D11Buffer* buffer, DXGI_FORMAT format, UINT offset) { C_Lock lock(m_Lock); m_IndexBuffer = buffer; m_IndexFormat = format; m_IndexOffset = offset; }
void C_LayerContext::IAGetIndexBuffer(ID3D11Buffer** buffer, DXGI_FORMAT* format, UINT* offset)
{
    C_Lock lock(m_Lock);
    if (buffer) m_IndexBuffer.CopyTo(buffer);
    if (format) *format = m_IndexFormat;
    if (offset) *offset = m_IndexOffset;
}

bool C_LayerContext::IsTarget(const C_Texture* texture) const
{
    if (m_DepthTarget && static_cast<C_LayerDepthView*>(m_DepthTarget.Get())->m_Texture == texture) return true;
    for (const auto& target : m_Targets) if (target && static_cast<C_LayerTargetView*>(target.Get())->m_Texture == texture) return true;
    return false;
}

void C_LayerContext::SetViews(S_Stage& stage, UINT start, UINT count, ID3D11ShaderResourceView* const* views)
{
    C_Lock lock(m_Lock);
    for (UINT i = 0; i < count && start + i < stage.views.size(); ++i)
    {
        ID3D11ShaderResourceView* view = views ? views[i] : nullptr;
        if (view && IsTarget(static_cast<C_LayerShaderView*>(view)->m_Texture)) view = nullptr; // D3D11 refuses to read a bound target
        if (stage.views[start + i].Get() != view) { stage.views[start + i] = view; stage.setsDirty = true; }
    }
}

void C_LayerContext::OMSetRenderTargets(UINT count, ID3D11RenderTargetView* const* targets, ID3D11DepthStencilView* depth)
{
    C_Lock lock(m_Lock);
    bool changed = m_DepthTarget.Get() != depth;
    for (UINT i = 0; i < 8; ++i) changed |= m_Targets[i].Get() != (targets && i < count ? targets[i] : nullptr);
    if (!changed) return;
    EndPass();
    m_DepthTarget = depth;
    for (UINT i = 0; i < 8; ++i) m_Targets[i] = targets && i < count ? targets[i] : nullptr;
    for (S_Stage& stage : m_Stages)
        for (auto& view : stage.views)
            if (view && IsTarget(static_cast<C_LayerShaderView*>(view.Get())->m_Texture)) { view = nullptr; stage.setsDirty = true; }
}
void C_LayerContext::OMGetRenderTargets(UINT count, ID3D11RenderTargetView** targets, ID3D11DepthStencilView** depth)
{
    C_Lock lock(m_Lock);
    if (targets) Fetch(m_Targets, 0, count, targets);
    if (depth) m_DepthTarget.CopyTo(depth);
}
void C_LayerContext::OMSetBlendState(ID3D11BlendState* state, const FLOAT factor[4], UINT mask)
{
    C_Lock lock(m_Lock);
    m_Blend = state; m_SampleMask = mask;
    for (int i = 0; i < 4; ++i) m_BlendFactor[i] = factor ? factor[i] : 1;
}
void C_LayerContext::OMGetBlendState(ID3D11BlendState** state, FLOAT factor[4], UINT* mask)
{
    C_Lock lock(m_Lock);
    if (state) m_Blend.CopyTo(state);
    if (factor) memcpy(factor, m_BlendFactor, sizeof(m_BlendFactor));
    if (mask) *mask = m_SampleMask;
}
void C_LayerContext::RSSetViewports(UINT count, const D3D11_VIEWPORT* viewports) { C_Lock lock(m_Lock); m_Viewports.assign(viewports, viewports + count); }
void C_LayerContext::RSGetViewports(UINT* count, D3D11_VIEWPORT* viewports)
{
    C_Lock lock(m_Lock);
    const UINT available = UINT(m_Viewports.size());
    if (viewports) for (UINT i = 0; i < *count; ++i) viewports[i] = i < available ? m_Viewports[i] : D3D11_VIEWPORT{};
    else *count = available;
}

// ---- draws -----------------------------------------------------------------------

void C_LayerContext::EndPass()
{
    if (m_InPass) vkCmdEndRendering(m_Owner->Core().Commands());
    m_InPass = false;
}

bool C_LayerContext::BindStage(VkCommandBuffer commands, VkPipelineLayout layout, UINT index, const S_Shader& shader)
{
    if (shader.bindings.empty()) return true;
    S_Stage& stage = m_Stages[index];
    C_Core& core = m_Owner->Core();
    std::array<VkBuffer, 14> buffers = {}; uint32_t offsets[14]; uint32_t count = 0;
    for (const auto& item : shader.bindings)
    {
        if (item.type != VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) continue;
        C_LayerBuffer* buffer = item.binding < 14 ? static_cast<C_LayerBuffer*>(stage.constants[item.binding].Get()) : nullptr;
        const S_Slice slice = buffer && buffer->IsConstant() ? buffer->ConstantSlice() : S_Slice{m_Owner->NullBuffer(), 0, nullptr};
        if (!slice.buffer) return false;
        buffers[count] = slice.buffer; offsets[count++] = uint32_t(slice.offset);
    }
    if (stage.setsDirty || stage.setValue != core.RecordingValue() || stage.setShader != &shader || stage.setBuffers != buffers)
    {
        stage.set = core.AllocateSet(shader.layout);
        if (!stage.set) return false;
        VkWriteDescriptorSet writes[48]; VkDescriptorBufferInfo bufferInfos[14]; VkDescriptorImageInfo imageInfos[32]; uint32_t written = 0, usedBuffers = 0, usedImages = 0;
        for (const auto& item : shader.bindings)
        {
            VkWriteDescriptorSet& write = writes[written++]; write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = stage.set; write.dstBinding = item.binding; write.descriptorCount = 1; write.descriptorType = item.type;
            if (item.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC)
            {
                C_LayerBuffer* buffer = item.binding < 14 ? static_cast<C_LayerBuffer*>(stage.constants[item.binding].Get()) : nullptr;
                D3D11_BUFFER_DESC desc = {}; if (buffer) buffer->GetDesc(&desc);
                bufferInfos[usedBuffers] = {buffers[usedBuffers], 0, desc.ByteWidth ? std::min<VkDeviceSize>(desc.ByteWidth, core.Limits().maxUniformBufferRange) : 65536};
                write.pBufferInfo = &bufferInfos[usedBuffers++];
                continue;
            }
            VkDescriptorImageInfo& image = imageInfos[usedImages++]; image = {}; write.pImageInfo = &image;
            if (item.type == VK_DESCRIPTOR_TYPE_SAMPLER)
            {
                const auto* sampler = static_cast<C_LayerSampler*>(stage.samplers[(item.binding - SamplerShift) % 16].Get());
                image.sampler = sampler ? sampler->m_Sampler : m_Owner->NullSampler();
                continue;
            }
            const auto* view = static_cast<C_LayerShaderView*>(stage.views[(item.binding - TextureShift) % 16].Get());
            bool usable = view != nullptr;
            if (view)
            {
                const D3D11_SRV_DIMENSION wanted = item.view == VK_IMAGE_VIEW_TYPE_3D ? D3D11_SRV_DIMENSION_TEXTURE3D : item.view == VK_IMAGE_VIEW_TYPE_CUBE ? D3D11_SRV_DIMENSION_TEXTURECUBE : D3D11_SRV_DIMENSION_TEXTURE2D;
                D3D11_SHADER_RESOURCE_VIEW_DESC desc; const_cast<C_LayerShaderView*>(view)->GetDesc(&desc);
                usable = desc.ViewDimension == wanted; // a mismatched view reads as zero
            }
            image.imageView = usable ? view->m_Range.view : m_Owner->NullView(item.view); image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
        vkUpdateDescriptorSets(core.Device(), written, writes, 0, nullptr);
        stage.setsDirty = false; stage.setValue = core.RecordingValue(); stage.setShader = &shader; stage.setBuffers = buffers;
    }
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, index, 1, &stage.set, count, offsets);
    return true;
}

bool C_LayerContext::PrepareDraw(VkCommandBuffer& commands)
{
    C_Core& core = m_Owner->Core();
    if (!m_VertexShader || m_Viewports.empty() || m_Topology == D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED) return false;
    commands = core.Commands();
    if (!commands) commands = core.BeginFrame();
    if (!commands) return false;
    const S_Shader& vertex = *static_cast<C_LayerVertexShader*>(m_VertexShader.Get())->m_Shader;
    const S_Shader* pixel = m_PixelShader ? static_cast<C_LayerPixelShader*>(m_PixelShader.Get())->m_Shader : nullptr;

    // Layout changes cannot happen inside a pass. Most draws find none to make.
    const S_Shader* shaders[2] = {&vertex, pixel};
    for (int i = 0; i < 2; ++i)
        if (shaders[i]) for (const auto& item : shaders[i]->bindings)
        {
            if (item.type != VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) continue;
            const auto* view = static_cast<C_LayerShaderView*>(m_Stages[i].views[(item.binding - TextureShift) % 16].Get());
            if (!view) continue;
            C_Texture& texture = *view->m_Texture; const S_ViewRange& range = view->m_Range; bool ready = true;
            for (UINT l = range.layer; l < range.layer + range.layers; ++l)
                for (UINT m = range.level; m < range.level + range.levels; ++m) ready &= texture.layouts[l * texture.levels + m] == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            if (ready) continue;
            EndPass();
            texture.Transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, range.level, range.levels, range.layer, range.layers);
        }

    C_LayerDevice::S_PipelineKey key; memset(&key, 0, sizeof(key));
    key.samples = 1;
    VkExtent2D area = {~0u, ~0u};
    VkRenderingAttachmentInfo colours[8] = {}, depth = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}; uint32_t colourCount = 0;
    const auto attach = [&](VkRenderingAttachmentInfo& info, C_Texture& texture, const S_ViewRange& range, VkImageLayout layout)
    {
        info = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}; info.imageView = range.view; info.imageLayout = layout; info.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; info.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        if (!m_InPass) texture.Transition(commands, layout, range.level, 1, range.layer, 1);
        area.width = std::min(area.width, std::max(1u, texture.extent.width >> range.level)); area.height = std::min(area.height, std::max(1u, texture.extent.height >> range.level));
        key.samples = texture.samples;
    };
    for (uint32_t i = 0; i < 8; ++i)
    {
        colours[i] = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        const auto* target = static_cast<C_LayerTargetView*>(m_Targets[i].Get());
        if (!target) continue;
        attach(colours[i], *target->m_Texture, target->m_Range, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        key.colours[i] = FindFormat(target->m_Range.format)->format; colourCount = i + 1;
    }
    const auto* depthView = static_cast<C_LayerDepthView*>(m_DepthTarget.Get());
    if (depthView) { attach(depth, *depthView->m_Texture, depthView->m_Range, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL); key.depth = depthView->m_Texture->format->format; }
    if (!colourCount && !depthView) return false;
    if (!m_InPass)
    {
        VkRenderingInfo pass = {VK_STRUCTURE_TYPE_RENDERING_INFO}; pass.renderArea.extent = area; pass.layerCount = 1; pass.colorAttachmentCount = colourCount; pass.pColorAttachments = colours;
        if (depthView) { pass.pDepthAttachment = &depth; if (depthView->m_Texture->format->aspect & VK_IMAGE_ASPECT_STENCIL_BIT) pass.pStencilAttachment = &depth; }
        vkCmdBeginRendering(commands, &pass);
        m_InPass = true;
    }

    const D3D11_RASTERIZER_DESC raster = m_Raster ? static_cast<C_LayerRaster*>(m_Raster.Get())->m_Desc : CD3D11_RASTERIZER_DESC(CD3D11_DEFAULT());
    const D3D11_DEPTH_STENCIL_DESC depthState = m_Depth ? static_cast<C_LayerDepth*>(m_Depth.Get())->m_Desc : CD3D11_DEPTH_STENCIL_DESC(CD3D11_DEFAULT());
    const C_LayerInputLayout* input = static_cast<C_LayerInputLayout*>(m_Layout.Get());
    const VkPrimitiveTopology topology = Topology(m_Topology);
    key.vertex = vertex.id; key.pixel = pixel ? pixel->id : 0; key.layout = input ? input->m_Id : 0; key.mask = m_SampleMask; key.topologyClass = TopologyClass(topology);
    // Copy fields, not the struct: its padding would make equal states differ.
    const D3D11_BLEND_DESC blend = m_Blend ? static_cast<C_LayerBlend*>(m_Blend.Get())->m_Desc : CD3D11_BLEND_DESC(CD3D11_DEFAULT());
    key.blend.AlphaToCoverageEnable = blend.AlphaToCoverageEnable; key.blend.IndependentBlendEnable = blend.IndependentBlendEnable;
    for (int i = 0; i < (blend.IndependentBlendEnable ? 8 : 1); ++i)
    {
        const D3D11_RENDER_TARGET_BLEND_DESC& from = blend.RenderTarget[i]; D3D11_RENDER_TARGET_BLEND_DESC& to = key.blend.RenderTarget[i];
        to.RenderTargetWriteMask = from.RenderTargetWriteMask; to.BlendEnable = from.BlendEnable;
        if (!from.BlendEnable) continue;
        to.SrcBlend = from.SrcBlend; to.DestBlend = from.DestBlend; to.BlendOp = from.BlendOp; to.SrcBlendAlpha = from.SrcBlendAlpha; to.DestBlendAlpha = from.DestBlendAlpha; to.BlendOpAlpha = from.BlendOpAlpha;
    }
    key.fill = raster.FillMode; key.clip = raster.DepthClipEnable != 0;
    const VkPipeline pipeline = m_Owner->Pipeline(key, vertex, pixel, input);
    if (!pipeline) return false;
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

    const D3D11_VIEWPORT& from = m_Viewports[0];
    const VkViewport viewport = {from.TopLeftX, from.TopLeftY + from.Height, from.Width, -from.Height, from.MinDepth, from.MaxDepth}; // D3D clip space has +y up
    VkRect2D scissor = {{0, 0}, area};
    if (raster.ScissorEnable)
    {
        const LONG left = std::max(0l, m_Scissor.left), top = std::max(0l, m_Scissor.top);
        scissor = {{left, top}, {uint32_t(std::max(0l, m_Scissor.right - left)), uint32_t(std::max(0l, m_Scissor.bottom - top))}};
    }
    vkCmdSetViewport(commands, 0, 1, &viewport); vkCmdSetScissor(commands, 0, 1, &scissor);
    vkCmdSetBlendConstants(commands, m_BlendFactor);
    vkCmdSetPrimitiveTopology(commands, topology);
    vkCmdSetPrimitiveRestartEnable(commands, topology == VK_PRIMITIVE_TOPOLOGY_LINE_STRIP || topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
    vkCmdSetCullMode(commands, raster.CullMode == D3D11_CULL_NONE ? VK_CULL_MODE_NONE : raster.CullMode == D3D11_CULL_FRONT ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_BACK_BIT);
    vkCmdSetFrontFace(commands, raster.FrontCounterClockwise ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE);
    vkCmdSetDepthBiasEnable(commands, raster.DepthBias || raster.SlopeScaledDepthBias != 0);
    vkCmdSetDepthBias(commands, float(raster.DepthBias), 0, raster.SlopeScaledDepthBias);
    vkCmdSetDepthTestEnable(commands, depthState.DepthEnable != 0);
    vkCmdSetDepthWriteEnable(commands, depthState.DepthEnable && depthState.DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ALL);
    vkCmdSetDepthCompareOp(commands, Compare(depthState.DepthFunc));
    vkCmdSetStencilTestEnable(commands, depthState.StencilEnable != 0);
    const D3D11_DEPTH_STENCILOP_DESC* faces[2] = {&depthState.FrontFace, &depthState.BackFace};
    for (int i = 0; i < 2; ++i)
        vkCmdSetStencilOp(commands, i ? VK_STENCIL_FACE_BACK_BIT : VK_STENCIL_FACE_FRONT_BIT, Stencil(faces[i]->StencilFailOp), Stencil(faces[i]->StencilPassOp), Stencil(faces[i]->StencilDepthFailOp), Compare(faces[i]->StencilFunc));
    vkCmdSetStencilCompareMask(commands, VK_STENCIL_FACE_FRONT_AND_BACK, depthState.StencilReadMask);
    vkCmdSetStencilWriteMask(commands, VK_STENCIL_FACE_FRONT_AND_BACK, depthState.StencilWriteMask);
    vkCmdSetStencilReference(commands, VK_STENCIL_FACE_FRONT_AND_BACK, m_StencilReference);

    const VkPipelineLayout layout = m_Owner->ProgramLayout(vertex, pixel);
    if (!BindStage(commands, layout, 0, vertex) || (pixel && !BindStage(commands, layout, 1, *pixel))) return false;

    uint32_t slots = 0;
    for (uint32_t location : vertex.inputs)
    {
        uint32_t slot = ZeroSlot;
        if (input) for (const auto& item : input->m_Attributes) if (item.location == location) slot = item.binding;
        slots |= 1u << slot;
    }
    for (uint32_t slot = 0; slot < VertexSlots; ++slot)
    {
        if (!(slots & (1u << slot))) continue;
        C_LayerBuffer* buffer = static_cast<C_LayerBuffer*>(m_VertexBuffers[slot].Get());
        const VkBuffer source = buffer ? buffer->Buffer() : m_Owner->NullBuffer(); const VkDeviceSize offset = buffer ? m_Offsets[slot] : 0, stride = buffer ? m_Strides[slot] : 0;
        vkCmdBindVertexBuffers2(commands, slot, 1, &source, &offset, nullptr, &stride);
        if (buffer) buffer->MarkUsed();
    }
    return true;
}

void C_LayerContext::Draw(UINT vertices, UINT start)
{
    C_Lock lock(m_Lock);
    VkCommandBuffer commands;
    if (vertices && PrepareDraw(commands)) vkCmdDraw(commands, vertices, 1, start, 0);
}

void C_LayerContext::DrawIndexed(UINT indices, UINT start, INT base)
{
    C_Lock lock(m_Lock);
    VkCommandBuffer commands;
    C_LayerBuffer* buffer = static_cast<C_LayerBuffer*>(m_IndexBuffer.Get());
    if (!indices || !buffer || !PrepareDraw(commands)) return;
    vkCmdBindIndexBuffer(commands, buffer->Buffer(), m_IndexOffset, m_IndexFormat == DXGI_FORMAT_R32_UINT ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
    buffer->MarkUsed();
    vkCmdDrawIndexed(commands, indices, 1, start, base, 0);
}

// ---- queries ---------------------------------------------------------------------

HRESULT C_LayerDevice::CreateQuery(const D3D11_QUERY_DESC* desc, ID3D11Query** query)
{
    if (!desc) return E_INVALIDARG;
    if (desc->Query != D3D11_QUERY_OCCLUSION && desc->Query != D3D11_QUERY_TIMESTAMP && desc->Query != D3D11_QUERY_TIMESTAMP_DISJOINT && desc->Query != D3D11_QUERY_EVENT) return E_NOTIMPL;
    if (query) *query = new C_LayerQuery(this, *desc);
    return query ? S_OK : S_FALSE;
}
uint32_t C_LayerDevice::TakeQuery(bool timestamp)
{
    std::lock_guard<std::mutex> lock(m_QueryLock);
    if (m_FreeQueries[timestamp].empty()) return UINT32_MAX;
    const uint32_t slot = m_FreeQueries[timestamp].back(); m_FreeQueries[timestamp].pop_back();
    vkResetQueryPool(m_Core.Device(), m_QueryPools[timestamp], slot, 1);
    return slot;
}
void C_LayerDevice::ReturnQuery(bool timestamp, uint32_t slot)
{
    if (slot == UINT32_MAX) return;
    m_Core.Release([=] { std::lock_guard<std::mutex> lock(m_QueryLock); m_FreeQueries[timestamp].push_back(slot); });
}
C_LayerQuery::~C_LayerQuery() { m_Owner->ReturnQuery(m_Desc.Query == D3D11_QUERY_TIMESTAMP, m_Slot); }
UINT C_LayerQuery::GetDataSize() { return m_Desc.Query == D3D11_QUERY_TIMESTAMP_DISJOINT ? sizeof(D3D11_QUERY_DATA_TIMESTAMP_DISJOINT) : m_Desc.Query == D3D11_QUERY_EVENT ? sizeof(BOOL) : sizeof(UINT64); }

void C_LayerContext::Begin(ID3D11Asynchronous* asynchronous)
{
    if (!asynchronous) return;
    C_Lock lock(m_Lock);
    C_LayerQuery& query = *static_cast<C_LayerQuery*>(static_cast<ID3D11Query*>(asynchronous));
    if (query.m_Desc.Query != D3D11_QUERY_OCCLUSION) return;
    // The query brackets whole render passes, so passes can begin inside it.
    const VkCommandBuffer commands = Commands();
    m_Owner->ReturnQuery(false, query.m_Slot);
    query.m_Slot = m_Owner->TakeQuery(false);
    if (query.m_Slot == UINT32_MAX) return;
    vkCmdBeginQuery(commands, m_Owner->QueryPool(false), query.m_Slot, VK_QUERY_CONTROL_PRECISE_BIT);
    query.m_Active = true; query.m_Value = m_Owner->Core().RecordingValue();
}

void C_LayerContext::End(ID3D11Asynchronous* asynchronous)
{
    if (!asynchronous) return;
    C_Lock lock(m_Lock);
    C_LayerQuery& query = *static_cast<C_LayerQuery*>(static_cast<ID3D11Query*>(asynchronous));
    const VkCommandBuffer commands = Commands();
    if (query.m_Desc.Query == D3D11_QUERY_OCCLUSION)
    {
        // A flush in between ended the command buffer the query began in.
        if (query.m_Active && query.m_Value == m_Owner->Core().RecordingValue()) vkCmdEndQuery(commands, m_Owner->QueryPool(false), query.m_Slot);
        else if (query.m_Active) ReportMissing("occlusion query across a flush");
        query.m_Active = false;
    }
    else if (query.m_Desc.Query == D3D11_QUERY_TIMESTAMP)
    {
        m_Owner->ReturnQuery(true, query.m_Slot);
        query.m_Slot = m_Owner->TakeQuery(true);
        if (query.m_Slot != UINT32_MAX) vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, m_Owner->QueryPool(true), query.m_Slot);
    }
    query.m_Value = m_Owner->Core().RecordingValue();
}

HRESULT C_LayerContext::GetData(ID3D11Asynchronous* asynchronous, void* data, UINT bytes, UINT flags)
{
    if (!asynchronous) return E_INVALIDARG;
    C_Lock lock(m_Lock);
    C_LayerQuery& query = *static_cast<C_LayerQuery*>(static_cast<ID3D11Query*>(asynchronous));
    C_Core& core = m_Owner->Core();
    if (!query.m_Value || query.m_Active) return DXGI_ERROR_INVALID_CALL;
    if (query.m_Value == core.RecordingValue() && !(flags & D3D11_ASYNC_GETDATA_DONOTFLUSH)) Flush();
    if (!core.Completed(query.m_Value)) return S_FALSE;
    if (!data) return S_OK;
    if (bytes < query.GetDataSize()) return E_INVALIDARG;
    if (query.m_Desc.Query == D3D11_QUERY_EVENT) { *static_cast<BOOL*>(data) = TRUE; return S_OK; }
    if (query.m_Desc.Query == D3D11_QUERY_TIMESTAMP_DISJOINT)
    { *static_cast<D3D11_QUERY_DATA_TIMESTAMP_DISJOINT*>(data) = {UINT64(1e9 / core.Limits().timestampPeriod), FALSE}; return S_OK; }
    UINT64 value = 0;
    if (query.m_Slot != UINT32_MAX && vkGetQueryPoolResults(core.Device(), m_Owner->QueryPool(query.m_Desc.Query == D3D11_QUERY_TIMESTAMP), query.m_Slot, 1, sizeof(value), &value, 8, VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) return S_FALSE;
    memcpy(data, &value, sizeof(value));
    return S_OK;
}

} }
