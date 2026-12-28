// [Blur2PC][Vulkan] See VulkanRecorder.h.
#include "Display/Device/Vulkan/VulkanRecorder.h"
#include <windows.h>

namespace Display { namespace Vulkan {

void C_Recorder::Start()
{
    if (m_Running) return;
    m_Ring.reset(new S_Header[Capacity / sizeof(S_Header)]);
    m_Next = m_Published = 0; m_Written = 0; m_Read = 0; m_Stop = false; m_Running = true;
    m_Thread = std::thread([this] { Loop(); });
}

void C_Recorder::Stop()
{
    if (!m_Running) return;
    Drain();
    m_Stop = true;
    m_Asleep.store(0); WakeByAddressSingle(&m_Asleep);
    m_Thread.join();
    m_Running = false;
}

void C_Recorder::Drain()
{
    if (!m_Running) return;
    Publish();
    for (unsigned spins = 0; m_Read.load(std::memory_order_acquire) != m_Next; ++spins) if (spins < 2000) YieldProcessor(); else SwitchToThread();
}

C_Recorder::S_Header* C_Recorder::Reserve(size_t bytes)
{
    bytes = (bytes + sizeof(S_Header) + 15) & ~size_t(15);
    const size_t at = size_t(m_Next % Capacity), skip = at + bytes > Capacity ? Capacity - at : 0; // a callable never wraps
    if (m_Next + skip + bytes - m_Read.load(std::memory_order_acquire) > Capacity)
    {
        Publish();
        for (unsigned spins = 0; m_Next + skip + bytes - m_Read.load(std::memory_order_acquire) > Capacity; ++spins) if (spins < 2000) YieldProcessor(); else SwitchToThread();
    }
    char* const ring = reinterpret_cast<char*>(m_Ring.get());
    if (skip) { S_Header* filler = reinterpret_cast<S_Header*>(ring + at); filler->run = nullptr; filler->bytes = skip; m_Next += skip; }
    S_Header* header = reinterpret_cast<S_Header*>(ring + m_Next % Capacity);
    header->bytes = bytes;
    return header;
}

void C_Recorder::Publish()
{
    if (!m_Running || m_Next == m_Published) return;
    m_Published = m_Next;
    m_Written.store(m_Next); // sequentially consistent with the check below and the reader's in Loop
    if (m_Asleep.load() && m_Asleep.exchange(0)) WakeByAddressSingle(&m_Asleep);
}

void C_Recorder::Loop()
{
    char* const ring = reinterpret_cast<char*>(m_Ring.get());
    uint64_t at = 0;
    for (;;)
    {
        uint64_t end = m_Written.load(std::memory_order_acquire);
        for (unsigned spins = 0; end == at && spins < 1000; ++spins) { YieldProcessor(); end = m_Written.load(std::memory_order_acquire); }
        if (end == at)
        {
            m_Asleep.store(1);
            if (m_Written.load() == at && !m_Stop.load()) { uint32_t asleep = 1; WaitOnAddress(&m_Asleep, &asleep, sizeof(asleep), INFINITE); }
            m_Asleep.store(0);
            if (m_Stop.load() && m_Written.load() == at) return;
            continue;
        }
        while (at != end)
        {
            S_Header* header = reinterpret_cast<S_Header*>(ring + at % Capacity);
            if (header->run) header->run(header + 1, header->bytes, commands);
            at += header->bytes;
            m_Read.store(at, std::memory_order_release);
        }
    }
}

} }
