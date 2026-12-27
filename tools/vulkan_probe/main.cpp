// [Blur2PC][Vulkan] Draw with two of the game's own built-in shaders, read the
// pixels back, then present to a window. Exit code 0 means every check passed.
// Usage: vulkan_probe <_work/build/gen/vulkan> <vs module hash> <ps module hash>
#include <windows.h>
#include "Display/Device/Vulkan/VulkanCore.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include "Display/Device/Vulkan/VulkanFormats.h"
using namespace Display::Vulkan;

static VkShaderModule Load(VkDevice device, const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    VkShaderModuleCreateInfo info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = bytes.size(); info.pCode = reinterpret_cast<const uint32_t*>(bytes.data());
    VkShaderModule module = VK_NULL_HANDLE;
    if (!bytes.empty()) vkCreateShaderModule(device, &info, nullptr, &module);
    return module;
}

int main(int argc, char** argv)
{
    if (argc != 4) { puts("usage: vulkan_probe <library> <vs> <ps>"); return 2; }
    WNDCLASSW type = {}; type.lpfnWndProc = DefWindowProcW; type.hInstance = GetModuleHandleW(nullptr); type.lpszClassName = L"BlurVulkanProbe";
    RegisterClassW(&type);
    HWND window = CreateWindowExW(WS_EX_NOACTIVATE, type.lpszClassName, L"Blur Vulkan probe", WS_OVERLAPPEDWINDOW, 40, 40, 480, 320, nullptr, nullptr, type.hInstance, nullptr);
    ShowWindow(window, SW_SHOWNOACTIVATE);
    int failures = 0;
    auto check = [&](bool ok, const char* what) { printf("%s %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; };
    unsigned errors = 0;
    {
        C_Core core;
        if (!core.Initialise(window, true)) { printf("FAIL initialise: %s\n", core.Error()); return 1; }
        printf("%s, ray tracing %s, async compute %s\n", core.Name(), core.RayTracing() ? "yes" : "no", core.ComputeFamily() ? "yes" : "no");
        VkDevice device = core.Device();
        const std::string library = std::string(argv[1]) + "/spirv/";
        VkShaderModule vs = Load(device, library + argv[2] + ".spv"), ps = Load(device, library + argv[3] + ".spv");
        check(vs && ps, "load game shaders");
        if (!vs || !ps) return 1;

        // Interface of compile_spirv.py: set 1 = pixel stage, b13 = alpha test state.
        VkDescriptorSetLayoutBinding binding = {13, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT};
        VkDescriptorSetLayoutCreateInfo layout = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        VkDescriptorSetLayout sets[2]; vkCreateDescriptorSetLayout(device, &layout, nullptr, &sets[0]);
        layout.bindingCount = 1; layout.pBindings = &binding; vkCreateDescriptorSetLayout(device, &layout, nullptr, &sets[1]);
        VkPipelineLayoutCreateInfo pipelineLayout = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pipelineLayout.setLayoutCount = 2; pipelineLayout.pSetLayouts = sets;
        VkPipelineLayout programLayout; vkCreatePipelineLayout(device, &pipelineLayout, nullptr, &programLayout);

        struct S_Vertex { float position[2], colour[4], uv[2]; };
        VkVertexInputBindingDescription stream = {0, sizeof(S_Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription attributes[] = {{20, 0, VK_FORMAT_R32G32_SFLOAT, 0}, {16, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 8}, {0, 0, VK_FORMAT_R32G32_SFLOAT, 24}};
        VkPipelineVertexInputStateCreateInfo input = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount = 1; input.pVertexBindingDescriptions = &stream; input.vertexAttributeDescriptionCount = 3; input.pVertexAttributeDescriptions = attributes;
        VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = vs; stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = ps;
        stages[0].pName = stages[1].pName = "main";
        VkPipelineInputAssemblyStateCreateInfo assembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; raster.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo samples = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend = {}; blend.colorWriteMask = 15;
        VkPipelineColorBlendStateCreateInfo blending = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; blending.attachmentCount = 1; blending.pAttachments = &blend;
        const VkDynamicState dynamics[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO}; dynamic.dynamicStateCount = 2; dynamic.pDynamicStates = dynamics;
        const VkFormat format = VK_FORMAT_B8G8R8A8_UNORM;
        VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO}; rendering.colorAttachmentCount = 1; rendering.pColorAttachmentFormats = &format;
        VkGraphicsPipelineCreateInfo info = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &rendering};
        info.stageCount = 2; info.pStages = stages; info.pVertexInputState = &input; info.pInputAssemblyState = &assembly; info.pViewportState = &viewport;
        info.pRasterizationState = &raster; info.pMultisampleState = &samples; info.pColorBlendState = &blending; info.pDynamicState = &dynamic; info.layout = programLayout;
        VkPipeline pipeline = VK_NULL_HANDLE;
        check(vkCreateGraphicsPipelines(device, core.PipelineCache(), 1, &info, nullptr, &pipeline) == VK_SUCCESS, "create pipeline");

        auto draw = [&](VkCommandBuffer commands, S_Image& target)
        {
            // Upper-left half in D3D clip space: +y is up, so the viewport is flipped.
            const S_Vertex triangle[3] = {{{-1, 1}, {1, .5f, .25f, 1}, {}}, {{1, 1}, {1, .5f, .25f, 1}, {}}, {{-1, -1}, {1, .5f, .25f, 1}, {}}};
            const S_Slice vertices = core.Upload(sizeof(triangle)), alpha = core.Upload(16);
            memcpy(vertices.data, triangle, sizeof(triangle)); memset(alpha.data, 0, 16);
            const VkDescriptorSet set = core.AllocateSet(sets[1]);
            const VkDescriptorBufferInfo buffer = {alpha.buffer, alpha.offset, 16};
            VkWriteDescriptorSet write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; write.dstSet = set; write.dstBinding = 13; write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; write.pBufferInfo = &buffer;
            vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
            C_Core::Transition(commands, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            VkRenderingAttachmentInfo attachment = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}; attachment.imageView = target.view; attachment.imageLayout = target.layout;
            attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE; attachment.clearValue.color = {{0, 0, 1, 1}};
            VkRenderingInfo pass = {VK_STRUCTURE_TYPE_RENDERING_INFO}; pass.renderArea.extent = target.extent; pass.layerCount = 1; pass.colorAttachmentCount = 1; pass.pColorAttachments = &attachment;
            vkCmdBeginRendering(commands, &pass);
            const VkViewport view = {0, float(target.extent.height), float(target.extent.width), -float(target.extent.height), 0, 1}; const VkRect2D scissor = {{0, 0}, target.extent};
            vkCmdSetViewport(commands, 0, 1, &view); vkCmdSetScissor(commands, 0, 1, &scissor);
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, programLayout, 1, 1, &set, 0, nullptr);
            vkCmdBindVertexBuffers(commands, 0, 1, &vertices.buffer, &vertices.offset); vkCmdDraw(commands, 3, 1, 0, 0);
            vkCmdEndRendering(commands);
        };

        S_Image offscreen; S_Buffer readback;
        core.CreateImage({64, 64}, format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, offscreen);
        core.CreateBuffer(64 * 64 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, readback);
        VkCommandBuffer commands = core.BeginFrame();
        draw(commands, offscreen);
        C_Core::Transition(commands, offscreen, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy copy = {}; copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; copy.imageExtent = {64, 64, 1};
        vkCmdCopyImageToBuffer(commands, offscreen.image, offscreen.layout, readback.buffer, 1, &copy);
        core.EndFrame(); core.WaitIdle();
        const unsigned char* pixels = static_cast<unsigned char*>(readback.mapped);
        auto near_ = [&](int x, int y, int r, int g, int b) { const unsigned char* p = pixels + (y * 64 + x) * 4; return abs(p[2] - r) < 2 && abs(p[1] - g) < 2 && abs(p[0] - b) < 2; };
        check(near_(8, 8, 255, 128, 64), "game shaders draw the vertex colour at upper left");
        check(near_(56, 56, 0, 0, 255), "clear colour is untouched at lower right");

        // Loader threads create and fill buffers while the main thread submits.
        S_Buffer results[4]; std::atomic<int> uploaded{0};
        std::vector<std::thread> loaders;
        for (int t = 0; t < 4; ++t)
        {
            core.CreateBuffer(256 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, results[t]);
            loaders.emplace_back([&, t]
            {
                for (unsigned i = 0; i < 256; ++i)
                {
                    S_Buffer source;
                    if (!core.CreateBuffer(4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, source)) return;
                    *static_cast<unsigned*>(source.mapped) = t * 1000 + i;
                    const VkBuffer from = source.buffer, to = results[t].buffer;
                    core.Enqueue([=](VkCommandBuffer setup) { const VkBufferCopy region = {0, i * 4, 4}; vkCmdCopyBuffer(setup, from, to, 1, &region); });
                    core.Destroy(source);
                    ++uploaded;
                }
            });
        }
        while (uploaded < 1024) { if (!core.BeginFrame() || !core.EndFrame()) break; }
        for (auto& loader : loaders) loader.join();
        core.BeginFrame(); core.EndFrame(); core.WaitIdle();
        bool intact = true;
        for (int t = 0; t < 4; ++t) for (unsigned i = 0; i < 256; ++i) intact &= static_cast<unsigned*>(results[t].mapped)[i] == t * 1000 + i;
        check(intact, "1024 uploads from four threads arrive while frames are submitted");

        int unsupported = 0;
        for (int f = 1; f < 120; ++f)
            for (bool depth : {false, true})
                if (const S_Format* item = FindFormat(DXGI_FORMAT(f), depth))
                {
                    VkFormatProperties properties; vkGetPhysicalDeviceFormatProperties(core.Physical(), item->format, &properties);
                    const bool isDepth = (item->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
                    const VkFormatFeatureFlags need = isDepth ? VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT : VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
                    const bool vertexOnly = (properties.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT) && f == DXGI_FORMAT_R32G32B32_FLOAT;
                    if ((properties.optimalTilingFeatures & need) != need && !vertexOnly) { printf("  DXGI format %d is not usable\n", f); ++unsupported; }
                }
        check(unsupported == 0, "the GPU supports every mapped texture format");

        int presented = 0;
        for (int i = 0; i < 120; ++i)
        {
            MSG message; while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
            if (i == 40) SetWindowPos(window, nullptr, 0, 0, 640, 400, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            commands = core.BeginFrame(); if (!commands) break;
            if (S_Image* back = core.AcquireBackBuffer(i < 80)) { draw(commands, *back); ++presented; }
            if (!core.EndFrame()) break;
        }
        check(presented == 120, "present 120 frames across a resize and a vsync change");
        if (core.Error()[0]) printf("error: %s\n", core.Error());
        core.WaitIdle();
        core.Destroy(offscreen); core.Destroy(readback); for (S_Buffer& buffer : results) core.Destroy(buffer);
        vkDestroyPipeline(device, pipeline, nullptr); vkDestroyPipelineLayout(device, programLayout, nullptr);
        for (auto set : sets) vkDestroyDescriptorSetLayout(device, set, nullptr);
        vkDestroyShaderModule(device, vs, nullptr); vkDestroyShaderModule(device, ps, nullptr);
        core.Shutdown(); errors = core.ValidationErrors();
    }
    check(errors == 0, "no validation errors, including shutdown");
    return failures ? 1 : 0;
}
