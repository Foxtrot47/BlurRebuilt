#ifndef DISPLAY_DEVICE_VULKAN_RAY_SCENE_H
#define DISPLAY_DEVICE_VULKAN_RAY_SCENE_H

// [Blur2PC][Vulkan] The world as ray queries see it: one structure per mesh,
// built once and then compacted, and one over all placed meshes, built per frame.
#include "Display/Device/Vulkan/VulkanCore.h"
#include <memory>
#include <unordered_map>

namespace Display { namespace Vulkan {

struct S_RayGeometry
{
    VkBuffer vertices; VkDeviceSize vertexOffset; uint32_t stride, vertexCount; VkFormat format; // of the position, which comes first
    VkBuffer indices; uint32_t firstIndex, indexCount;
    bool wide, strip; // 32-bit indices; triangle strip rather than list
    bool opaque;      // false where a texture cuts holes
};
struct S_RayInstance { uint32_t mesh; VkTransformMatrixKHR transform; uint32_t custom; uint8_t mask; }; // custom: 24 bits, for the shader

class C_RayScene
{
public:
    explicit C_RayScene(C_Core& core) : m_Core(core) {}
    ~C_RayScene();
    bool Initialise(); // false without ray tracing support

    // Any thread. The buffers must outlive the mesh's first build and need a
    // device address; the vertices must outlive the mesh if shaders read them.
    uint32_t AddMesh(std::vector<S_RayGeometry> geometry);
    void RemoveMesh(uint32_t mesh);

    // While a frame records, outside a render pass. Builds waiting meshes up to
    // the budget (at least one), then the scene; instances of others are left out.
    bool Build(const std::vector<S_RayInstance>& instances, uint32_t triangleBudget = 1 << 18);

    VkDeviceAddress Lists(uint32_t mesh) const; // of the mesh's triangles as 32-bit indices, geometry after geometry; 0 before it is built
    VkDeviceAddress Top() const { return m_Top.address; }
    size_t Waiting() const { return m_Waiting.size(); }
    VkDeviceSize Bytes() const { return m_Bytes; } // of all mesh structures

private:
    struct S_Structure { S_Buffer buffer; VkAccelerationStructureKHR handle = VK_NULL_HANDLE; VkDeviceAddress address = 0; };
    struct S_Mesh
    {
        std::vector<S_RayGeometry> geometry; uint32_t triangles = 0;
        S_Buffer list; VkDeviceAddress lists = 0; // 32-bit triangle lists of all geometries
        S_Structure structure; uint32_t query = UINT32_MAX; uint64_t built = 0;
    };
    struct S_Work;
    bool Create(S_Structure& structure, VkAccelerationStructureTypeKHR type, VkDeviceSize bytes);
    void Destroy(S_Structure& structure);
    void Destroy(S_Mesh& mesh);
    bool Grow(S_Buffer& buffer, VkDeviceSize bytes, VkBufferUsageFlags usage);
    VkDeviceAddress Address(const S_Buffer& buffer) const;
    bool Compact(S_Work& work);
    bool BuildMeshes(S_Work& work, uint32_t triangleBudget);
    bool BuildTop(S_Work& work, const std::vector<S_RayInstance>& instances);

    C_Core& m_Core;
    std::mutex m_Lock; // the three below
    std::unordered_map<uint32_t, S_Mesh> m_Meshes; std::deque<uint32_t> m_Waiting; uint32_t m_NextMesh = 1;
    std::vector<uint32_t> m_Compacting, m_FreeQueries;
    S_Structure m_Top; uint32_t m_TopCapacity = 0;
    S_Buffer m_Scratch, m_TopScratch; VkDeviceSize m_ScratchAlignment = 256, m_Bytes = 0;
    VkQueryPool m_Queries = VK_NULL_HANDLE; VkPipelineLayout m_Layout = VK_NULL_HANDLE; VkPipeline m_ToLists = VK_NULL_HANDLE;
};

} }

#endif
