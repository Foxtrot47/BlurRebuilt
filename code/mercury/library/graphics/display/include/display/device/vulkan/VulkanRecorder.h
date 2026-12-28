#ifndef DISPLAY_DEVICE_VULKAN_RECORDER_H
#define DISPLAY_DEVICE_VULKAN_RECORDER_H

// [Blur2PC][Vulkan] Hands Vulkan calls from the thread that renders to a thread
// that makes them. About a quarter of the render thread's time went into the
// driver; AMD's D3D11 driver moves that work off the thread by itself.
#include <volk.h>
#include <atomic>
#include <cstring>
#include <memory>
#include <new>
#include <thread>
#include <type_traits>

namespace Display { namespace Vulkan {

// A ring of callables with one writer and one reader, run in order. Without
// Start() a callable runs at once on the caller. Writers must not overlap.
class C_Recorder
{
public:
    ~C_Recorder() { Stop(); }
    void Start();
    void Stop();  // runs what is left first
    bool Running() const { return m_Running; }
    void Drain(); // returns once everything recorded so far has run

    // call(VkCommandBuffer) is copied, so it may refer to nothing that can
    // change or go away before it runs.
    template<class T> void Record(const T& call)
    {
        static_assert(std::is_trivially_copyable<T>::value && std::is_trivially_destructible<T>::value, "capture plain values only");
        if (!m_Running) { call(commands); return; }
        S_Header* header = Reserve(sizeof(T));
        header->run = [](void* data, size_t, VkCommandBuffer target) { (*std::launder(static_cast<T*>(data)))(target); };
        new (header + 1) T(call);
        Commit(header);
    }
    // call(VkCommandBuffer, const void*) also gets a copy of the bytes.
    template<class T> void Record(const T& call, const void* bytes, size_t count)
    {
        static_assert(std::is_trivially_copyable<T>::value && std::is_trivially_destructible<T>::value && alignof(T) <= 16, "capture plain values only");
        if (!m_Running) { call(commands, bytes); return; }
        const size_t start = (sizeof(T) + 15) & ~size_t(15);
        S_Header* header = Reserve(start + count);
        header->run = [](void* data, size_t, VkCommandBuffer target) { (*std::launder(static_cast<T*>(data)))(target, static_cast<const char*>(data) + ((sizeof(T) + 15) & ~size_t(15))); };
        new (header + 1) T(call);
        memcpy(reinterpret_cast<char*>(header + 1) + start, bytes, count);
        Commit(header);
    }
    void Publish(); // lets the reader see what was recorded; also happens every few kilobytes

    enum : size_t { MostBytes = 64 * 1024 };
    VkCommandBuffer commands = VK_NULL_HANDLE; // the reader's

private:
    struct alignas(16) S_Header { void (*run)(void* data, size_t bytes, VkCommandBuffer commands); size_t bytes; }; // bytes includes the header
    enum : size_t { Capacity = 4 * 1024 * 1024, PublishBytes = 4096 };
    S_Header* Reserve(size_t bytes);
    void Commit(S_Header* header)
    {
        m_Next += header->bytes;
        if (m_Next - m_Published >= PublishBytes) Publish();
    }
    void Loop();

    std::unique_ptr<S_Header[]> m_Ring; std::thread m_Thread; bool m_Running = false;
    uint64_t m_Next = 0, m_Published = 0; // the writer's positions; positions only grow
    alignas(64) std::atomic<uint64_t> m_Written{0};
    alignas(64) std::atomic<uint64_t> m_Read{0};
    alignas(64) std::atomic<uint32_t> m_Asleep{0}; std::atomic<bool> m_Stop{false};
};

} }

#endif
