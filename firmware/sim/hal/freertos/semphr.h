#pragma once
#include "FreeRTOS.h"
#include <mutex>

struct SimMutex { std::mutex m; };
typedef SimMutex* SemaphoreHandle_t;

inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new SimMutex(); }
inline BaseType_t xSemaphoreTake(SemaphoreHandle_t h, TickType_t) {
    if (h) h->m.lock();
    return pdTRUE;
}
inline BaseType_t xSemaphoreGive(SemaphoreHandle_t h) {
    if (h) h->m.unlock();
    return pdTRUE;
}
