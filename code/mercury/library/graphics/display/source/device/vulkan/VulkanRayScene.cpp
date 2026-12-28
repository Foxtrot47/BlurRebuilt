// [Blur2PC][Vulkan] See VulkanRayScene.h.
#include "Display/Device/Vulkan/VulkanRayScene.h"
#include "triangle_list.h"
#include <algorithm>

namespace Display { namespace Vulkan {

namespace {
const uint32_t QuerySlots = 1024;
const VkDeviceSize ScratchBytes = 32 << 20; // meshes built together share this much
struct S_ListConstants { VkDeviceAddress source, target; uint32_t first, triangles, wide, strip; };

uint32_t Triangles(const S_RayGeometry& item) { return item.strip ? (item.indexCount > 2 ? item.indexCount - 2 : 0) : item.indexCount / 3; }

void Barrier(VkCommandBuffer commands, VkPipelineStageFlags2 from, VkAccessFlags2 written, VkPipelineStageFlags2 to, VkAccessFlags2 read)
{
    VkMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, from, written, to, read};
    VkDependencyInfo info = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; info.memoryBarrierCount = 1; info.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &info);
}
const VkPipelineStageFlags2 BuildStage = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR; // copies too
const VkAccessFlags2 StructureRead = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR, StructureWrite = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
}

// One frame's commands, filled on the render thread and run on the recorder's.
struct C_RayScene::S_Work
{
    struct S_Build
    {
        VkAccelerationStructureBuildGeometryInfoKHR info = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        std::vector<VkAccelerationStructureGeometryKHR> geometry; std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges;
        uint32_t query = UINT32_MAX;
    };
    std::vector<S_ListConstants> lists;
    std::vector<S_Build> meshes; S_Build top;
    std::vector<VkCopyAccelerationStructureInfoKHR> copies;
    VkPipeline toLists; VkPipelineLayout layout; VkQueryPool queries;

    void Run(VkCommandBuffer commands)
    {
        const VkPipelineStageFlags2 all = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        // Earlier frames may still trace, or build with the same scratch memory.
        Barrier(commands, all, VK_ACCESS_2_MEMORY_WRITE_BIT, BuildStage | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            StructureRead | StructureWrite | VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT);
        if (!lists.empty())
        {
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, toLists);
            for (const S_ListConstants& list : lists)
            {
                vkCmdPushConstants(commands, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(list), &list);
                vkCmdDispatch(commands, (list.triangles + 63) / 64, 1, 1);
            }
            Barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT, BuildStage, VK_ACCESS_2_SHADER_READ_BIT);
        }
        if (!meshes.empty())
        {
            std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos; std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> ranges;
            for (S_Build& build : meshes) { build.info.pGeometries = build.geometry.data(); infos.push_back(build.info); ranges.push_back(build.ranges.data()); }
            vkCmdBuildAccelerationStructuresKHR(commands, uint32_t(infos.size()), infos.data(), ranges.data());
            Barrier(commands, BuildStage, StructureWrite, BuildStage, StructureRead);
            for (const S_Build& build : meshes)
                if (build.query != UINT32_MAX) vkCmdWriteAccelerationStructuresPropertiesKHR(commands, 1, &build.info.dstAccelerationStructure, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, queries, build.query);
        }
        for (const auto& copy : copies) vkCmdCopyAccelerationStructureKHR(commands, &copy);
        if (!copies.empty()) Barrier(commands, BuildStage, StructureWrite, BuildStage, StructureRead);
        const VkAccelerationStructureBuildRangeInfoKHR* range = top.ranges.data(); top.info.pGeometries = top.geometry.data();
        vkCmdBuildAccelerationStructuresKHR(commands, 1, &top.info, &range);
        Barrier(commands, BuildStage, StructureWrite, all, StructureRead);
    }
};

bool C_RayScene::Initialise()
{
    if (!m_Core.RayTracing()) return false;
    const VkDevice device = m_Core.Device();
    VkPhysicalDeviceAccelerationStructurePropertiesKHR limits = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 properties = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &limits};
    vkGetPhysicalDeviceProperties2(m_Core.Physical(), &properties);
    m_ScratchAlignment = limits.minAccelerationStructureScratchOffsetAlignment;

    VkQueryPoolCreateInfo queries = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    queries.queryType = VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR; queries.queryCount = QuerySlots;
    if (vkCreateQueryPool(device, &queries, nullptr, &m_Queries) != VK_SUCCESS) return false;
    for (uint32_t i = 0; i < QuerySlots; ++i) m_FreeQueries.push_back(i);

    const VkPushConstantRange constants = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(S_ListConstants)};
    VkPipelineLayoutCreateInfo layout = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; layout.pushConstantRangeCount = 1; layout.pPushConstantRanges = &constants;
    if (vkCreatePipelineLayout(device, &layout, nullptr, &m_Layout) != VK_SUCCESS) return false;
    VkShaderModuleCreateInfo code = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; code.codeSize = sizeof(triangle_list); code.pCode = triangle_list;
    VkShaderModule shader = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device, &code, nullptr, &shader) != VK_SUCCESS) return false;
    VkComputePipelineCreateInfo pipeline = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; pipeline.layout = m_Layout;
    pipeline.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}; pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; pipeline.stage.module = shader; pipeline.stage.pName = "main";
    const VkResult result = vkCreateComputePipelines(device, m_Core.PipelineCache(), 1, &pipeline, nullptr, &m_ToLists);
    vkDestroyShaderModule(device, shader, nullptr);
    return result == VK_SUCCESS;
}

C_RayScene::~C_RayScene()
{
    for (auto& item : m_Meshes) { item.second.query = UINT32_MAX; Destroy(item.second); }
    Destroy(m_Top); m_Core.Destroy(m_Scratch); m_Core.Destroy(m_TopScratch);
    m_Core.Release([device = m_Core.Device(), queries = m_Queries, layout = m_Layout, pipeline = m_ToLists]
    { vkDestroyQueryPool(device, queries, nullptr); vkDestroyPipelineLayout(device, layout, nullptr); vkDestroyPipeline(device, pipeline, nullptr); });
}

uint32_t C_RayScene::AddMesh(std::vector<S_RayGeometry> geometry)
{
    S_Mesh mesh;
    for (const S_RayGeometry& item : geometry) if (Triangles(item)) { mesh.geometry.push_back(item); mesh.triangles += Triangles(item); }
    if (mesh.geometry.empty()) return 0;
    std::lock_guard<std::mutex> lock(m_Lock);
    m_Meshes.emplace(m_NextMesh, std::move(mesh)); m_Waiting.push_back(m_NextMesh);
    return m_NextMesh++;
}

void C_RayScene::RemoveMesh(uint32_t id)
{
    std::lock_guard<std::mutex> lock(m_Lock);
    const auto found = m_Meshes.find(id);
    if (found == m_Meshes.end()) return;
    Destroy(found->second); m_Meshes.erase(found);
    m_Waiting.erase(std::remove(m_Waiting.begin(), m_Waiting.end(), id), m_Waiting.end());
    m_Compacting.erase(std::remove(m_Compacting.begin(), m_Compacting.end(), id), m_Compacting.end());
}

void C_RayScene::Destroy(S_Mesh& mesh)
{
    m_Bytes -= mesh.structure.buffer.size;
    Destroy(mesh.structure); m_Core.Destroy(mesh.list);
    // A frame in flight may still write the query.
    if (mesh.query != UINT32_MAX) m_Core.Release([this, query = mesh.query] { std::lock_guard<std::mutex> lock(m_Lock); m_FreeQueries.push_back(query); });
}

VkDeviceAddress C_RayScene::Address(const S_Buffer& buffer) const
{
    VkBufferDeviceAddressInfo info = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO}; info.buffer = buffer.buffer;
    return vkGetBufferDeviceAddress(m_Core.Device(), &info);
}

bool C_RayScene::Create(S_Structure& structure, VkAccelerationStructureTypeKHR type, VkDeviceSize bytes)
{
    if (!m_Core.CreateBuffer(bytes, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false, structure.buffer)) return false;
    VkAccelerationStructureCreateInfoKHR info = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
    info.buffer = structure.buffer.buffer; info.size = bytes; info.type = type;
    if (vkCreateAccelerationStructureKHR(m_Core.Device(), &info, nullptr, &structure.handle) != VK_SUCCESS) return false;
    VkAccelerationStructureDeviceAddressInfoKHR address = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR}; address.accelerationStructure = structure.handle;
    structure.address = vkGetAccelerationStructureDeviceAddressKHR(m_Core.Device(), &address);
    return true;
}

void C_RayScene::Destroy(S_Structure& structure)
{
    if (structure.handle) m_Core.Release([device = m_Core.Device(), handle = structure.handle] { vkDestroyAccelerationStructureKHR(device, handle, nullptr); });
    m_Core.Destroy(structure.buffer);
    structure = S_Structure();
}

bool C_RayScene::Grow(S_Buffer& buffer, VkDeviceSize bytes, VkBufferUsageFlags usage)
{
    if (buffer.size >= bytes) return true;
    m_Core.Destroy(buffer);
    return m_Core.CreateBuffer(bytes, usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false, buffer);
}

bool C_RayScene::Compact(S_Work& work)
{
    for (size_t i = 0; i < m_Compacting.size();)
    {
        S_Mesh& mesh = m_Meshes[m_Compacting[i]];
        if (!m_Core.Completed(mesh.built)) { ++i; continue; }
        VkDeviceSize bytes = 0;
        const VkResult result = vkGetQueryPoolResults(m_Core.Device(), m_Queries, mesh.query, 1, sizeof(bytes), &bytes, sizeof(bytes), VK_QUERY_RESULT_64_BIT);
        if (result == VK_SUCCESS && bytes < mesh.structure.buffer.size)
        {
            S_Structure compacted;
            if (!Create(compacted, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, bytes)) return false;
            VkCopyAccelerationStructureInfoKHR copy = {VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_INFO_KHR};
            copy.src = mesh.structure.handle; copy.dst = compacted.handle; copy.mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_COMPACT_KHR;
            work.copies.push_back(copy);
            m_Bytes -= mesh.structure.buffer.size - bytes;
            Destroy(mesh.structure); mesh.structure = compacted;
        }
        m_FreeQueries.push_back(mesh.query); mesh.query = UINT32_MAX;
        m_Compacting[i] = m_Compacting.back(); m_Compacting.pop_back();
    }
    return true;
}

bool C_RayScene::BuildMeshes(S_Work& work, uint32_t triangleBudget)
{
    VkDeviceSize scratch = 0; uint32_t triangles = 0;
    std::vector<VkDeviceSize> offsets;
    while (!m_Waiting.empty() && (work.meshes.empty() || triangles < triangleBudget))
    {
        S_Mesh& mesh = m_Meshes[m_Waiting.front()];
        S_Work::S_Build build; std::vector<uint32_t> counts;
        if (!m_Core.CreateBuffer(VkDeviceSize(mesh.triangles) * 12, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, false, mesh.list)) return false;
        VkDeviceAddress list = Address(mesh.list);
        std::vector<S_ListConstants> lists;
        for (const S_RayGeometry& item : mesh.geometry)
        {
            S_Buffer vertices, indices; vertices.buffer = item.vertices; indices.buffer = item.indices;
            VkAccelerationStructureGeometryKHR geometry = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
            geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR; geometry.flags = item.opaque ? VK_GEOMETRY_OPAQUE_BIT_KHR : 0;
            auto& source = geometry.geometry.triangles; source = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
            // The fourth float is not a position, and a format with it need not be supported.
            source.vertexFormat = item.format == VK_FORMAT_R32G32B32A32_SFLOAT ? VK_FORMAT_R32G32B32_SFLOAT : item.format;
            source.vertexData.deviceAddress = Address(vertices) + item.vertexOffset; source.vertexStride = item.stride; source.maxVertex = item.vertexCount - 1;
            source.indexType = VK_INDEX_TYPE_UINT32; source.indexData.deviceAddress = list;
            const uint32_t count = Triangles(item);
            lists.push_back({Address(indices), list, item.firstIndex, count, item.wide, item.strip});
            build.geometry.push_back(geometry); build.ranges.push_back({count, 0, 0, 0}); counts.push_back(count);
            list += VkDeviceSize(count) * 12;
        }
        build.info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR; build.info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        build.info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR;
        build.info.geometryCount = uint32_t(build.geometry.size()); build.info.pGeometries = build.geometry.data();
        VkAccelerationStructureBuildSizesInfoKHR sizes = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        vkGetAccelerationStructureBuildSizesKHR(m_Core.Device(), VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &build.info, counts.data(), &sizes);
        const VkDeviceSize needed = (sizes.buildScratchSize + m_ScratchAlignment - 1) / m_ScratchAlignment * m_ScratchAlignment;
        if (!work.meshes.empty() && scratch + needed > ScratchBytes) { m_Core.Destroy(mesh.list); break; } // next frame
        if (!Create(mesh.structure, build.info.type, sizes.accelerationStructureSize)) return false;
        m_Bytes += sizes.accelerationStructureSize;
        build.info.dstAccelerationStructure = mesh.structure.handle;
        if (!m_FreeQueries.empty())
        {
            build.query = mesh.query = m_FreeQueries.back(); m_FreeQueries.pop_back();
            vkResetQueryPool(m_Core.Device(), m_Queries, mesh.query, 1);
            m_Compacting.push_back(m_Waiting.front());
        }
        mesh.built = m_Core.RecordingValue();
        work.lists.insert(work.lists.end(), lists.begin(), lists.end()); work.meshes.push_back(std::move(build));
        offsets.push_back(scratch); scratch += needed; triangles += mesh.triangles;
        m_Waiting.pop_front();
    }
    if (work.meshes.empty()) return true;
    if (!Grow(m_Scratch, std::max(scratch, ScratchBytes) + m_ScratchAlignment, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) return false;
    const VkDeviceAddress base = (Address(m_Scratch) + m_ScratchAlignment - 1) / m_ScratchAlignment * m_ScratchAlignment;
    for (size_t i = 0; i < offsets.size(); ++i) work.meshes[i].info.scratchData.deviceAddress = base + offsets[i];
    return true;
}

bool C_RayScene::BuildTop(S_Work& work, const std::vector<S_RayInstance>& instances)
{
    const S_Slice slice = m_Core.Upload(std::max<size_t>(1, instances.size()) * sizeof(VkAccelerationStructureInstanceKHR), 16);
    if (!slice.buffer) return false;
    auto* placed = static_cast<VkAccelerationStructureInstanceKHR*>(slice.data); uint32_t count = 0;
    for (const S_RayInstance& item : instances)
    {
        const auto mesh = m_Meshes.find(item.mesh);
        if (mesh == m_Meshes.end() || !mesh->second.structure.address) continue;
        VkAccelerationStructureInstanceKHR instance = {}; instance.transform = item.transform; instance.instanceCustomIndex = item.custom; instance.mask = item.mask;
        instance.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR; instance.accelerationStructureReference = mesh->second.structure.address;
        placed[count++] = instance;
    }
    S_Work::S_Build& build = work.top;
    VkAccelerationStructureGeometryKHR geometry = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR}; geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    geometry.geometry.instances = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
    S_Buffer source; source.buffer = slice.buffer; geometry.geometry.instances.data.deviceAddress = Address(source) + slice.offset;
    build.geometry.push_back(geometry); build.ranges.push_back({count, 0, 0, 0});
    build.info.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR; build.info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    build.info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR; build.info.geometryCount = 1; build.info.pGeometries = build.geometry.data();
    if (!m_Top.handle || count > m_TopCapacity)
    {
        const uint32_t capacity = std::max(1024u, count + count / 2);
        VkAccelerationStructureBuildSizesInfoKHR sizes = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        vkGetAccelerationStructureBuildSizesKHR(m_Core.Device(), VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &build.info, &capacity, &sizes);
        Destroy(m_Top);
        if (!Create(m_Top, build.info.type, sizes.accelerationStructureSize) || !Grow(m_TopScratch, sizes.buildScratchSize + m_ScratchAlignment, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) return false;
        m_TopCapacity = capacity;
    }
    build.info.dstAccelerationStructure = m_Top.handle;
    build.info.scratchData.deviceAddress = (Address(m_TopScratch) + m_ScratchAlignment - 1) / m_ScratchAlignment * m_ScratchAlignment;
    return true;
}

bool C_RayScene::Build(const std::vector<S_RayInstance>& instances, uint32_t triangleBudget)
{
    std::lock_guard<std::mutex> lock(m_Lock);
    std::unique_ptr<S_Work> work(new S_Work); work->toLists = m_ToLists; work->layout = m_Layout; work->queries = m_Queries;
    if (!Compact(*work) || !BuildMeshes(*work, triangleBudget) || !BuildTop(*work, instances)) return false;
    m_Core.Recorder().Record([work = work.release()](VkCommandBuffer commands) { work->Run(commands); delete work; });
    return true;
}

} }
