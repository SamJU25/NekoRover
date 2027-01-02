#pragma once
#include <atomic>
#include <stdint.h>
#include <type_traits>

// Lock-free Single-Writer, Multi-Reader SeqLock for zero-stall cross-core snapshots.
// Core 1 (60 FPS Eyes / 100 Hz Safety) NEVER blocks waiting on Core 0 (Wi-Fi/Camera).
template <typename T>
class SeqLock {
    static_assert(std::is_trivially_copyable<T>::value, "SeqLock<T> requires trivially copyable POD");

public:
    SeqLock() : seq_(0), data_{} {}
    explicit SeqLock(const T& init) : seq_(0), data_(init) {}

    void write(const T& value) {
        uint32_t s = seq_.load(std::memory_order_relaxed);
        seq_.store(s + 1, std::memory_order_release);
        std::atomic_thread_fence(std::memory_order_acq_rel);
        data_ = value;
        std::atomic_thread_fence(std::memory_order_release);
        seq_.store(s + 2, std::memory_order_release);
    }

    T read() const {
        T copy{};
        for (;;) {
            const uint32_t s1 = seq_.load(std::memory_order_acquire);
            if (s1 & 1u) {
                continue;  // Writer currently in progress: never compare against a stale s2
            }
            copy = data_;
            std::atomic_thread_fence(std::memory_order_acquire);
            const uint32_t s2 = seq_.load(std::memory_order_relaxed);
            if (s1 == s2) {
                return copy;
            }
        }
    }

private:
    std::atomic<uint32_t> seq_;
    T data_;
};
