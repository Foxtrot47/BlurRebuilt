// [Blur2PC][Vulkan] Pipelines of VulkanLayer.h: creation, and the two files that
// let the next run build them on worker threads before a draw asks for them.
//   pipelines.bin  every pipeline drawn so far, as S_PipelineRecord
//   driver.bin     the driver's VkPipelineCache data
#include "Display/Device/Vulkan/VulkanLayer.h"
#include "Display/Device/Vulkan/ShaderKey.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <set>

namespace Display { namespace Vulkan {

namespace
{
typedef std::chrono::steady_clock C_Clock;
double MillisecondsSince(C_Clock::time_point start) { return std::chrono::duration<double, std::milli>(C_Clock::now() - start).count(); }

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

// Change the magic number when S_PipelineRecord or its meaning changes.
struct S_FileHeader { uint32_t magic = 0x31504c42, record = sizeof(S_PipelineRecord); };
unsigned long long Checksum(const S_PipelineRecord& record) { return ShaderKey(&record.key, sizeof(record) - offsetof(S_PipelineRecord, key)); }

std::vector<char> ReadAll(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<char>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}
// Through a second file, so that a kill cannot leave a half-written one.
void Replace(const std::string& path, const std::vector<char>& data)
{
    const std::string temporary = path + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary);
        if (!file.write(data.data(), std::streamsize(data.size())).flush()) return;
    }
    MoveFileExA(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}
}

template<class T> static size_t HashWords(const T& key)
{
    static_assert(sizeof(key) % 8 == 0, "hashed in 64-bit words");
    uint64_t words[sizeof(key) / 8], hash = 0; memcpy(words, &key, sizeof(key));
    for (uint64_t word : words) { hash = (hash ^ word) * 0x9e3779b97f4a7c15ull; hash ^= hash >> 32; }
    return size_t(hash);
}
size_t C_LayerDevice::S_KeyHash::operator()(const S_PipelineKey& key) const { return HashWords(key); }
size_t C_LayerDevice::S_KeyHash::operator()(const S_DrawKey& key) const { return HashWords(key); }

S_BlendKey::S_BlendKey(const D3D11_BLEND_DESC& from)
{
    memset(&desc, 0, sizeof(desc)); // field by field: the padding of the source is not defined
    desc.AlphaToCoverageEnable = from.AlphaToCoverageEnable; desc.IndependentBlendEnable = from.IndependentBlendEnable;
    for (int i = 0; i < (from.IndependentBlendEnable ? 8 : 1); ++i)
    {
        const D3D11_RENDER_TARGET_BLEND_DESC& a = from.RenderTarget[i]; D3D11_RENDER_TARGET_BLEND_DESC& b = desc.RenderTarget[i];
        b.RenderTargetWriteMask = a.RenderTargetWriteMask; b.BlendEnable = a.BlendEnable;
        if (!a.BlendEnable) continue;
        b.SrcBlend = a.SrcBlend; b.DestBlend = a.DestBlend; b.BlendOp = a.BlendOp; b.SrcBlendAlpha = a.SrcBlendAlpha; b.DestBlendAlpha = a.DestBlendAlpha; b.BlendOpAlpha = a.BlendOpAlpha;
    }
    id = ShaderKey(&desc, sizeof(desc));
}

VkPipelineLayout C_LayerDevice::ProgramLayout(const S_Shader& vertex, const S_Shader* pixel)
{
    std::lock_guard<std::mutex> lock(m_LayoutLock);
    VkPipelineLayout& layout = m_Layouts[{vertex.id, pixel ? pixel->id : 0}];
    if (layout) return layout;
    const VkDescriptorSetLayout sets[2] = {vertex.layout, pixel ? pixel->layout : m_EmptyLayout};
    VkPipelineLayoutCreateInfo info = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; info.setLayoutCount = 2; info.pSetLayouts = sets;
    vkCreatePipelineLayout(m_Core.Device(), &info, nullptr, &layout);
    return layout;
}

S_Program C_LayerDevice::Build(const S_PipelineKey& key, const S_Shader& vertex, const S_Shader* pixel,
    const VkVertexInputAttributeDescription* elements, uint32_t elementCount, uint32_t instanceSlots)
{
    std::vector<VkVertexInputAttributeDescription> attributes; std::vector<VkVertexInputBindingDescription> streams; uint32_t slots = 0;
    for (uint32_t location : vertex.inputs)
    {
        VkVertexInputAttributeDescription attribute = {location, ZeroSlot, VK_FORMAT_R32G32B32A32_SFLOAT, 0};
        for (uint32_t i = 0; i < elementCount; ++i) if (elements[i].location == location) attribute = elements[i];
        attributes.push_back(attribute); slots |= 1u << attribute.binding;
    }
    for (uint32_t slot = 0; slot < VertexSlots; ++slot)
        if (slots & (1u << slot)) streams.push_back({slot, 0, (instanceSlots & (1u << slot)) ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX});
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
    S_Program program; program.layout = info.layout; program.slots = slots;
    const VkResult result = vkCreateGraphicsPipelines(m_Core.Device(), m_Core.PipelineCache(), 1, &info, nullptr, &program.pipeline);
    if (result != VK_SUCCESS) Log("vulkan layer: pipeline creation failed (%d)", int(result));
    return program;
}

const S_Program& C_LayerDevice::Program(const S_DrawKey& draw, S_PipelineKey key, const D3D11_BLEND_DESC& blend, const S_Shader& vertex, const S_Shader* pixel, const C_LayerInputLayout* input)
{
    const auto known = m_Programs.find(draw);
    if (known != m_Programs.end()) return known->second;

    key.vertex = draw.vertex; key.pixel = draw.pixel; key.layout = draw.layout; key.mask = draw.mask; key.topologyClass = draw.topologyClass; key.fill = draw.fill; key.clip = draw.clip;
    memcpy(&key.blend, &blend, sizeof(blend));
    S_Program& program = m_Programs[draw]; // a failure is remembered, not retried every draw
    {
        std::unique_lock<std::mutex> lock(m_BuildLock);
        const auto queued = m_Builds.find(key);
        if (queued != m_Builds.end())
        {
            S_Build& build = queued->second;
            if (build.state == S_Build::Queued) build.state = S_Build::Taken; // the draw builds it; the workers pass over it
            else
            {
                m_BuildDone.wait(lock, [&] { return build.state == S_Build::Done; });
                if (build.program.pipeline) return program = build.program;
            }
        }
    }
    const auto start = C_Clock::now();
    const auto* elements = input ? input->m_Attributes.data() : nullptr; const uint32_t count = input ? uint32_t(input->m_Attributes.size()) : 0;
    program = Build(key, vertex, pixel, elements, count, input ? input->m_InstanceSlots : 0);
    const double milliseconds = MillisecondsSince(start);
    if (m_Cache.empty() || !program.pipeline) return program;

    std::lock_guard<std::mutex> lock(m_BuildLock);
    ++m_LateBuilds; m_LateMilliseconds += milliseconds; m_LateWorst = std::max(m_LateWorst, milliseconds);
    if (m_Builds.count(key) || count > VertexSlots) return program; // already on disk
    S_PipelineRecord record; memset(&record, 0, sizeof(record));
    record.key = key; record.instanceSlots = input ? input->m_InstanceSlots : 0; record.elementCount = count;
    std::copy(elements, elements + count, record.elements);
    strncpy_s(record.vertex, vertex.name.c_str(), _TRUNCATE); if (pixel) strncpy_s(record.pixel, pixel->name.c_str(), _TRUNCATE);
    record.check = Checksum(record);
    m_NewRecords.push_back(record);
    return program;
}

// ---- files and worker threads --------------------------------------------------

void C_LayerDevice::StartPipelines(const std::string& cache)
{
    m_Cache = cache;
    for (size_t at = 0; (at = cache.find_first_of("\\/", at + 1)) != std::string::npos;) CreateDirectoryA(cache.substr(0, at).c_str(), nullptr);
    CreateDirectoryA(cache.c_str(), nullptr);

    const std::vector<char> driver = ReadAll(cache + "\\driver.bin");
    unsigned long long check = 0;
    if (driver.size() > sizeof(check))
    {
        memcpy(&check, driver.data(), sizeof(check));
        if (check == ShaderKey(driver.data() + sizeof(check), driver.size() - sizeof(check)))
            m_Core.RestorePipelineCache(driver.data() + sizeof(check), driver.size() - sizeof(check));
    }

    const std::vector<char> list = ReadAll(cache + "\\pipelines.bin");
    const S_FileHeader header; bool whole = list.size() >= sizeof(header) && !memcmp(list.data(), &header, sizeof(header));
    if (whole)
    {
        size_t at = sizeof(header);
        for (; at + sizeof(S_PipelineRecord) <= list.size(); at += sizeof(S_PipelineRecord))
        {
            S_PipelineRecord record; memcpy(&record, list.data() + at, sizeof(record));
            if (record.check != Checksum(record) || record.elementCount > VertexSlots) break;
            if (m_Builds.emplace(record.key, S_Build()).second) m_Records.push_back(record);
        }
        whole = at == list.size();
    }
    if (!whole) // new, from another version, or cut short: keep the records that are sound
    {
        std::vector<char> data(sizeof(header) + m_Records.size() * sizeof(S_PipelineRecord));
        memcpy(data.data(), &header, sizeof(header));
        if (!m_Records.empty()) memcpy(data.data() + sizeof(header), m_Records.data(), data.size() - sizeof(header));
        Replace(cache + "\\pipelines.bin", data);
    }

    const unsigned workers = m_Records.empty() ? 0 : std::min(4u, std::max(1u, std::thread::hardware_concurrency() / 2));
    m_WorkersLeft = workers;
    for (unsigned i = 0; i < workers; ++i) m_Threads.emplace_back([this] { BuildQueued(); });
    m_Threads.emplace_back([this] { SaveLoop(); });
    for (std::thread& thread : m_Threads) SetThreadPriority(thread.native_handle(), THREAD_PRIORITY_BELOW_NORMAL);
}

void C_LayerDevice::BuildQueued()
{
    const auto start = C_Clock::now();
    for (size_t index; !m_Stop && (index = m_NextRecord++) < m_Records.size();)
    {
        const S_PipelineRecord& record = m_Records[index];
        S_Build* build;
        {
            std::lock_guard<std::mutex> lock(m_BuildLock);
            build = &m_Builds[record.key];
            if (build->state != S_Build::Queued) continue;
            build->state = S_Build::Building;
        }
        // A shader that a new library no longer has leaves the pipeline empty.
        const S_Shader* vertex = LoadShader(record.vertex); const S_Shader* pixel = record.pixel[0] ? LoadShader(record.pixel) : nullptr;
        S_Program program;
        if (vertex && (pixel || !record.pixel[0])) program = Build(record.key, *vertex, pixel, record.elements, record.elementCount, record.instanceSlots);
        {
            std::lock_guard<std::mutex> lock(m_BuildLock);
            build->program = program; build->state = S_Build::Done;
        }
        m_BuildDone.notify_all();
    }
    if (--m_WorkersLeft == 0 && !m_Stop) Log("Vulkan: %u stored pipelines ready after %.0f ms", unsigned(m_Records.size()), MillisecondsSince(start));
}

void C_LayerDevice::SaveLoop()
{
    std::unique_lock<std::mutex> lock(m_BuildLock);
    for (unsigned saved = 0; ;)
    {
        const bool stop = m_StopSaving.wait_for(lock, std::chrono::seconds(10), [this] { return m_Stop.load(); });
        if (saved != m_LateBuilds)
        {
            Log("Vulkan: %u pipelines built during drawing, %.1f ms in all, %.1f ms the longest", m_LateBuilds, m_LateMilliseconds, m_LateWorst);
            saved = m_LateBuilds;
            std::vector<S_PipelineRecord> records; records.swap(m_NewRecords);
            lock.unlock();
            if (!records.empty())
                std::ofstream(m_Cache + "\\pipelines.bin", std::ios::binary | std::ios::app).write(reinterpret_cast<const char*>(records.data()), std::streamsize(records.size() * sizeof(records[0])));
            unsigned long long check = 0; size_t bytes = 0;
            vkGetPipelineCacheData(m_Core.Device(), m_Core.PipelineCache(), &bytes, nullptr);
            std::vector<char> data(sizeof(check) + bytes);
            if (vkGetPipelineCacheData(m_Core.Device(), m_Core.PipelineCache(), &bytes, data.data() + sizeof(check)) == VK_SUCCESS)
            {
                data.resize(sizeof(check) + bytes);
                check = ShaderKey(data.data() + sizeof(check), bytes); memcpy(data.data(), &check, sizeof(check));
                Replace(m_Cache + "\\driver.bin", data);
            }
            lock.lock();
        }
        if (stop) return;
    }
}

void C_LayerDevice::StopPipelines()
{
    {
        std::lock_guard<std::mutex> lock(m_BuildLock); // so the saver cannot miss the change
        m_Stop = true;
    }
    m_StopSaving.notify_all();
    for (std::thread& thread : m_Threads) thread.join();
    m_Threads.clear();
    std::set<VkPipeline> pipelines; // a stored one that a draw used is in both maps
    for (auto& item : m_Builds) pipelines.insert(item.second.program.pipeline);
    for (auto& item : m_Programs) pipelines.insert(item.second.pipeline);
    for (VkPipeline pipeline : pipelines) vkDestroyPipeline(m_Core.Device(), pipeline, nullptr);
    for (auto& item : m_Layouts) vkDestroyPipelineLayout(m_Core.Device(), item.second, nullptr);
}

} }
