#ifndef DISPLAY_DEVICE_VULKAN_CORE_H
#define DISPLAY_DEVICE_VULKAN_CORE_H

// [Blur2PC][Vulkan] Device, queues, memory, frames and presentation. The layer
// that serves the engine's D3D11 calls and the native ray tracing passes both
// build on this; neither goes through the other.
#include <volk.h>
#include <vk_mem_alloc.h>
#include "Display/Device/Vulkan/VulkanRecorder.h"
#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

namespace Display { namespace Vulkan {

// Diagnostics go to stderr, or to the game's log once it has set one.
void SetLog(void (*log)(const char* text));
void Log(const char* format, ...);

struct S_Buffer { VkBuffer buffer = VK_NULL_HANDLE; VmaAllocation memory = nullptr; void* mapped = nullptr; VkDeviceSize size = 0; };
struct S_Image
{
    VkImage image = VK_NULL_HANDLE; VmaAllocation memory = nullptr; VkImageView view = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED; VkExtent2D extent = {}; VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
};
struct S_Slice { VkBuffer buffer; VkDeviceSize offset; void* data; };

class C_Core
{
public:
    enum { FramesInFlight = 2 };
    ~C_Core() { Shutdown(); }

    // window may be null for offscreen use.
    bool Initialise(HWND window, bool validation);
    void Shutdown();

    bool RayTracing() const { return m_RayTracing; }
    const char* Name() const { return m_Properties.deviceName; }
    const char* Error() const { return m_Error; }
    unsigned ValidationErrors() const { return m_ValidationErrors; }
    const VkPhysicalDeviceLimits& Limits() const { return m_Properties.limits; }
    VkDevice Device() const { return m_Device; }
    VkPhysicalDevice Physical() const { return m_Physical; }
    VkQueue ComputeQueue() const { return m_Compute; }
    uint32_t ComputeFamily() const { return m_ComputeFamily; }
    VkPipelineCache PipelineCache() const { return m_PipelineCache; }
    void RestorePipelineCache(const void* data, size_t bytes); // before the first pipeline

    // After Start, recording, submitting and presenting happen on the recorder's
    // thread, and only Record may touch the frame's commands.
    C_Recorder& Recorder() { return m_Recorder; }

    // Waits for the oldest frame, recycles its memory and starts recording.
    VkCommandBuffer BeginFrame();
    bool EndFrame(); // submits, and presents if a swapchain image was acquired
    // Copies an image, which is in the transfer source layout, to the window.
    void Present(VkImage image, VkExtent2D extent, bool vsync, bool linear);
    // Null when the window has no drawable area, such as while minimised.
    // linear: a float image in scRGB, for HDR displays.
    S_Image* AcquireBackBuffer(bool vsync, bool linear = false);
    bool SupportsLinearOutput() const;
    // Any thread: record work that runs before this frame's own commands.
    void Enqueue(std::function<void(VkCommandBuffer)> work);
    // Any thread: run once no submitted or recording frame can use the object.
    void Release(std::function<void()> release);
    uint64_t RecordingValue() const { return m_Submitted + 1; }
    bool Completed(uint64_t value) const;
    bool Wait(uint64_t value);
    VmaAllocator Allocator() const { return m_Allocator; }
    VkCommandBuffer Commands() const { return m_Recording ? m_Frames[m_Index].commands : VK_NULL_HANDLE; }
    void WaitIdle() { m_Recorder.Drain(); if (m_Device) vkDeviceWaitIdle(m_Device); }

    // Per-frame memory: a pointer bump, recycled when the GPU has finished with it.
    S_Slice Upload(VkDeviceSize bytes, VkDeviceSize alignment = 256);
    VkDescriptorSet StageSets[2] = {}; // recorder thread: the sets last bound per stage
    VkDescriptorSet AllocateSet(VkDescriptorSetLayout layout); // recorder thread

    bool CreateBuffer(VkDeviceSize bytes, VkBufferUsageFlags usage, bool hostVisible, S_Buffer& buffer);
    VkPipeline CreateComputePipeline(const uint32_t* code, size_t bytes, VkPipelineLayout layout); // null on failure
    bool CreateImage(VkExtent2D extent, VkFormat format, VkImageUsageFlags usage, S_Image& image);
    void Destroy(S_Buffer& buffer); // deferred until no frame in flight can use it
    void Destroy(S_Image& image);
    static void Transition(VkCommandBuffer commands, S_Image& image, VkImageLayout layout);
    double LastGpuMilliseconds() const { return m_GpuMilliseconds; }

private:
    struct S_Frame
    {
        VkCommandPool pool = VK_NULL_HANDLE; VkCommandBuffer commands = VK_NULL_HANDLE, setup = VK_NULL_HANDLE;
        VkSemaphore acquired = VK_NULL_HANDLE; VkQueryPool timestamps = VK_NULL_HANDLE;
        uint64_t value = 0;
        std::vector<S_Buffer> uploads; size_t uploadBlock = 0; VkDeviceSize uploadUsed = 0;
        std::vector<VkDescriptorPool> sets; size_t setPool = 0;
    };
    void Submit(S_Frame& frame, uint64_t value, std::vector<std::function<void(VkCommandBuffer)>>& setup);
    bool Fail(const char* what, VkResult result = VK_SUCCESS);
    bool CreateDevice();
    bool CreateSwapchain(bool vsync, bool linear);
    void DestroySwapchain();
    static VKAPI_ATTR VkBool32 VKAPI_CALL OnMessage(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT,
        const VkDebugUtilsMessengerCallbackDataEXT*, void*);

    VkInstance m_Instance = VK_NULL_HANDLE; VkDebugUtilsMessengerEXT m_Messenger = VK_NULL_HANDLE;
    VkPhysicalDevice m_Physical = VK_NULL_HANDLE; VkPhysicalDeviceProperties m_Properties = {};
    VkDevice m_Device = VK_NULL_HANDLE; VmaAllocator m_Allocator = nullptr;
    VkQueue m_Graphics = VK_NULL_HANDLE, m_Compute = VK_NULL_HANDLE;
    uint32_t m_GraphicsFamily = 0, m_ComputeFamily = 0;
    VkPipelineCache m_PipelineCache = VK_NULL_HANDLE;
    VkSemaphore m_Timeline = VK_NULL_HANDLE; std::atomic<uint64_t> m_Submitted{0};
    std::mutex m_PendingLock; std::vector<std::function<void(VkCommandBuffer)>> m_Setup;
    std::deque<std::pair<uint64_t, std::function<void()>>> m_Releases;
    S_Frame m_Frames[FramesInFlight]; unsigned m_Index = 0; bool m_Recording = false;
    S_Frame* m_Current = nullptr; // the recorder thread's frame; the back buffer and swapchain below are its too

    HWND m_Window = nullptr; VkSurfaceKHR m_Surface = VK_NULL_HANDLE; VkSwapchainKHR m_Swapchain = VK_NULL_HANDLE;
    std::vector<S_Image> m_BackBuffers; std::vector<VkSemaphore> m_Rendered;
    uint32_t m_BackBuffer = UINT32_MAX; bool m_Vsync = true, m_Linear = false, m_ColourSpaces = false; std::atomic<bool> m_Rebuild{false};

    bool m_RayTracing = false; unsigned m_ValidationErrors = 0; double m_GpuMilliseconds = 0;
    char m_Error[512] = {};
    C_Recorder m_Recorder;
};

} }

#endif
