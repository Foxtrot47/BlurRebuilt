// [Blur2PC][Vulkan] See VulkanCore.h.
#include <windows.h>
#define VOLK_IMPLEMENTATION
#include <volk.h>
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
#include "Display/Device/Vulkan/VulkanCore.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace Display { namespace Vulkan {

static void (*g_Log)(const char*) = nullptr;
void SetLog(void (*log)(const char*)) { g_Log = log; }
void Log(const char* format, ...)
{
    char text[1024]; va_list arguments; va_start(arguments, format); vsnprintf(text, sizeof(text), format, arguments); va_end(arguments);
    if (g_Log) g_Log(text); else fprintf(stderr, "%s\n", text);
}

namespace
{
const VkDeviceSize UploadBlockBytes = 8 << 20;
bool HasExtension(const std::vector<VkExtensionProperties>& list, const char* name)
{
    for (const auto& item : list) if (!strcmp(item.extensionName, name)) return true;
    return false;
}
}

bool C_Core::Fail(const char* what, VkResult result)
{
    if (!m_Error[0]) snprintf(m_Error, sizeof(m_Error), "%s (VkResult %d)", what, int(result));
    return false;
}

VkBool32 C_Core::OnMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT,
    const VkDebugUtilsMessengerCallbackDataEXT* data, void* user)
{
    C_Core* core = static_cast<C_Core*>(user);
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) ++core->m_ValidationErrors;
    Log("vulkan: %s", data->pMessage);
    return VK_FALSE;
}

bool C_Core::Initialise(HWND window, bool validation)
{
    m_Window = window;
    if (volkInitialize() != VK_SUCCESS) return Fail("No Vulkan driver is installed");
    if (volkGetInstanceVersion() < VK_API_VERSION_1_3) return Fail("Vulkan 1.3 is required");

    std::vector<const char*> extensions, layers;
    if (window) { extensions.push_back(VK_KHR_SURFACE_EXTENSION_NAME); extensions.push_back(VK_KHR_WIN32_SURFACE_EXTENSION_NAME);
        uint32_t count = 0; vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> available(count); vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());
        m_ColourSpaces = HasExtension(available, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
        if (m_ColourSpaces) extensions.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME); }
    if (validation) { extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME); layers.push_back("VK_LAYER_KHRONOS_validation"); }
    VkApplicationInfo application = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    application.pApplicationName = "Blur Rebuilt"; application.apiVersion = VK_API_VERSION_1_3;
    VkDebugUtilsMessengerCreateInfoEXT messenger = {VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    messenger.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    messenger.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    messenger.pfnUserCallback = OnMessage; messenger.pUserData = this;
    const VkBool32 enabled = VK_TRUE;
    const VkLayerSettingEXT setting = {"VK_LAYER_KHRONOS_validation", "validate_sync", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &enabled};
    VkLayerSettingsCreateInfoEXT settings = {VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT, &messenger, 1, &setting};
    VkInstanceCreateInfo instance = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    if (validation) instance.pNext = &settings;
    instance.pApplicationInfo = &application;
    instance.enabledExtensionCount = uint32_t(extensions.size()); instance.ppEnabledExtensionNames = extensions.data();
    instance.enabledLayerCount = uint32_t(layers.size()); instance.ppEnabledLayerNames = layers.data();
    VkResult result = vkCreateInstance(&instance, nullptr, &m_Instance);
    if (result != VK_SUCCESS) return Fail("vkCreateInstance", result);
    volkLoadInstance(m_Instance);
    if (validation) vkCreateDebugUtilsMessengerEXT(m_Instance, &messenger, nullptr, &m_Messenger);
    if (window)
    {
        VkWin32SurfaceCreateInfoKHR surface = {VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
        surface.hinstance = GetModuleHandleW(nullptr); surface.hwnd = window;
        result = vkCreateWin32SurfaceKHR(m_Instance, &surface, nullptr, &m_Surface);
        if (result != VK_SUCCESS) return Fail("vkCreateWin32SurfaceKHR", result);
    }
    return CreateDevice();
}

bool C_Core::CreateDevice()
{
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(m_Instance, &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(m_Instance, &count, devices.data());
    int best = -1;
    for (VkPhysicalDevice device : devices)
    {
        VkPhysicalDeviceProperties properties; vkGetPhysicalDeviceProperties(device, &properties);
        if (properties.apiVersion < VK_API_VERSION_1_3) continue;
        const int score = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 :
            properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1 : 0;
        if (score > best) { best = score; m_Physical = device; m_Properties = properties; }
    }
    if (!m_Physical) return Fail("No Vulkan 1.3 GPU found");

    vkGetPhysicalDeviceQueueFamilyProperties(m_Physical, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(m_Physical, &count, families.data());
    uint32_t graphics = UINT32_MAX, compute = UINT32_MAX;
    for (uint32_t i = 0; i < count; ++i)
    {
        VkBool32 present = VK_TRUE;
        if (m_Surface) vkGetPhysicalDeviceSurfaceSupportKHR(m_Physical, i, m_Surface, &present);
        const VkQueueFlags flags = families[i].queueFlags;
        if (graphics == UINT32_MAX && (flags & VK_QUEUE_GRAPHICS_BIT) && present) graphics = i;
        if (compute == UINT32_MAX && (flags & VK_QUEUE_COMPUTE_BIT) && !(flags & VK_QUEUE_GRAPHICS_BIT)) compute = i;
    }
    if (graphics == UINT32_MAX) return Fail("The GPU has no queue that can draw to this window");
    m_GraphicsFamily = graphics; m_ComputeFamily = compute == UINT32_MAX ? graphics : compute;

    vkEnumerateDeviceExtensionProperties(m_Physical, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> available(count);
    vkEnumerateDeviceExtensionProperties(m_Physical, nullptr, &count, available.data());
    std::vector<const char*> extensions;
    if (m_Surface) extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    const char* tracing[] = {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, VK_KHR_RAY_QUERY_EXTENSION_NAME,
        VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME};
    m_RayTracing = true;
    for (const char* name : tracing) m_RayTracing &= HasExtension(available, name);

    VkPhysicalDeviceRayQueryFeaturesKHR query = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR structure = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &query};
    VkPhysicalDeviceVulkan13Features v13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    if (m_RayTracing) v13.pNext = &structure;
    VkPhysicalDeviceVulkan12Features v12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &v13};
    VkPhysicalDeviceFeatures2 supported = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v12};
    vkGetPhysicalDeviceFeatures2(m_Physical, &supported);
    m_RayTracing = m_RayTracing && query.rayQuery && structure.accelerationStructure && v12.bufferDeviceAddress &&
        v12.descriptorIndexing && v12.runtimeDescriptorArray && v12.shaderSampledImageArrayNonUniformIndexing;
    if (m_RayTracing) extensions.insert(extensions.end(), std::begin(tracing), std::end(tracing));
    if (!v13.dynamicRendering || !v13.synchronization2 || !v12.timelineSemaphore || !v12.hostQueryReset || !v12.scalarBlockLayout ||
        !v13.shaderDemoteToHelperInvocation ||
        !supported.features.samplerAnisotropy || !supported.features.textureCompressionBC)
        return Fail("The GPU lacks a required Vulkan feature");

    const VkBool32 address = v12.bufferDeviceAddress, runtime = v12.runtimeDescriptorArray, indexing = v12.descriptorIndexing,
        nonUniform = v12.shaderSampledImageArrayNonUniformIndexing, partial = v12.descriptorBindingPartiallyBound,
        update = v12.descriptorBindingSampledImageUpdateAfterBind;
    query = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR}; query.rayQuery = VK_TRUE;
    structure = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &query}; structure.accelerationStructure = VK_TRUE;
    v13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES}; if (m_RayTracing) v13.pNext = &structure;
    v13.dynamicRendering = v13.synchronization2 = VK_TRUE;
    v13.shaderDemoteToHelperInvocation = VK_TRUE; // HLSL discard
    v12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &v13};
    v12.timelineSemaphore = v12.scalarBlockLayout = v12.hostQueryReset = VK_TRUE; v12.bufferDeviceAddress = address;
    v12.runtimeDescriptorArray = runtime; v12.descriptorIndexing = indexing;
    v12.shaderSampledImageArrayNonUniformIndexing = nonUniform; v12.descriptorBindingPartiallyBound = partial;
    v12.descriptorBindingSampledImageUpdateAfterBind = update;
    VkPhysicalDeviceFeatures2 wanted = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v12};
    wanted.features.samplerAnisotropy = wanted.features.textureCompressionBC = VK_TRUE;
    wanted.features.independentBlend = supported.features.independentBlend;
    wanted.features.depthBiasClamp = supported.features.depthBiasClamp;
    wanted.features.depthClamp = supported.features.depthClamp;
    wanted.features.fillModeNonSolid = supported.features.fillModeNonSolid;
    wanted.features.occlusionQueryPrecise = supported.features.occlusionQueryPrecise;

    const float priority = 1.f;
    VkDeviceQueueCreateInfo queues[2] = {{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}, {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}};
    queues[0].queueFamilyIndex = m_GraphicsFamily; queues[1].queueFamilyIndex = m_ComputeFamily;
    for (auto& queue : queues) { queue.queueCount = 1; queue.pQueuePriorities = &priority; }
    VkDeviceCreateInfo info = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &wanted};
    info.queueCreateInfoCount = m_ComputeFamily != m_GraphicsFamily ? 2 : 1; info.pQueueCreateInfos = queues;
    info.enabledExtensionCount = uint32_t(extensions.size()); info.ppEnabledExtensionNames = extensions.data();
    VkResult result = vkCreateDevice(m_Physical, &info, nullptr, &m_Device);
    if (result != VK_SUCCESS) return Fail("vkCreateDevice", result);
    volkLoadDevice(m_Device);
    vkGetDeviceQueue(m_Device, m_GraphicsFamily, 0, &m_Graphics);
    vkGetDeviceQueue(m_Device, m_ComputeFamily, 0, &m_Compute);

    VmaVulkanFunctions functions = {}; functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr; functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo allocator = {};
    allocator.flags = address ? VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT : 0;
    allocator.physicalDevice = m_Physical; allocator.device = m_Device; allocator.instance = m_Instance;
    allocator.pVulkanFunctions = &functions; allocator.vulkanApiVersion = VK_API_VERSION_1_3;
    result = vmaCreateAllocator(&allocator, &m_Allocator);
    if (result != VK_SUCCESS) return Fail("vmaCreateAllocator", result);
    VkPipelineCacheCreateInfo cache = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    vkCreatePipelineCache(m_Device, &cache, nullptr, &m_PipelineCache);

    VkSemaphoreTypeCreateInfo timeline = {VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO}; timeline.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    VkSemaphoreCreateInfo semaphore = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &timeline};
    result = vkCreateSemaphore(m_Device, &semaphore, nullptr, &m_Timeline);
    if (result != VK_SUCCESS) return Fail("vkCreateSemaphore", result);
    semaphore.pNext = nullptr;
    for (S_Frame& frame : m_Frames)
    {
        VkCommandPoolCreateInfo pool = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pool.queueFamilyIndex = m_GraphicsFamily;
        pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        VkQueryPoolCreateInfo timestamps = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; timestamps.queryType = VK_QUERY_TYPE_TIMESTAMP; timestamps.queryCount = 2;
        if (vkCreateCommandPool(m_Device, &pool, nullptr, &frame.pool) != VK_SUCCESS ||
            vkCreateSemaphore(m_Device, &semaphore, nullptr, &frame.acquired) != VK_SUCCESS ||
            vkCreateQueryPool(m_Device, &timestamps, nullptr, &frame.timestamps) != VK_SUCCESS) return Fail("Frame resources");
        VkCommandBufferAllocateInfo commands = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        commands.commandPool = frame.pool; commands.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; commands.commandBufferCount = 1;
        result = vkAllocateCommandBuffers(m_Device, &commands, &frame.commands);
        if (result == VK_SUCCESS) result = vkAllocateCommandBuffers(m_Device, &commands, &frame.setup);
        if (result != VK_SUCCESS) return Fail("vkAllocateCommandBuffers", result);
    }
    return true;
}

void C_Core::RestorePipelineCache(const void* data, size_t bytes)
{
    // The driver ignores data from another driver or GPU.
    VkPipelineCacheCreateInfo info = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO}; info.initialDataSize = bytes; info.pInitialData = data;
    VkPipelineCache restored = VK_NULL_HANDLE;
    if (vkCreatePipelineCache(m_Device, &info, nullptr, &restored) != VK_SUCCESS) return;
    vkDestroyPipelineCache(m_Device, m_PipelineCache, nullptr);
    m_PipelineCache = restored;
}

void C_Core::Enqueue(std::function<void(VkCommandBuffer)> work)
{
    std::lock_guard<std::mutex> lock(m_PendingLock);
    m_Setup.push_back(std::move(work));
}

void C_Core::Release(std::function<void()> release)
{
    std::lock_guard<std::mutex> lock(m_PendingLock);
    m_Releases.emplace_back(m_Submitted + 1, std::move(release));
}

bool C_Core::Completed(uint64_t value) const
{
    uint64_t reached = 0;
    vkGetSemaphoreCounterValue(m_Device, m_Timeline, &reached);
    return reached >= value;
}

bool C_Core::Wait(uint64_t value)
{
    VkSemaphoreWaitInfo wait = {VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
    wait.semaphoreCount = 1; wait.pSemaphores = &m_Timeline; wait.pValues = &value;
    const VkResult result = vkWaitSemaphores(m_Device, &wait, UINT64_MAX);
    return result == VK_SUCCESS || Fail("The GPU stopped responding", result);
}

VkCommandBuffer C_Core::BeginFrame()
{
    S_Frame& frame = m_Frames[m_Index];
    if (frame.value)
    {
        if (!Wait(frame.value)) return VK_NULL_HANDLE;
        uint64_t times[2] = {};
        if (vkGetQueryPoolResults(m_Device, frame.timestamps, 0, 2, sizeof(times), times, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
            m_GpuMilliseconds = double(times[1] - times[0]) * m_Properties.limits.timestampPeriod * 1e-6;
    }
    std::vector<std::function<void()>> releases;
    {
        std::lock_guard<std::mutex> lock(m_PendingLock);
        while (!m_Releases.empty() && Completed(m_Releases.front().first))
        { releases.push_back(std::move(m_Releases.front().second)); m_Releases.pop_front(); }
    }
    for (auto& release : releases) release();
    frame.uploadBlock = 0; frame.uploadUsed = 0;
    m_Recorder.Record([this, now = &frame](VkCommandBuffer)
    {
        S_Frame& frame = *now;
        for (size_t i = 0; i <= frame.setPool && i < frame.sets.size(); ++i) vkResetDescriptorPool(m_Device, frame.sets[i], 0);
        frame.setPool = 0;
        vkResetCommandPool(m_Device, frame.pool, 0);
        VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(frame.commands, &begin);
        vkCmdResetQueryPool(frame.commands, frame.timestamps, 0, 2);
        vkCmdWriteTimestamp2(frame.commands, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, frame.timestamps, 0);
        m_Current = &frame; m_Recorder.commands = frame.commands;
    });
    m_Recording = true;
    return frame.commands;
}

bool C_Core::EndFrame()
{
    if (!m_Recording) return false;
    S_Frame& frame = m_Frames[m_Index];
    m_Recording = false;

    // Taking the queue and advancing the value together keeps an object that a
    // loader thread queued now from being released with the previous frame.
    std::vector<std::function<void(VkCommandBuffer)>> setup;
    {
        std::lock_guard<std::mutex> lock(m_PendingLock);
        setup.swap(m_Setup);
        frame.value = ++m_Submitted;
    }
    auto* work = new std::vector<std::function<void(VkCommandBuffer)>>(std::move(setup));
    m_Recorder.Record([this, now = &frame, value = frame.value, work](VkCommandBuffer) { Submit(*now, value, *work); delete work; });
    m_Recorder.Publish();
    m_Index = (m_Index + 1) % FramesInFlight;
    return !m_Error[0];
}

void C_Core::Submit(S_Frame& frame, uint64_t value, std::vector<std::function<void(VkCommandBuffer)>>& setup)
{
    const bool present = m_BackBuffer != UINT32_MAX;
    if (present) Transition(frame.commands, m_BackBuffers[m_BackBuffer], VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    vkCmdWriteTimestamp2(frame.commands, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, frame.timestamps, 1);
    vkEndCommandBuffer(frame.commands);
    if (!setup.empty())
    {
        VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(frame.setup, &begin);
        for (auto& work : setup) work(frame.setup);
        vkEndCommandBuffer(frame.setup);
    }
    VkSemaphoreSubmitInfo wait = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO}, signal[2] = {{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO}, {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO}};
    wait.semaphore = frame.acquired; wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    signal[0].semaphore = m_Timeline; signal[0].value = value; signal[0].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    if (present) { signal[1].semaphore = m_Rendered[m_BackBuffer]; signal[1].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; }
    VkCommandBufferSubmitInfo commands[2] = {{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO}, {VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO}};
    commands[0].commandBuffer = frame.setup; commands[1].commandBuffer = frame.commands;
    VkSubmitInfo2 submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.waitSemaphoreInfoCount = present ? 1 : 0; submit.pWaitSemaphoreInfos = &wait;
    submit.commandBufferInfoCount = setup.empty() ? 1 : 2; submit.pCommandBufferInfos = setup.empty() ? commands + 1 : commands;
    submit.signalSemaphoreInfoCount = present ? 2 : 1; submit.pSignalSemaphoreInfos = signal;
    VkResult result = vkQueueSubmit2(m_Graphics, 1, &submit, VK_NULL_HANDLE);
    if (result != VK_SUCCESS)
    {
        Fail("vkQueueSubmit2", result);
        VkSemaphoreSignalInfo done = {VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO}; done.semaphore = m_Timeline; done.value = value;
        vkSignalSemaphore(m_Device, &done); // nothing will complete this frame, and the render thread may wait for it
        return;
    }
    if (present)
    {
        VkPresentInfoKHR info = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        info.waitSemaphoreCount = 1; info.pWaitSemaphores = &m_Rendered[m_BackBuffer];
        info.swapchainCount = 1; info.pSwapchains = &m_Swapchain; info.pImageIndices = &m_BackBuffer;
        result = vkQueuePresentKHR(m_Graphics, &info);
        m_BackBuffer = UINT32_MAX;
        if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) m_Rebuild = true;
        else if (result != VK_SUCCESS) Fail("vkQueuePresentKHR", result);
    }
}

bool C_Core::SupportsLinearOutput() const
{
    if (!m_Surface || !m_ColourSpaces) return false;
    uint32_t count = 0; vkGetPhysicalDeviceSurfaceFormatsKHR(m_Physical, m_Surface, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count); vkGetPhysicalDeviceSurfaceFormatsKHR(m_Physical, m_Surface, &count, formats.data());
    for (const auto& item : formats) if (item.format == VK_FORMAT_R16G16B16A16_SFLOAT && item.colorSpace == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT) return true;
    return false;
}

bool C_Core::CreateSwapchain(bool vsync, bool linear)
{
    vkDeviceWaitIdle(m_Device);
    VkSurfaceCapabilitiesKHR surface;
    VkResult result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_Physical, m_Surface, &surface);
    if (result != VK_SUCCESS) return Fail("Surface capabilities", result);
    if (!surface.currentExtent.width || !surface.currentExtent.height) return false; // minimised
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_Physical, m_Surface, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_Physical, m_Surface, &count, formats.data());
    VkSurfaceFormatKHR format = formats[0];
    const VkFormat wantedFormat = linear ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_B8G8R8A8_UNORM;
    const VkColorSpaceKHR wantedSpace = linear ? VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT : VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    for (const auto& item : formats) if (item.format == wantedFormat && item.colorSpace == wantedSpace) format = item;
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_Physical, m_Surface, &count, nullptr);
    std::vector<VkPresentModeKHR> modes(count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_Physical, m_Surface, &count, modes.data());
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync) for (VkPresentModeKHR wanted : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR} /* the last match wins: tearing, as D3D11 */)
        if (std::find(modes.begin(), modes.end(), wanted) != modes.end()) mode = wanted;

    VkSwapchainCreateInfoKHR info = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = m_Surface; info.minImageCount = std::max(3u, surface.minImageCount);
    if (surface.maxImageCount) info.minImageCount = std::min(info.minImageCount, surface.maxImageCount);
    info.imageFormat = format.format; info.imageColorSpace = format.colorSpace; info.imageExtent = surface.currentExtent;
    info.imageArrayLayers = 1; info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.preTransform = surface.currentTransform; info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = mode; info.clipped = VK_TRUE; info.oldSwapchain = m_Swapchain;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    result = vkCreateSwapchainKHR(m_Device, &info, nullptr, &swapchain);
    if (result != VK_SUCCESS) return Fail("vkCreateSwapchainKHR", result);
    DestroySwapchain();
    m_Swapchain = swapchain; m_Vsync = vsync; m_Linear = linear; m_Rebuild = false;
    vkGetSwapchainImagesKHR(m_Device, m_Swapchain, &count, nullptr);
    std::vector<VkImage> images(count);
    vkGetSwapchainImagesKHR(m_Device, m_Swapchain, &count, images.data());
    for (VkImage image : images)
    {
        S_Image buffer; buffer.image = image; buffer.format = info.imageFormat; buffer.extent = info.imageExtent;
        VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = image; view.viewType = VK_IMAGE_VIEW_TYPE_2D; view.format = buffer.format; view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkSemaphoreCreateInfo semaphore = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; VkSemaphore rendered = VK_NULL_HANDLE;
        if (vkCreateImageView(m_Device, &view, nullptr, &buffer.view) != VK_SUCCESS ||
            vkCreateSemaphore(m_Device, &semaphore, nullptr, &rendered) != VK_SUCCESS) return Fail("Swapchain views");
        m_BackBuffers.push_back(buffer); m_Rendered.push_back(rendered);
    }
    return true;
}

void C_Core::DestroySwapchain()
{
    for (S_Image& image : m_BackBuffers) vkDestroyImageView(m_Device, image.view, nullptr);
    for (VkSemaphore semaphore : m_Rendered) vkDestroySemaphore(m_Device, semaphore, nullptr);
    m_BackBuffers.clear(); m_Rendered.clear();
    if (m_Swapchain) vkDestroySwapchainKHR(m_Device, m_Swapchain, nullptr);
    m_Swapchain = VK_NULL_HANDLE;
}

void C_Core::Present(VkImage image, VkExtent2D extent, bool vsync, bool linear)
{
    RECT client = {};
    if (!m_Surface || !GetClientRect(m_Window, &client) || !client.right || !client.bottom) return; // minimised
    // Creating a swapchain can send messages to the window, so its own thread
    // does that, with the recorder idle.
    if (!m_Swapchain || m_Rebuild || m_Vsync != vsync || m_Linear != linear)
    {
        m_Recorder.Drain();
        if (!CreateSwapchain(vsync, linear)) return;
    }
    m_Recorder.Record([this, image, extent, vsync, linear](VkCommandBuffer commands)
    {
        if (m_Rebuild) return; // the next Present makes a new one
        S_Image* target = AcquireBackBuffer(vsync, linear);
        if (!target) return;
        Transition(commands, *target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageBlit region = {}; region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.srcOffsets[1] = {int32_t(extent.width), int32_t(extent.height), 1}; region.dstOffsets[1] = {int32_t(target->extent.width), int32_t(target->extent.height), 1};
        const bool same = extent.width == target->extent.width && extent.height == target->extent.height;
        vkCmdBlitImage(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, same ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
    });
}

S_Image* C_Core::AcquireBackBuffer(bool vsync, bool linear)
{
    if (!m_Surface || !m_Current) return nullptr;
    if (m_BackBuffer != UINT32_MAX) return &m_BackBuffers[m_BackBuffer];
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        if ((!m_Swapchain || m_Rebuild || m_Vsync != vsync || m_Linear != linear) && !CreateSwapchain(vsync, linear)) return nullptr;
        const VkResult result = vkAcquireNextImageKHR(m_Device, m_Swapchain, UINT64_MAX, m_Current->acquired, VK_NULL_HANDLE, &m_BackBuffer);
        if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR)
        {
            m_Rebuild = result == VK_SUBOPTIMAL_KHR;
            m_BackBuffers[m_BackBuffer].layout = VK_IMAGE_LAYOUT_UNDEFINED;
            return &m_BackBuffers[m_BackBuffer];
        }
        m_BackBuffer = UINT32_MAX;
        if (result != VK_ERROR_OUT_OF_DATE_KHR) { Fail("vkAcquireNextImageKHR", result); return nullptr; }
        m_Rebuild = true;
        if (m_Recorder.Running()) return nullptr;
    }
    return nullptr;
}

S_Slice C_Core::Upload(VkDeviceSize bytes, VkDeviceSize alignment)
{
    S_Frame& frame = m_Frames[m_Index];
    frame.uploadUsed = (frame.uploadUsed + alignment - 1) / alignment * alignment;
    while (frame.uploadBlock < frame.uploads.size() && frame.uploadUsed + bytes > frame.uploads[frame.uploadBlock].size)
    { ++frame.uploadBlock; frame.uploadUsed = 0; }
    if (frame.uploadBlock == frame.uploads.size())
    {
        S_Buffer block;
        if (!CreateBuffer(std::max(bytes, UploadBlockBytes), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
            (m_RayTracing ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR : 0), true, block)) return {};
        frame.uploads.push_back(block);
    }
    S_Buffer& block = frame.uploads[frame.uploadBlock];
    const S_Slice slice = {block.buffer, frame.uploadUsed, static_cast<char*>(block.mapped) + frame.uploadUsed};
    frame.uploadUsed += bytes;
    return slice;
}

VkDescriptorSet C_Core::AllocateSet(VkDescriptorSetLayout layout)
{
    S_Frame& frame = *m_Current;
    for (;;)
    {
        const bool fresh = frame.setPool == frame.sets.size();
        if (fresh)
        {
            const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 8192}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 64}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 16384}, {VK_DESCRIPTOR_TYPE_SAMPLER, 16384}};
            VkDescriptorPoolCreateInfo info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            info.maxSets = 4096; info.poolSizeCount = 4; info.pPoolSizes = sizes;
            VkDescriptorPool pool;
            const VkResult result = vkCreateDescriptorPool(m_Device, &info, nullptr, &pool);
            if (result != VK_SUCCESS) { Fail("vkCreateDescriptorPool", result); return VK_NULL_HANDLE; }
            frame.sets.push_back(pool);
        }
        VkDescriptorSetAllocateInfo info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        info.descriptorPool = frame.sets[frame.setPool]; info.descriptorSetCount = 1; info.pSetLayouts = &layout;
        VkDescriptorSet set = VK_NULL_HANDLE;
        const VkResult result = vkAllocateDescriptorSets(m_Device, &info, &set);
        if (result == VK_SUCCESS) return set;
        if (fresh) { Fail("vkAllocateDescriptorSets", result); return VK_NULL_HANDLE; }
        ++frame.setPool;
    }
}

bool C_Core::CreateBuffer(VkDeviceSize bytes, VkBufferUsageFlags usage, bool hostVisible, S_Buffer& buffer)
{
    VkBufferCreateInfo info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; info.size = bytes; info.usage = usage;
    VmaAllocationCreateInfo memory = {}; memory.usage = VMA_MEMORY_USAGE_AUTO;
    if (hostVisible) memory.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | ((usage & VK_BUFFER_USAGE_TRANSFER_DST_BIT) ?
        VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    if (hostVisible) memory.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VmaAllocationInfo allocated = {};
    const VkResult result = vmaCreateBuffer(m_Allocator, &info, &memory, &buffer.buffer, &buffer.memory, &allocated);
    if (result != VK_SUCCESS) return Fail("vmaCreateBuffer", result);
    buffer.mapped = allocated.pMappedData; buffer.size = bytes;
    return true;
}

VkPipeline C_Core::CreateComputePipeline(const uint32_t* code, size_t bytes, VkPipelineLayout layout)
{
    VkShaderModuleCreateInfo source = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; source.codeSize = bytes; source.pCode = code;
    VkShaderModule shader = VK_NULL_HANDLE; VkPipeline pipeline = VK_NULL_HANDLE;
    VkResult result = vkCreateShaderModule(m_Device, &source, nullptr, &shader);
    if (result != VK_SUCCESS) { Fail("vkCreateShaderModule", result); return VK_NULL_HANDLE; }
    VkComputePipelineCreateInfo info = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; info.layout = layout;
    info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}; info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; info.stage.module = shader; info.stage.pName = "main";
    result = vkCreateComputePipelines(m_Device, m_PipelineCache, 1, &info, nullptr, &pipeline);
    vkDestroyShaderModule(m_Device, shader, nullptr);
    if (result != VK_SUCCESS) { Fail("vkCreateComputePipelines", result); return VK_NULL_HANDLE; }
    return pipeline;
}

bool C_Core::CreateImage(VkExtent2D extent, VkFormat format, VkImageUsageFlags usage, S_Image& image)
{
    VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; info.imageType = VK_IMAGE_TYPE_2D; info.format = format;
    info.extent = {extent.width, extent.height, 1}; info.mipLevels = info.arrayLayers = 1; info.samples = VK_SAMPLE_COUNT_1_BIT; info.usage = usage;
    VmaAllocationCreateInfo memory = {}; memory.usage = VMA_MEMORY_USAGE_AUTO;
    VkResult result = vmaCreateImage(m_Allocator, &info, &memory, &image.image, &image.memory, nullptr);
    if (result != VK_SUCCESS) return Fail("vmaCreateImage", result);
    image.format = format; image.extent = extent; image.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageViewCreateInfo view = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = image.image; view.viewType = VK_IMAGE_VIEW_TYPE_2D; view.format = format; view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    result = vkCreateImageView(m_Device, &view, nullptr, &image.view);
    return result == VK_SUCCESS || Fail("vkCreateImageView", result);
}

void C_Core::Destroy(S_Buffer& buffer)
{
    const S_Buffer old = buffer; buffer = S_Buffer();
    if (old.buffer) Release([=] { vmaDestroyBuffer(m_Allocator, old.buffer, old.memory); });
}

void C_Core::Destroy(S_Image& image)
{
    const S_Image old = image; image = S_Image();
    if (old.image) Release([=] { vkDestroyImageView(m_Device, old.view, nullptr); vmaDestroyImage(m_Allocator, old.image, old.memory); });
}

void C_Core::Transition(VkCommandBuffer commands, S_Image& image, VkImageLayout layout)
{
    if (image.layout == layout) return;
    VkImageMemoryBarrier2 barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    barrier.srcStageMask = barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT; barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    barrier.oldLayout = image.layout; barrier.newLayout = layout; barrier.image = image.image;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    VkDependencyInfo info = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO}; info.imageMemoryBarrierCount = 1; info.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &info);
    image.layout = layout;
}

void C_Core::Shutdown()
{
    m_Recorder.Stop();
    if (m_Device)
    {
        vkDeviceWaitIdle(m_Device);
        for (auto& release : m_Releases) release.second();
        m_Releases.clear(); m_Setup.clear();
        for (S_Frame& frame : m_Frames)
        {
            for (S_Buffer& block : frame.uploads) vmaDestroyBuffer(m_Allocator, block.buffer, block.memory);
            for (VkDescriptorPool pool : frame.sets) vkDestroyDescriptorPool(m_Device, pool, nullptr);
            vkDestroyQueryPool(m_Device, frame.timestamps, nullptr);
            vkDestroySemaphore(m_Device, frame.acquired, nullptr);
            vkDestroyCommandPool(m_Device, frame.pool, nullptr);
            frame = S_Frame();
        }
        DestroySwapchain();
        vkDestroySemaphore(m_Device, m_Timeline, nullptr);
        vkDestroyPipelineCache(m_Device, m_PipelineCache, nullptr);
        if (m_Allocator) vmaDestroyAllocator(m_Allocator);
        vkDestroyDevice(m_Device, nullptr);
        m_Device = VK_NULL_HANDLE; m_Allocator = nullptr;
    }
    if (m_Instance)
    {
        if (m_Surface) vkDestroySurfaceKHR(m_Instance, m_Surface, nullptr);
        if (m_Messenger) vkDestroyDebugUtilsMessengerEXT(m_Instance, m_Messenger, nullptr);
        vkDestroyInstance(m_Instance, nullptr);
        m_Instance = VK_NULL_HANDLE; m_Surface = VK_NULL_HANDLE; m_Messenger = VK_NULL_HANDLE;
    }
}

} }
