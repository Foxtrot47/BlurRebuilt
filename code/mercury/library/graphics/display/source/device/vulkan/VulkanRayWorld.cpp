// [Blur2PC][Vulkan] The engine's side of the ray tracing scene (RayScene.h) on
// top of C_RayScene, and the view that checks it against the drawn picture.
#include "Display/Device/RayScene.h"
#include "Display/Device/Vulkan/VulkanSwapChain.h"
#include "Display/Device/Vulkan/VulkanLayer.h"
#include "Display/Device/Vulkan/VulkanRayScene.h"
#include "ray_view.h"
#include <algorithm>
#include <cmath>

namespace Display { namespace Vulkan {

namespace {
struct S_ViewConstants { float clipToWorld[16], eye[3]; uint32_t difference; VkDeviceAddress scene, counts; };
struct S_Counts { uint32_t same, nearer, farther, missing, extra, empty, padding[2]; };
const uint32_t Slots = 4; // frames being recorded or drawn at once, and one to spare

// In double precision: world positions run to thousands of metres.
void Invert(const float (&from)[16], float (&to)[16])
{
    double rows[4][8] = {};
    for (int r = 0; r < 4; ++r) { for (int c = 0; c < 4; ++c) rows[r][c] = from[r * 4 + c]; rows[r][4 + r] = 1; }
    for (int c = 0; c < 4; ++c)
    {
        int pivot = c;
        for (int r = c + 1; r < 4; ++r) if (std::abs(rows[r][c]) > std::abs(rows[pivot][c])) pivot = r;
        std::swap(rows[c], rows[pivot]);
        const double scale = 1 / rows[c][c];
        for (double& value : rows[c]) value *= scale;
        for (int r = 0; r < 4; ++r)
        {
            const double factor = rows[r][c];
            if (r != c) for (int i = 0; i < 8; ++i) rows[r][i] -= rows[c][i] * factor;
        }
    }
    for (int i = 0; i < 16; ++i) to[i] = float(rows[i / 4][4 + i % 4]);
}
enum { BuildStart, BuildEnd, ViewStart, ViewEnd, Times };

class C_RayWorld : public I_RayScene
{
public:
    explicit C_RayWorld(C_LayerDevice& device) : m_Device(device), m_Core(device.Core()), m_Scene(device.Core()) {}
    ~C_RayWorld() override
    {
        m_Core.Destroy(m_Picture); m_Core.Destroy(m_Counts);
        m_Core.Release([device = m_Core.Device(), pool = m_Pool, times = m_Times, sets = m_SetLayout, layout = m_Layout, pipeline = m_Pipeline]
        {
            vkDestroyDescriptorPool(device, pool, nullptr); vkDestroyQueryPool(device, times, nullptr); vkDestroyDescriptorSetLayout(device, sets, nullptr);
            vkDestroyPipelineLayout(device, layout, nullptr); vkDestroyPipeline(device, pipeline, nullptr);
        });
    }
    bool Initialise()
    {
        char view[8] = {}; GetEnvironmentVariableA("BLUR_RAY_VIEW", view, sizeof(view)); m_View = atoi(view);
        VkQueryPoolCreateInfo times = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; times.queryType = VK_QUERY_TYPE_TIMESTAMP; times.queryCount = Slots * Times;
        if (!m_Scene.Initialise() || vkCreateQueryPool(m_Core.Device(), &times, nullptr, &m_Times) != VK_SUCCESS) return false;
        vkResetQueryPool(m_Core.Device(), m_Times, 0, Slots * Times);
        return !m_View || InitialiseView();
    }

    UINT AddMesh(const S_RayPiece* pieces, UINT count) override
    {
        std::vector<S_RayGeometry> geometry; std::vector<ID3D11Buffer*> buffers;
        for (UINT i = 0; i < count; ++i)
        {
            const S_RayPiece& item = pieces[i]; const S_Format* format = FindFormat(item.format);
            geometry.push_back({static_cast<C_LayerBuffer*>(item.vertices)->Buffer(), item.vertexOffset, item.stride, item.vertexCount, format->format,
                static_cast<C_LayerBuffer*>(item.indices)->Buffer(), item.firstIndex, item.indexCount, item.wide, item.strip, item.opaque});
            buffers.push_back(item.vertices); buffers.push_back(item.indices);
        }
        const UINT mesh = m_Scene.AddMesh(std::move(geometry));
        if (!mesh) return 0;
        std::sort(buffers.begin(), buffers.end()); buffers.erase(std::unique(buffers.begin(), buffers.end()), buffers.end());
        for (ID3D11Buffer* buffer : buffers) if (!m_Buffers[buffer]++) buffer->AddRef();
        m_Meshes.emplace(mesh, std::move(buffers));
        return mesh;
    }
    void RemoveMesh(UINT mesh) override
    {
        const auto found = m_Meshes.find(mesh);
        if (found == m_Meshes.end()) return;
        m_Scene.RemoveMesh(mesh);
        for (ID3D11Buffer* buffer : found->second) if (!--m_Buffers[buffer]) { m_Buffers.erase(buffer); buffer->Release(); }
        m_Meshes.erase(found);
    }
    bool Contains(UINT mesh) const override { return m_Meshes.count(mesh) != 0; }

    void Update(const S_RayPlacement* placements, UINT count) override
    {
        DropReleased();
        std::unique_lock<C_ContextLock> lock; C_Recorder* recorder = m_Device.Context().BeginNative(lock);
        if (!recorder) return;
        m_Placed.clear();
        for (UINT i = 0; i < count; ++i)
        {
            S_RayInstance instance = {placements[i].mesh, {}, placements[i].id & 0xffffff, 0xff};
            memcpy(&instance.transform, placements[i].transform, sizeof(instance.transform)); m_Placed.push_back(instance);
        }
        m_Slot = uint32_t(m_Core.RecordingValue() % Slots);
        Report();
        Stamp(*recorder, BuildStart);
        m_Built = m_Scene.Build(m_Placed);
        Stamp(*recorder, BuildEnd);
    }

    bool Viewing() const override { return m_View != 0; }
    void View(ID3D11Texture2D* target, const S_RayCamera& camera) override
    {
        C_Texture* depth = target ? TextureOf(target) : nullptr;
        if (!m_View || !m_Built || !depth || depth->samples != 1) return;
        std::unique_lock<C_ContextLock> lock; C_Recorder* recorder = m_Device.Context().BeginNative(lock);
        if (!recorder || m_Core.RecordingValue() % Slots != m_Slot) return; // a flush since the build
        const VkExtent2D extent = {depth->extent.width, depth->extent.height};
        if (m_Picture.extent.width != extent.width || m_Picture.extent.height != extent.height)
        {
            m_Core.Destroy(m_Picture); m_Picture = S_Image();
            if (!m_Core.CreateImage(extent, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, m_Picture)) return;
        }
        VkImageViewCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; info.image = depth->image; info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        info.format = depth->format->format; info.subresourceRange = {depth->format->aspect & ~VkImageAspectFlags(VK_IMAGE_ASPECT_STENCIL_BIT), 0, 1, 0, 1};
        VkImageView view = VK_NULL_HANDLE;
        if (vkCreateImageView(m_Core.Device(), &info, nullptr, &view) != VK_SUCCESS) return;
        m_Core.Release([device = m_Core.Device(), view] { vkDestroyImageView(device, view, nullptr); });
        depth->Transition(*recorder, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, 1, 0, 1);

        const VkDescriptorImageInfo images[] = {{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {VK_NULL_HANDLE, m_Picture.view, VK_IMAGE_LAYOUT_GENERAL}};
        VkWriteDescriptorSet writes[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
        for (uint32_t i = 0; i < 2; ++i)
        {
            writes[i].dstSet = m_Sets[m_Slot]; writes[i].dstBinding = i; writes[i].descriptorCount = 1; writes[i].pImageInfo = &images[i];
            writes[i].descriptorType = i ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        }
        vkUpdateDescriptorSets(m_Core.Device(), 2, writes, 0, nullptr);

        S_ViewConstants constants = {}; Invert(camera.worldToClip, constants.clipToWorld); memcpy(constants.eye, camera.eye, sizeof(constants.eye));
        constants.difference = m_View == 2; constants.scene = m_Scene.Top(); constants.counts = m_CountsAddress + m_Slot * sizeof(S_Counts);
        Stamp(*recorder, ViewStart);
        recorder->Record([image = m_Picture.image, set = m_Sets[m_Slot], layout = m_Layout, pipeline = m_Pipeline, constants, extent](VkCommandBuffer commands)
        {
            Move(commands, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
            vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
            vkCmdPushConstants(commands, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
            vkCmdDispatch(commands, (extent.width + 7) / 8, (extent.height + 7) / 8, 1);
            Move(commands, image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        });
        Stamp(*recorder, ViewEnd);
        m_Viewed = true;
    }
    void Show(ID3D11Texture2D* target) override
    {
        if (!m_Viewed) return;
        m_Viewed = false;
        std::unique_lock<C_ContextLock> lock; C_Recorder* recorder = m_Device.Context().BeginNative(lock); C_Texture* texture = TextureOf(target);
        if (!recorder || !texture) return;
        texture->Transition(*recorder, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 1, 0, 1);
        VkImageBlit area = {}; area.srcSubresource = area.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        area.srcOffsets[1] = {int32_t(m_Picture.extent.width), int32_t(m_Picture.extent.height), 1};
        area.dstOffsets[1] = {int32_t(texture->extent.width), int32_t(texture->extent.height), 1};
        recorder->Record([from = m_Picture.image, to = texture->image, area](VkCommandBuffer commands)
        { vkCmdBlitImage(commands, from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &area, VK_FILTER_NEAREST); });
    }

private:
    static void Move(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to)
    {
        VkImageMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2}; barrier.image = image; barrier.oldLayout = from; barrier.newLayout = to;
        barrier.srcStageMask = barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo info = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; info.imageMemoryBarrierCount = 1; info.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(commands, &info);
    }
    bool InitialiseView()
    {
        const VkDevice device = m_Core.Device();
        const VkDescriptorSetLayoutBinding bindings[] = {{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}, {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
        VkDescriptorSetLayoutCreateInfo sets = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; sets.bindingCount = 2; sets.pBindings = bindings;
        if (vkCreateDescriptorSetLayout(device, &sets, nullptr, &m_SetLayout) != VK_SUCCESS) return false;
        const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, Slots}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, Slots}};
        VkDescriptorPoolCreateInfo pool = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; pool.maxSets = Slots; pool.poolSizeCount = 2; pool.pPoolSizes = sizes;
        if (vkCreateDescriptorPool(device, &pool, nullptr, &m_Pool) != VK_SUCCESS) return false;
        VkDescriptorSetLayout layouts[Slots]; std::fill(layouts, layouts + Slots, m_SetLayout);
        VkDescriptorSetAllocateInfo allocate = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; allocate.descriptorPool = m_Pool; allocate.descriptorSetCount = Slots; allocate.pSetLayouts = layouts;
        if (vkAllocateDescriptorSets(device, &allocate, m_Sets) != VK_SUCCESS) return false;
        const VkPushConstantRange constants = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(S_ViewConstants)};
        VkPipelineLayoutCreateInfo layout = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; layout.setLayoutCount = 1; layout.pSetLayouts = &m_SetLayout; layout.pushConstantRangeCount = 1; layout.pPushConstantRanges = &constants;
        if (vkCreatePipelineLayout(device, &layout, nullptr, &m_Layout) != VK_SUCCESS) return false;
        m_Pipeline = m_Core.CreateComputePipeline(ray_view, sizeof(ray_view), m_Layout);
        if (!m_Pipeline || !m_Core.CreateBuffer(Slots * sizeof(S_Counts), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true, m_Counts)) return false;
        memset(m_Counts.mapped, 0, Slots * sizeof(S_Counts));
        VkBufferDeviceAddressInfo address = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO}; address.buffer = m_Counts.buffer; m_CountsAddress = vkGetBufferDeviceAddress(device, &address);
        return true;
    }
    void Stamp(C_Recorder& recorder, uint32_t which)
    { recorder.Record([pool = m_Times, query = m_Slot * Times + which](VkCommandBuffer commands) { vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool, query); }); }

    // The slot's last frame is Slots frames old, so the GPU has finished with it.
    void Report()
    {
        uint64_t times[Times][2] = {}; const VkDevice device = m_Core.Device();
        vkGetQueryPoolResults(device, m_Times, m_Slot * Times, Times, sizeof(times), times, sizeof(times[0]), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        vkResetQueryPool(device, m_Times, m_Slot * Times, Times);
        const auto elapsed = [&](int from, int to) { return times[from][1] && times[to][1] ? (times[to][0] - times[from][0]) * double(m_Core.Limits().timestampPeriod) * 1e-6 : 0.0; };
        const double build = elapsed(BuildStart, BuildEnd);
        m_BuildTotal += build; m_BuildWorst = std::max(m_BuildWorst, build); m_ViewTotal += elapsed(ViewStart, ViewEnd); ++m_Frames;
        S_Counts counts = {};
        if (m_View) { S_Counts& slot = static_cast<S_Counts*>(m_Counts.mapped)[m_Slot]; counts = slot; slot = S_Counts(); }
        const ULONGLONG now = GetTickCount64();
        if (!m_View || now - m_Reported < 5000) return;
        Log("Rays: %zu placed, %zu meshes (%zu waiting), %.1f MB; build %.3f ms, worst %.3f; view %.3f ms", m_Placed.size(), m_Meshes.size(), m_Scene.Waiting(),
            m_Scene.Bytes() / 1048576.0, m_BuildTotal / m_Frames, m_BuildWorst, m_ViewTotal / m_Frames);
        const double drawn = std::max(1.0, double(counts.same) + counts.nearer + counts.farther + counts.missing);
        if (m_View == 2) Log("Rays against the picture: %.2f%% same, %.2f%% nearer, %.2f%% farther, %.2f%% missing; %.2f%% extra over sky", counts.same * 100 / drawn,
            counts.nearer * 100 / drawn, counts.farther * 100 / drawn, counts.missing * 100 / drawn, counts.extra * 100 / drawn);
        m_Reported = now; m_BuildTotal = m_BuildWorst = m_ViewTotal = 0; m_Frames = 0;
    }
    // Finds buffers only we still hold, a few per frame.
    void DropReleased()
    {
        std::vector<ID3D11Buffer*> released;
        size_t bucket = m_NextBucket;
        for (size_t left = std::min<size_t>(256, m_Buffers.bucket_count()); left; --left)
        {
            if (++bucket >= m_Buffers.bucket_count()) bucket = 0;
            for (auto item = m_Buffers.begin(bucket); item != m_Buffers.end(bucket); ++item)
            { item->first->AddRef(); if (item->first->Release() == 1) released.push_back(item->first); }
        }
        m_NextBucket = bucket;
        if (released.empty()) return;
        std::vector<UINT> meshes;
        for (const auto& mesh : m_Meshes)
            if (std::any_of(released.begin(), released.end(), [&](ID3D11Buffer* buffer) { return std::binary_search(mesh.second.begin(), mesh.second.end(), buffer); })) meshes.push_back(mesh.first);
        for (UINT mesh : meshes) RemoveMesh(mesh);
    }

    C_LayerDevice& m_Device; C_Core& m_Core; C_RayScene m_Scene;
    std::unordered_map<UINT, std::vector<ID3D11Buffer*>> m_Meshes; // each sorted
    std::unordered_map<ID3D11Buffer*, unsigned> m_Buffers; size_t m_NextBucket = 0; // how many meshes use it; we hold one reference
    std::vector<S_RayInstance> m_Placed; bool m_Built = false, m_Viewed = false; uint32_t m_Slot = 0; int m_View = 0;
    S_Image m_Picture; S_Buffer m_Counts; VkDeviceAddress m_CountsAddress = 0;
    VkDescriptorPool m_Pool = VK_NULL_HANDLE; VkDescriptorSet m_Sets[Slots] = {}; VkQueryPool m_Times = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_SetLayout = VK_NULL_HANDLE; VkPipelineLayout m_Layout = VK_NULL_HANDLE; VkPipeline m_Pipeline = VK_NULL_HANDLE;
    ULONGLONG m_Reported = 0; double m_BuildTotal = 0, m_BuildWorst = 0, m_ViewTotal = 0; unsigned m_Frames = 0;
};
}

I_RayScene* CreateRayScene(ID3D11Device* device)
{
    C_LayerDevice& layer = *static_cast<C_LayerDevice*>(device);
    if (!layer.Core().RayTracing()) return nullptr;
    std::unique_ptr<C_RayWorld> world(new C_RayWorld(layer));
    if (world->Initialise()) return world.release();
    Log("Vulkan: the ray tracing scene could not be created");
    return nullptr;
}

} }
