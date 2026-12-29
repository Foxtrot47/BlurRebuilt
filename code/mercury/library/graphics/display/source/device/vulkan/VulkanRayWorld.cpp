// [Blur2PC][Vulkan] The engine's side of the ray tracing scene (RayScene.h) on
// top of C_RayScene, and the view that checks it against the drawn picture.
#include "Display/Device/RayScene.h"
#include "Display/Device/Vulkan/VulkanSwapChain.h"
#include "Display/Device/Vulkan/VulkanLayer.h"
#include "Display/Device/Vulkan/VulkanRayScene.h"
#include "ray_view.h"
#include "ray_reflect.h"
#include "ray_reflect_ms.h"
#include "ray_compose_vert.h"
#include "ray_compose_frag.h"
#include <algorithm>
#include <cmath>

namespace Display { namespace Vulkan {

namespace {
struct S_ViewConstants { float clipToWorld[16], eye[3]; uint32_t difference; VkDeviceAddress scene, counts; };
struct S_Counts { uint32_t same, nearer, farther, missing, extra, empty, padding[2]; };
// What ray_scene.glsl reads for a piece: where its triangles are, then S_RayMaterial.
struct S_Record { VkDeviceAddress vertices, indices; uint32_t stride, normal, coordinates, colour; S_RayMaterial material; };
static_assert(sizeof(S_Record) == 128, "Record in ray_scene.glsl");
enum { ColourSwapped = 4, HalfPosition = 8, FloatCoordinates = 16 }; // flags after S_RayMaterial::E_Flags
struct S_Frame { float clipToWorld[16], eye[4], light[4], emissive[4], fog[4], exposure[4], road[4]; VkDeviceAddress scene, records; float pixelAngle; uint32_t unused; };
const uint32_t MostTextures = 4096;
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
enum { BuildStart, BuildEnd, ViewStart, ViewEnd, Times }; // the view or the reflections

class C_RayWorld : public I_RayScene
{
public:
    explicit C_RayWorld(C_LayerDevice& device) : m_Device(device), m_Core(device.Core()), m_Scene(device.Core()) {}
    ~C_RayWorld() override
    {
        m_Core.Destroy(m_Picture); m_Core.Destroy(m_Counts); m_Core.Destroy(m_Records); m_Core.Destroy(m_Reflection);
        for (S_Slot& slot : m_Textures) Forget(slot);
        m_Core.Release([device = m_Core.Device(), pool = m_Pool, times = m_Times, sets = m_SetLayout, layout = m_Layout, pipeline = m_Pipeline, native = m_Native]
        {
            native.Destroy(device);
            vkDestroyDescriptorPool(device, pool, nullptr); vkDestroyQueryPool(device, times, nullptr); vkDestroyDescriptorSetLayout(device, sets, nullptr);
            vkDestroyPipelineLayout(device, layout, nullptr); vkDestroyPipeline(device, pipeline, nullptr);
        });
    }
    bool Initialise()
    {
        char view[8] = {}; GetEnvironmentVariableA("BLUR_RAY_VIEW", view, sizeof(view)); m_View = atoi(view);
        char reflections[8] = {}; GetEnvironmentVariableA("BLUR_RAY_REFLECTIONS", reflections, sizeof(reflections)); m_Reflect = !m_View && atoi(reflections) != 0; m_Alone = m_Reflect && atoi(reflections) == 2;
        VkQueryPoolCreateInfo times = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; times.queryType = VK_QUERY_TYPE_TIMESTAMP; times.queryCount = Slots * Times;
        if (!m_Scene.Initialise() || vkCreateQueryPool(m_Core.Device(), &times, nullptr, &m_Times) != VK_SUCCESS) return false;
        vkResetQueryPool(m_Core.Device(), m_Times, 0, Slots * Times);
        m_Textures.emplace_back(); // slot 0: none
        return (!m_View || InitialiseView()) && (!m_Reflect || InitialiseReflections());
    }

    UINT AddMesh(const S_RayPiece* pieces, UINT count) override
    {
        std::vector<S_RayGeometry> geometry; std::vector<ID3D11Buffer*> buffers; std::vector<S_Record> records; VkDeviceAddress triangles = 0;
        for (UINT i = 0; i < count; ++i)
        {
            const S_RayPiece& item = pieces[i]; const S_Format* format = FindFormat(item.format);
            geometry.push_back({static_cast<C_LayerBuffer*>(item.vertices)->Buffer(), item.vertexOffset, item.stride, item.vertexCount, format->format,
                static_cast<C_LayerBuffer*>(item.indices)->Buffer(), item.firstIndex, item.indexCount, item.wide, item.strip, item.opaque});
            buffers.push_back(item.vertices); buffers.push_back(item.indices);
            // C_RayScene leaves out pieces without triangles, and so must this.
            const UINT made = item.strip ? (item.indexCount > 2 ? item.indexCount - 2 : 0) : item.indexCount / 3;
            if (!made) return 0;
            VkBufferDeviceAddressInfo address = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO}; address.buffer = geometry.back().vertices;
            S_Record record = {vkGetBufferDeviceAddress(m_Core.Device(), &address) + item.vertexOffset, triangles, item.stride, item.normal, item.coordinates, item.colour, {}};
            record.material.flags = (item.colourSwapped ? ColourSwapped : 0) | (item.format == DXGI_FORMAT_R16G16B16A16_FLOAT ? HalfPosition : 0) | (item.floatCoordinates ? FloatCoordinates : 0);
            records.push_back(record); triangles += VkDeviceAddress(made) * 12;
        }
        const UINT mesh = m_Scene.AddMesh(std::move(geometry));
        if (!mesh) return 0;
        std::sort(buffers.begin(), buffers.end()); buffers.erase(std::unique(buffers.begin(), buffers.end()), buffers.end());
        for (ID3D11Buffer* buffer : buffers) if (!m_Buffers[buffer]++) buffer->AddRef();
        m_Meshes.emplace(mesh, S_Mesh{std::move(buffers), std::move(records)});
        return mesh;
    }
    void RemoveMesh(UINT mesh) override
    {
        const auto found = m_Meshes.find(mesh);
        if (found == m_Meshes.end()) return;
        m_Scene.RemoveMesh(mesh);
        for (ID3D11Buffer* buffer : found->second.buffers) if (!--m_Buffers[buffer]) { m_Buffers.erase(buffer); buffer->Release(); }
        m_Meshes.erase(found);
    }
    bool Contains(UINT mesh) const override { return m_Meshes.count(mesh) != 0; }
    UINT Texture(ID3D11Resource* resource, bool colour) override
    {
        const C_Texture* texture = resource && m_Reflect ? TextureOf(resource) : nullptr;
        if (!texture || texture->volume || texture->layers != 1 || texture->samples != 1) return 0;
        const auto known = m_TextureSlots.find({resource, colour});
        if (known != m_TextureSlots.end()) return known->second;
        UINT index = 0;
        if (!m_FreeTextures->empty()) { index = m_FreeTextures->back(); m_FreeTextures->pop_back(); }
        else if (m_Textures.size() < MostTextures) { index = UINT(m_Textures.size()); m_Textures.emplace_back(); }
        else return 0;
        S_Slot& slot = m_Textures[index]; slot.resource = resource; slot.colour = colour; resource->AddRef();
        VkDescriptorImageInfo image = {VK_NULL_HANDLE, slot.view = View(*texture, VK_IMAGE_VIEW_TYPE_2D, colour), SampledLayout};
        VkWriteDescriptorSet write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; write.dstSet = m_Native.textures; write.dstArrayElement = index; write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; write.pImageInfo = &image;
        if (slot.view) vkUpdateDescriptorSets(m_Core.Device(), 1, &write, 0, nullptr);
        m_TextureSlots.emplace(std::make_pair(resource, colour), index);
        return slot.view ? index : 0;
    }
    UINT Dropped() const override { return m_Dropped; }

    void Update(const S_RayPlacement* placements, UINT count) override
    {
        DropReleased();
        std::unique_lock<C_ContextLock> lock; C_Recorder* recorder = m_Device.Context().BeginNative(lock);
        if (!recorder) return;
        m_Placed.clear(); m_Listed.clear();
        for (UINT i = 0; i < count; ++i)
        {
            const S_RayPlacement& item = placements[i]; const auto mesh = m_Meshes.find(item.mesh);
            if (mesh == m_Meshes.end()) continue;
            S_RayInstance instance = {item.mesh, {}, uint32_t(m_Listed.size()), uint8_t(item.solid ? 1 : 2)};
            memcpy(&instance.transform, item.transform, sizeof(instance.transform)); m_Placed.push_back(instance);
            for (size_t piece = 0; piece < mesh->second.records.size(); ++piece)
            {
                S_Record record = mesh->second.records[piece]; const UINT flags = record.material.flags;
                record.material = item.materials[piece]; record.material.flags |= flags;
                m_Listed.push_back(record);
            }
        }
        m_Updated = m_Core.RecordingValue(); m_Slot = uint32_t(m_Updated % Slots); m_Stamped = 0;
        Report();
        Stamp(*recorder, BuildStart);
        m_Built = m_Scene.Build(m_Placed);
        if (m_Built && m_Reflect)
        {
            // The build above made the triangle lists of new meshes.
            for (size_t i = 0; i < m_Placed.size(); ++i)
            {
                const VkDeviceAddress lists = m_Scene.Lists(m_Placed[i].mesh);
                const size_t end = i + 1 < m_Placed.size() ? m_Placed[i + 1].custom : m_Listed.size();
                for (size_t record = m_Placed[i].custom; record < end; ++record) m_Listed[record].indices += lists;
            }
            m_Built = UploadRecords(*recorder);
        }
        Stamp(*recorder, BuildEnd);
    }

    bool Reflecting() const override { return m_Reflect; }
    void Reflect(ID3D11Texture2D* depthTexture, ID3D11Texture2D* sceneTexture, ID3D11Texture2D* targetTexture, const S_RayCamera& camera, const S_RayLook& look) override
    {
        C_Texture* depth = TextureOf(depthTexture); C_Texture* scene = TextureOf(sceneTexture); C_Texture* target = TextureOf(targetTexture); C_Texture* environment = look.environment ? TextureOf(look.environment) : nullptr;
        if (!m_Reflect || !m_Built || !depth || !scene || !target || !environment || environment->layers != 6) return;
        std::unique_lock<C_ContextLock> lock; C_Recorder* recorder = m_Device.Context().BeginNative(lock);
        if (!recorder) return;
        const uint32_t set = uint32_t(m_Core.RecordingValue() % Slots); const VkExtent2D extent = {depth->extent.width, depth->extent.height};
        if (m_Reflection.extent.width != extent.width || m_Reflection.extent.height != extent.height)
        {
            m_Core.Destroy(m_Reflection); m_Reflection = S_Image();
            if (!m_Core.CreateImage(extent, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, m_Reflection)) return;
        }
        const VkPipeline compose = m_Native.Compose(m_Core, target->format->format, target->samples);
        const S_Slice slice = m_Core.Upload(sizeof(S_Frame), 16);
        if (!compose || !slice.buffer) return;
        for (S_Slot& slot : m_Textures) if (slot.resource) Ready(*recorder, *TextureOf(slot.resource));
        Ready(*recorder, *environment); Ready(*recorder, *scene); depth->Transition(*recorder, SampledLayout, 0, 1, 0, 1);

        S_Frame& frame = *static_cast<S_Frame*>(slice.data); frame = S_Frame();
        Invert(camera.worldToClip, frame.clipToWorld); memcpy(frame.eye, camera.eye, sizeof(camera.eye));
        memcpy(frame.light, look.light, sizeof(frame.light)); memcpy(frame.emissive, look.emissive, sizeof(frame.emissive)); memcpy(frame.fog, look.fog, sizeof(frame.fog));
        memcpy(frame.exposure, look.exposure, sizeof(look.exposure)); memcpy(frame.road, look.road, sizeof(look.road));
        // clip y grows by this much per metre sideways at one metre: the length of the matrix's y column
        const float* m = camera.worldToClip; frame.pixelAngle = 2 / (std::sqrt(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]) * extent.height);
        frame.scene = m_Scene.Top(); frame.records = Address(m_Records.buffer);

        m_Native.Describe(m_Core, set, View(*environment, VK_IMAGE_VIEW_TYPE_CUBE), View(*depth, VK_IMAGE_VIEW_TYPE_2D), View(*scene, VK_IMAGE_VIEW_TYPE_2D), m_Reflection.view);
        struct { VkDeviceAddress frame; uint32_t samplesLog2; } trace = {Address(slice.buffer) + slice.offset, 0};
        while ((1u << trace.samplesLog2) < depth->samples) ++trace.samplesLog2;
        Stamp(*recorder, ViewStart);
        recorder->Record([native = m_Native, set, trace, extent, image = m_Reflection.image, pipeline = m_Native.trace[depth->samples > 1]](VkCommandBuffer commands)
        {
            Move(commands, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
            const VkDescriptorSet sets[] = {native.sets[set], native.textures};
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
            vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, native.traceLayout, 0, 2, sets, 0, nullptr);
            vkCmdPushConstants(commands, native.traceLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(trace), &trace);
            vkCmdDispatch(commands, (extent.width + 7) / 8, (extent.height + 7) / 8, 1);
            Move(commands, image, VK_IMAGE_LAYOUT_GENERAL, SampledLayout);
        });
        target->Transition(*recorder, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 1, 0, 1);
        recorder->Record([native = m_Native, set, extent, compose, view = View(*target, VK_IMAGE_VIEW_TYPE_2D), exposure = look.exposure[0]](VkCommandBuffer commands)
        {
            VkRenderingAttachmentInfo colour = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}; colour.imageView = view; colour.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            colour.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; colour.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            VkRenderingInfo pass = {VK_STRUCTURE_TYPE_RENDERING_INFO}; pass.renderArea.extent = extent; pass.layerCount = 1; pass.colorAttachmentCount = 1; pass.pColorAttachments = &colour;
            const VkViewport viewport = {0, 0, float(extent.width), float(extent.height), 0, 1}; const VkRect2D area = {{0, 0}, extent};
            vkCmdBeginRendering(commands, &pass);
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, compose);
            vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, native.composeLayout, 0, 1, &native.composeSets[set], 0, nullptr);
            vkCmdPushConstants(commands, native.composeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(exposure), &exposure);
            vkCmdSetViewport(commands, 0, 1, &viewport); vkCmdSetScissor(commands, 0, 1, &area);
            vkCmdDraw(commands, 3, 1, 0, 0);
            vkCmdEndRendering(commands);
        });
        Stamp(*recorder, ViewEnd);
        m_Viewed = m_Alone;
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
        const S_Image& picture = m_Alone ? m_Reflection : m_Picture;
        std::unique_lock<C_ContextLock> lock; C_Recorder* recorder = m_Device.Context().BeginNative(lock); C_Texture* texture = TextureOf(target);
        if (!recorder || !texture) return;
        texture->Transition(*recorder, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 1, 0, 1);
        VkImageBlit area = {}; area.srcSubresource = area.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        area.srcOffsets[1] = {int32_t(picture.extent.width), int32_t(picture.extent.height), 1};
        area.dstOffsets[1] = {int32_t(texture->extent.width), int32_t(texture->extent.height), 1};
        recorder->Record([from = picture.image, to = texture->image, area, move = m_Alone](VkCommandBuffer commands)
        {
            if (move) Move(commands, from, SampledLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            vkCmdBlitImage(commands, from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &area, VK_FILTER_NEAREST);
        });
    }

private:
    static constexpr VkImageLayout SampledLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    struct S_Mesh { std::vector<ID3D11Buffer*> buffers; std::vector<S_Record> records; }; // buffers sorted; a record per piece, indices relative to the lists
    struct S_Slot { ID3D11Resource* resource = nullptr; bool colour = false; VkImageView view = VK_NULL_HANDLE; };

    // Vulkan objects of the reflection pass; plain handles, so recorded calls can copy it.
    struct S_Native
    {
        VkSampler sampler; VkDescriptorPool pool, texturePool; VkDescriptorSetLayout setLayout, textureLayout, composeSetLayout; VkPipelineLayout traceLayout, composeLayout;
        VkDescriptorSet sets[Slots], composeSets[Slots], textures; VkPipeline trace[2]; // single and multisampled depth
        VkPipeline compose; VkFormat composeFormat; uint32_t composeSamples;

        bool Create(C_Core& core)
        {
            const VkDevice device = core.Device();
            VkSamplerCreateInfo info = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; info.magFilter = info.minFilter = VK_FILTER_LINEAR; info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR; info.maxLod = VK_LOD_CLAMP_NONE;
            if (vkCreateSampler(device, &info, nullptr, &sampler) != VK_SUCCESS) return false;
            const VkShaderStageFlags compute = VK_SHADER_STAGE_COMPUTE_BIT, fragment = VK_SHADER_STAGE_FRAGMENT_BIT;
            const VkDescriptorSetLayoutBinding traced[] = {{0, VK_DESCRIPTOR_TYPE_SAMPLER, 1, compute, &sampler}, {1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, compute, nullptr},
                {2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, compute, nullptr}, {3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, compute, nullptr}};
            const VkDescriptorSetLayoutBinding composed[] = {{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, fragment, nullptr}, {1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, fragment, nullptr}};
            const VkDescriptorSetLayoutBinding all = {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, MostTextures, compute, nullptr};
            const VkDescriptorBindingFlags loose = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
            VkDescriptorSetLayoutBindingFlagsCreateInfo flags = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO}; flags.bindingCount = 1; flags.pBindingFlags = &loose;
            const auto layout = [device](const VkDescriptorSetLayoutBinding* bindings, uint32_t count, VkDescriptorSetLayout& made, const void* next = nullptr)
            {
                VkDescriptorSetLayoutCreateInfo create = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, next}; create.bindingCount = count; create.pBindings = bindings;
                if (next) create.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
                return vkCreateDescriptorSetLayout(device, &create, nullptr, &made) == VK_SUCCESS;
            };
            if (!layout(traced, 4, setLayout) || !layout(composed, 2, composeSetLayout) || !layout(&all, 1, textureLayout, &flags)) return false;
            const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLER, Slots}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, Slots * 4}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, Slots}}, many = {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, MostTextures};
            VkDescriptorPoolCreateInfo create = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; create.maxSets = Slots * 2; create.poolSizeCount = 3; create.pPoolSizes = sizes;
            if (vkCreateDescriptorPool(device, &create, nullptr, &pool) != VK_SUCCESS) return false;
            create.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT; create.maxSets = 1; create.poolSizeCount = 1; create.pPoolSizes = &many;
            if (vkCreateDescriptorPool(device, &create, nullptr, &texturePool) != VK_SUCCESS) return false;
            const auto allocate = [device](VkDescriptorPool from, VkDescriptorSetLayout as, uint32_t count, VkDescriptorSet* made)
            {
                const std::vector<VkDescriptorSetLayout> layouts(count, as);
                VkDescriptorSetAllocateInfo wanted = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; wanted.descriptorPool = from; wanted.descriptorSetCount = count; wanted.pSetLayouts = layouts.data();
                return vkAllocateDescriptorSets(device, &wanted, made) == VK_SUCCESS;
            };
            if (!allocate(pool, setLayout, Slots, sets) || !allocate(pool, composeSetLayout, Slots, composeSets) || !allocate(texturePool, textureLayout, 1, &textures)) return false;
            const VkDescriptorSetLayout both[] = {setLayout, textureLayout};
            VkPushConstantRange constants = {compute, 0, 16};
            VkPipelineLayoutCreateInfo pipe = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pipe.setLayoutCount = 2; pipe.pSetLayouts = both; pipe.pushConstantRangeCount = 1; pipe.pPushConstantRanges = &constants;
            if (vkCreatePipelineLayout(device, &pipe, nullptr, &traceLayout) != VK_SUCCESS) return false;
            constants = {fragment, 0, 4}; pipe.setLayoutCount = 1; pipe.pSetLayouts = &composeSetLayout;
            if (vkCreatePipelineLayout(device, &pipe, nullptr, &composeLayout) != VK_SUCCESS) return false;
            trace[0] = core.CreateComputePipeline(ray_reflect, sizeof(ray_reflect), traceLayout);
            trace[1] = core.CreateComputePipeline(ray_reflect_ms, sizeof(ray_reflect_ms), traceLayout);
            return trace[0] && trace[1];
        }
        VkPipeline Compose(C_Core& core, VkFormat format, uint32_t samples)
        {
            if (compose && composeFormat == format && composeSamples == samples) return compose;
            const VkDevice device = core.Device();
            if (compose) core.Release([device, old = compose] { vkDestroyPipeline(device, old, nullptr); });
            VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
            VkShaderModuleCreateInfo code = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            code.codeSize = sizeof(ray_compose_vert); code.pCode = ray_compose_vert; vkCreateShaderModule(device, &code, nullptr, &stages[0].module);
            code.codeSize = sizeof(ray_compose_frag); code.pCode = ray_compose_frag; vkCreateShaderModule(device, &code, nullptr, &stages[1].module);
            stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[0].pName = stages[1].pName = "main";
            VkPipelineVertexInputStateCreateInfo input = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineInputAssemblyStateCreateInfo assembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo viewport = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; viewport.viewportCount = viewport.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo raster = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; raster.lineWidth = 1;
            VkPipelineMultisampleStateCreateInfo multisample = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; multisample.rasterizationSamples = VkSampleCountFlagBits(samples);
            VkPipelineColorBlendAttachmentState add = {VK_TRUE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 7}; // colour only
            VkPipelineColorBlendStateCreateInfo blend = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; blend.attachmentCount = 1; blend.pAttachments = &add;
            const VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO}; dynamic.dynamicStateCount = 2; dynamic.pDynamicStates = states;
            VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO}; rendering.colorAttachmentCount = 1; rendering.pColorAttachmentFormats = &format;
            VkGraphicsPipelineCreateInfo info = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &rendering}; info.stageCount = 2; info.pStages = stages; info.pVertexInputState = &input; info.pInputAssemblyState = &assembly;
            info.pViewportState = &viewport; info.pRasterizationState = &raster; info.pMultisampleState = &multisample; info.pColorBlendState = &blend; info.pDynamicState = &dynamic; info.layout = composeLayout;
            compose = VK_NULL_HANDLE; composeFormat = format; composeSamples = samples;
            vkCreateGraphicsPipelines(device, core.PipelineCache(), 1, &info, nullptr, &compose);
            for (auto& stage : stages) vkDestroyShaderModule(device, stage.module, nullptr);
            return compose;
        }
        void Describe(C_Core& core, uint32_t slot, VkImageView environment, VkImageView depth, VkImageView scene, VkImageView reflection) const
        {
            const VkDescriptorImageInfo images[] = {{VK_NULL_HANDLE, environment, SampledLayout}, {VK_NULL_HANDLE, depth, SampledLayout}, {VK_NULL_HANDLE, reflection, VK_IMAGE_LAYOUT_GENERAL},
                {VK_NULL_HANDLE, scene, SampledLayout}, {VK_NULL_HANDLE, reflection, SampledLayout}};
            VkWriteDescriptorSet writes[5];
            for (uint32_t i = 0; i < 5; ++i)
            {
                writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; writes[i].dstSet = i < 3 ? sets[slot] : composeSets[slot]; writes[i].dstBinding = i < 3 ? i + 1 : i - 3; writes[i].descriptorCount = 1;
                writes[i].descriptorType = i == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; writes[i].pImageInfo = &images[i];
            }
            vkUpdateDescriptorSets(core.Device(), 5, writes, 0, nullptr);
        }
        void Destroy(VkDevice device) const
        {
            for (VkPipeline pipeline : {trace[0], trace[1], compose}) vkDestroyPipeline(device, pipeline, nullptr);
            for (VkPipelineLayout layout : {traceLayout, composeLayout}) vkDestroyPipelineLayout(device, layout, nullptr);
            for (VkDescriptorPool item : {pool, texturePool}) vkDestroyDescriptorPool(device, item, nullptr);
            for (VkDescriptorSetLayout layout : {setLayout, textureLayout, composeSetLayout}) vkDestroyDescriptorSetLayout(device, layout, nullptr);
            vkDestroySampler(device, sampler, nullptr);
        }
    };
    bool InitialiseReflections() { return m_Native.Create(m_Core); }

    VkDeviceAddress Address(VkBuffer buffer) const
    { VkBufferDeviceAddressInfo info = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO}; info.buffer = buffer; return vkGetBufferDeviceAddress(m_Core.Device(), &info); }
    // Lives until the frame is done, unless it is a texture's.
    VkImageView View(const C_Texture& texture, VkImageViewType type, bool colour = false)
    {
        const bool depth = (texture.format->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
        VkImageViewCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; info.image = texture.image; info.viewType = type; info.format = texture.format->format;
        if (colour && HasFormatFamily(texture.dxgi) && SrgbTwin(info.format) != VK_FORMAT_UNDEFINED) info.format = SrgbTwin(info.format);
        info.subresourceRange = {VkImageAspectFlags(depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, texture.levels, 0, texture.layers};
        VkImageView view = VK_NULL_HANDLE;
        vkCreateImageView(m_Core.Device(), &info, nullptr, &view);
        return view;
    }
    static void Ready(C_Recorder& recorder, C_Texture& texture)
    { if (!texture.readable) texture.Transition(recorder, SampledLayout, 0, texture.levels, 0, texture.layers); }
    void Forget(S_Slot& slot)
    {
        if (slot.view) m_Core.Release([device = m_Core.Device(), view = slot.view] { vkDestroyImageView(device, view, nullptr); });
        if (slot.resource) slot.resource->Release();
        slot = S_Slot();
    }
    bool UploadRecords(C_Recorder& recorder)
    {
        const VkDeviceSize bytes = std::max<size_t>(1, m_Listed.size()) * sizeof(S_Record);
        if (m_Records.size < bytes)
        {
            m_Core.Destroy(m_Records);
            if (!m_Core.CreateBuffer(bytes + bytes / 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false, m_Records)) return false;
        }
        const S_Slice slice = m_Core.Upload(bytes, 16);
        if (!slice.buffer) return false;
        memcpy(slice.data, m_Listed.data(), m_Listed.size() * sizeof(S_Record));
        recorder.Record([from = slice.buffer, to = m_Records.buffer, copy = VkBufferCopy{slice.offset, 0, bytes}](VkCommandBuffer commands)
        {
            VkMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};
            VkDependencyInfo info = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; info.memoryBarrierCount = 1; info.pMemoryBarriers = &barrier;
            vkCmdPipelineBarrier2(commands, &info);
            vkCmdCopyBuffer(commands, from, to, 1, &copy);
            barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT};
            vkCmdPipelineBarrier2(commands, &info);
        });
        return true;
    }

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
    // Once a frame, in the frame that Update started.
    void Stamp(C_Recorder& recorder, uint32_t which)
    { if (m_Core.RecordingValue() == m_Updated && !(m_Stamped & 1u << which)) recorder.Record([pool = m_Times, query = m_Slot * Times + which](VkCommandBuffer commands) { vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool, query); }); m_Stamped |= 1u << which; }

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
        if ((!m_View && !m_Reflect) || now - m_Reported < 5000) return;
        Log("Rays: %zu placed, %zu meshes (%zu waiting), %.1f MB; build %.3f ms, worst %.3f; %s %.3f ms; %zu textures, %zu records", m_Placed.size(), m_Meshes.size(), m_Scene.Waiting(),
            m_Scene.Bytes() / 1048576.0, m_BuildTotal / m_Frames, m_BuildWorst, m_View ? "view" : "reflections", m_ViewTotal / m_Frames, m_TextureSlots.size(), m_Listed.size());
        const double drawn = std::max(1.0, double(counts.same) + counts.nearer + counts.farther + counts.missing);
        if (m_View == 2) Log("Rays against the picture: %.2f%% same, %.2f%% nearer, %.2f%% farther, %.2f%% missing; %.2f%% extra over sky", counts.same * 100 / drawn,
            counts.nearer * 100 / drawn, counts.farther * 100 / drawn, counts.missing * 100 / drawn, counts.extra * 100 / drawn);
        m_Reported = now; m_BuildTotal = m_BuildWorst = m_ViewTotal = 0; m_Frames = 0;
    }
    // Finds buffers only we still hold, a few per frame.
    void DropReleased()
    {
        for (UINT left = std::min<UINT>(64, UINT(m_Textures.size())); left; --left)
        {
            if (++m_NextTexture >= m_Textures.size()) m_NextTexture = 1;
            if (m_NextTexture >= m_Textures.size()) break;
            S_Slot& slot = m_Textures[m_NextTexture];
            if (!slot.resource) continue;
            slot.resource->AddRef();
            // the same texture can have a slot of each kind
            const auto twin = m_TextureSlots.find({slot.resource, !slot.colour});
            if (slot.resource->Release() != (twin == m_TextureSlots.end() ? 1u : 2u)) continue;
            m_TextureSlots.erase({slot.resource, slot.colour}); Forget(slot); ++m_Dropped;
            // an earlier frame may still read the slot
            m_Core.Release([list = m_FreeTextures, index = m_NextTexture] { list->push_back(index); });
        }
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
            if (std::any_of(released.begin(), released.end(), [&](ID3D11Buffer* buffer) { return std::binary_search(mesh.second.buffers.begin(), mesh.second.buffers.end(), buffer); })) meshes.push_back(mesh.first);
        for (UINT mesh : meshes) RemoveMesh(mesh);
    }

    C_LayerDevice& m_Device; C_Core& m_Core; C_RayScene m_Scene;
    std::unordered_map<UINT, S_Mesh> m_Meshes;
    std::vector<S_Slot> m_Textures; std::map<std::pair<ID3D11Resource*, bool>, UINT> m_TextureSlots; std::shared_ptr<std::vector<UINT>> m_FreeTextures = std::make_shared<std::vector<UINT>>(); // outlives us in deferred releases
    UINT m_NextTexture = 0, m_Dropped = 0;
    bool m_Reflect = false, m_Alone = false; // alone: show only the reflections
     S_Native m_Native = {}; std::vector<S_Record> m_Listed; S_Buffer m_Records; S_Image m_Reflection;
    std::unordered_map<ID3D11Buffer*, unsigned> m_Buffers; size_t m_NextBucket = 0; // how many meshes use it; we hold one reference
    std::vector<S_RayInstance> m_Placed; bool m_Built = false, m_Viewed = false; uint32_t m_Slot = 0, m_Stamped = 0; uint64_t m_Updated = 0; int m_View = 0;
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
