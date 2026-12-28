// [Blur2PC][Vulkan] Builds the ray scene from strips and lists in the formats the
// levels use, traces rays through it, and compares every hit with the same ray
// tested against every triangle on the CPU. Exit code 0 means all agree.
#include "Display/Device/Vulkan/VulkanRayScene.h"
#include "trace.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
using namespace Display::Vulkan;

struct S_Vector { double x, y, z; };
static S_Vector operator-(S_Vector a, S_Vector b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static S_Vector Cross(S_Vector a, S_Vector b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static double Dot(S_Vector a, S_Vector b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
struct S_Triangle { S_Vector corners[3]; uint32_t geometry, index; };
struct S_Hit { float distance; uint32_t instance, geometry, triangle; };

static uint16_t Half(float value) // values here are exact in 16 bits
{
    uint32_t bits; memcpy(&bits, &value, 4);
    if (value == 0) return 0;
    return uint16_t((bits >> 16 & 0x8000) | ((bits >> 23 & 255) - 112) << 10 | (bits >> 13 & 1023));
}
static VkBuffer Static(C_Core& core, const void* data, size_t bytes, std::vector<S_Buffer>& keep)
{
    S_Buffer buffer;
    core.CreateBuffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, true, buffer);
    memcpy(buffer.mapped, data, bytes); keep.push_back(buffer);
    return buffer.buffer;
}
static VkDeviceAddress Address(C_Core& core, VkBuffer buffer)
{
    VkBufferDeviceAddressInfo info = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO}; info.buffer = buffer;
    return vkGetBufferDeviceAddress(core.Device(), &info);
}

int main()
{
    C_Core core;
    if (!core.Initialise(nullptr, true)) { printf("FAIL %s\n", core.Error()); return 1; }
    if (!core.RayTracing()) { puts("SKIP no ray tracing support"); return 0; }
    std::vector<S_Buffer> keep; int failures = 0;
    {
    C_RayScene scene(core);
    if (!scene.Initialise()) { puts("FAIL scene"); return 1; }
    std::mt19937 random(316);
    std::vector<std::vector<S_Triangle>> meshes; std::vector<uint32_t> ids; uint32_t expectedTriangles = 0;
    // Bumpy patches: position format, 16/32-bit indices, strip or list, two geometries in the last.
    struct S_Kind { VkFormat format; bool wide, strip; int geometries; };
    for (const S_Kind kind : {S_Kind{VK_FORMAT_R32G32B32_SFLOAT, false, true, 1}, S_Kind{VK_FORMAT_R16G16B16A16_SFLOAT, false, true, 1}, S_Kind{VK_FORMAT_R32G32B32A32_SFLOAT, false, false, 1}, S_Kind{VK_FORMAT_R32G32B32_SFLOAT, true, true, 2}})
    {
        std::vector<S_Triangle> triangles; std::vector<S_RayGeometry> geometry;
        for (int g = 0; g < kind.geometries; ++g)
        {
            const int side = 12; const uint32_t stride = 36, lead = 72, first = kind.strip ? 7 : 6; // data in front, as in the shared level buffers
            std::vector<S_Vector> points; std::vector<char> bytes(lead + size_t(side) * side * stride);
            for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x)
            {
                const float value[4] = {float(x) - 5.5f, float(int(random() % 9) - 4) / 8 + g * 2, float(y) - 5.5f, 1};
                char* at = bytes.data() + lead + points.size() * stride;
                if (kind.format == VK_FORMAT_R16G16B16A16_SFLOAT) for (int i = 0; i < 4; ++i) { const uint16_t half = Half(value[i]); memcpy(at + i * 2, &half, 2); }
                else memcpy(at, value, kind.format == VK_FORMAT_R32G32B32_SFLOAT ? 12 : 16);
                points.push_back({value[0], value[1], value[2]});
            }
            std::vector<uint32_t> indices(first, 3); const uint32_t cut = 0xffffffff;
            for (int y = 0; y + 1 < side; ++y)
                if (kind.strip)
                {
                    if (y % 3 == 2) indices.push_back(cut); // cut, or joined by repeated corners
                    else if (y) { indices.push_back(indices.back()); indices.push_back(uint32_t(y * side)); }
                    for (int x = 0; x < side; ++x) { indices.push_back(uint32_t(y * side + x)); indices.push_back(uint32_t((y + 1) * side + x)); }
                }
                else for (int x = 0; x + 1 < side; ++x) for (int corner : {0, side, 1, 1, side, side + 1}) indices.push_back(uint32_t(y * side + x + corner));
            const uint32_t count = uint32_t(indices.size()) - first, faces = kind.strip ? count - 2 : count / 3;
            for (uint32_t i = 0; i < faces; ++i)
            {
                const uint32_t* c = &indices[first + (kind.strip ? i : i * 3)];
                if (c[0] == cut || c[1] == cut || c[2] == cut || c[0] == c[1] || c[1] == c[2] || c[0] == c[2]) continue;
                triangles.push_back({{points[c[0]], points[c[1]], points[c[2]]}, uint32_t(g), i});
            }
            std::vector<uint16_t> narrow(indices.begin(), indices.end());
            geometry.push_back({Static(core, bytes.data(), bytes.size(), keep), lead, stride, uint32_t(points.size()), kind.format,
                kind.wide ? Static(core, indices.data(), indices.size() * 4, keep) : Static(core, narrow.data(), (narrow.size() + 1) / 2 * 4, keep), first, count, kind.wide, kind.strip, true});
        }
        expectedTriangles += uint32_t(triangles.size()); meshes.push_back(triangles); ids.push_back(scene.AddMesh(geometry));
    }

    std::vector<S_RayInstance> instances; std::vector<uint32_t> placedMesh;
    for (uint32_t i = 0; i < 24; ++i)
    {
        const double turn = i * .7, size = 1 + i % 3 * .5; S_RayInstance item = {ids[i % 4], {}, i, 0xff};
        const double m[3][4] = {{cos(turn) * size, 0, sin(turn) * size, (i % 6) * 14. - 35}, {0, size, 0, (i % 4) * 3.}, {-sin(turn) * size, 0, cos(turn) * size, (i / 6) * 14. - 21}};
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 4; ++c) item.transform.matrix[r][c] = float(m[r][c]);
        instances.push_back(item); placedMesh.push_back(i % 4);
    }

    const uint32_t count = 20000; std::vector<float> rays; std::uniform_real_distribution<float> unit(-1, 1);
    for (uint32_t i = 0; i < count; ++i)
    {
        const float from[3] = {unit(random) * 45, 25 + unit(random) * 4, unit(random) * 30}, to[3] = {unit(random) * 45, 0, unit(random) * 30};
        const float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]}, length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        rays.insert(rays.end(), {from[0], from[1], from[2], 0, d[0] / length, d[1] / length, d[2] / length, 0});
    }
    const VkBuffer rayBuffer = Static(core, rays.data(), rays.size() * 4, keep);
    S_Buffer hits; core.CreateBuffer(count * sizeof(S_Hit), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, hits); keep.push_back(hits);

    struct { VkDeviceAddress scene, rays, hits; uint32_t count, pad; } constants = {0, Address(core, rayBuffer), Address(core, hits.buffer), count, 0};
    const VkPushConstantRange range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants)}; VkPipelineLayout layout; VkPipeline pipeline; VkShaderModule shader;
    VkPipelineLayoutCreateInfo layoutInfo = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; layoutInfo.pushConstantRangeCount = 1; layoutInfo.pPushConstantRanges = &range; vkCreatePipelineLayout(core.Device(), &layoutInfo, nullptr, &layout);
    VkShaderModuleCreateInfo code = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; code.codeSize = sizeof(trace); code.pCode = trace; vkCreateShaderModule(core.Device(), &code, nullptr, &shader);
    VkComputePipelineCreateInfo info = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; info.layout = layout; info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; info.stage.module = shader; info.stage.pName = "main"; vkCreateComputePipelines(core.Device(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);

    auto Trace = [&](uint32_t budget)
    {
        core.BeginFrame(); if (!scene.Build(instances, budget)) { printf("FAIL build %s\n", core.Error()); ++failures; }
        constants.scene = scene.Top();
        core.Recorder().Record([=](VkCommandBuffer commands)
        {
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline); vkCmdPushConstants(commands, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants); vkCmdDispatch(commands, (count + 63) / 64, 1, 1);
            VkMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT};
            VkDependencyInfo dependency = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; dependency.memoryBarrierCount = 1; dependency.pMemoryBarriers = &barrier; vkCmdPipelineBarrier2(commands, &dependency);
        });
        core.EndFrame(); core.WaitIdle();
    };
    auto Compare = [&](const char* name)
    {
        const S_Hit* got = static_cast<const S_Hit*>(hits.mapped); uint32_t wrong = 0, edge = 0, struck = 0; double worst = 0;
        for (uint32_t r = 0; r < count; ++r)
        {
            const float* ray = &rays[r * 8]; const S_Vector from = {ray[0], ray[1], ray[2]}, along = {ray[4], ray[5], ray[6]};
            double best = 1e30, second = 1e30, margin = 1; uint32_t instance = 0, geometry = 0, triangle = 0;
            for (uint32_t i = 0; i < instances.size(); ++i)
            {
                if (instances[i].mesh == 0) continue;
                const auto& m = instances[i].transform.matrix;
                auto Place = [&](S_Vector p) { return S_Vector{m[0][0] * p.x + m[0][1] * p.y + m[0][2] * p.z + m[0][3], m[1][0] * p.x + m[1][1] * p.y + m[1][2] * p.z + m[1][3], m[2][0] * p.x + m[2][1] * p.y + m[2][2] * p.z + m[2][3]}; };
                for (const S_Triangle& t : meshes[placedMesh[i]])
                {
                    const S_Vector a = Place(t.corners[0]), ab = Place(t.corners[1]) - a, ac = Place(t.corners[2]) - a, p = Cross(along, ac); const double det = Dot(ab, p);
                    if (std::fabs(det) < 1e-12) continue;
                    const S_Vector s = from - a, q = Cross(s, ab); const double u = Dot(s, p) / det, v = Dot(along, q) / det, w = 1 - u - v, distance = Dot(ac, q) / det, least = std::min({u, v, w});
                    if (distance <= 0) continue;
                    if (std::fabs(least) < 1e-4) margin = 0; // either side of an edge is right
                    if (least < 0) continue;
                    if (distance < best) { second = best; best = distance; instance = i; geometry = t.geometry; triangle = t.index; } else second = std::min(second, distance);
                }
            }
            const bool hit = best < 1e29; struck += hit;
            if (margin == 0 || (hit && second - best < 1e-3)) { ++edge; continue; }
            const bool same = hit == (got[r].distance >= 0) && (!hit || (got[r].instance == instance && got[r].geometry == geometry && got[r].triangle == triangle && std::fabs(got[r].distance - best) < 2e-3));
            if (hit && same) worst = std::max(worst, std::fabs(got[r].distance - best));
            if (!same && wrong++ < 3) printf("  ray %u: %f in %u/%u/%u, CPU %f in %u/%u/%u\n", r, got[r].distance, got[r].instance, got[r].geometry, got[r].triangle, hit ? best : -1, instance, geometry, triangle);
        }
        if (wrong || struck < count / 4) { ++failures; printf("FAIL "); }
        printf("%s: %u rays, %u hits, %u wrong, %u at edges not judged, largest distance error %.6f, %llu KB of structures\n", name, count, struck, wrong, edge, worst, (unsigned long long)scene.Bytes() / 1024);
    };
    Trace(1 << 18); const VkDeviceSize built = scene.Bytes(); Compare("built");
    Trace(1 << 18); Trace(1 << 18); Compare("compacted");
    if (scene.Bytes() >= built) { puts("FAIL nothing was compacted"); ++failures; }
    scene.RemoveMesh(ids[1]); for (S_RayInstance& item : instances) if (item.mesh == ids[1]) item.mesh = 0;
    Trace(1 << 18); Compare("one mesh removed");
    vkDestroyPipeline(core.Device(), pipeline, nullptr); vkDestroyPipelineLayout(core.Device(), layout, nullptr); vkDestroyShaderModule(core.Device(), shader, nullptr);
    printf("%u triangles in %zu meshes\n", expectedTriangles, meshes.size());
    }
    for (S_Buffer& buffer : keep) core.Destroy(buffer);
    core.WaitIdle(); core.Shutdown();
    printf("%d failures; validation errors %u; error \"%s\"\n", failures, core.ValidationErrors(), core.Error());
    return failures || core.ValidationErrors() || core.Error()[0];
}
