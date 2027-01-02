#pragma once
#include <atomic>
#include <stdint.h>
#include <string.h>
#include <type_traits>
#ifdef ESP_PLATFORM
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#endif

// Short-critical-section snapshot container for cross-core & same-core preemption-safe POD sharing.
// On ESP32-S3, portMUX critical sections (~1 us) prevent same-core priority-inversion deadlocks
// (e.g. Prio-6 SafetyMotor preempting Prio-5 BehaviorBrain mid-write) and eliminate C++ data races.
template <typename T>
class SeqLock {
    static_assert(std::is_trivially_copyable<T>::value, "SeqLock<T> requires trivially copyable POD");

public:
    SeqLock() : seq_(0), data_{} {}
    explicit SeqLock(const T& init) : seq_(0), data_(init) {}

    void write(const T& value) {
#ifdef ESP_PLATFORM
        portENTER_CRITICAL(&mux_);
        memcpy(&data_, &value, sizeof(T));
        portEXIT_CRITICAL(&mux_);
#else
        uint32_t s = seq_.load(std::memory_order_relaxed);
        seq_.store(s + 1, std::memory_order_release);
        std::atomic_thread_fence(std::memory_order_acq_rel);
        data_ = value;
        std::atomic_thread_fence(std::memory_order_release);
        seq_.store(s + 2, std::memory_order_release);
#endif
    }

    T read() const {
        T copy{};
#ifdef ESP_PLATFORM
        portENTER_CRITICAL(&mux_);
        memcpy(&copy, &data_, sizeof(T));
        portEXIT_CRITICAL(&mux_);
        return copy;
#else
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
#endif
    }

private:
#ifdef ESP_PLATFORM
    mutable portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
#endif
    std::atomic<uint32_t> seq_;
    T data_;
};
