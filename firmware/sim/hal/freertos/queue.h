#pragma once
#include "FreeRTOS.h"
#include <deque>
#include <string.h>
#include <vector>

struct SimQueue {
    size_t item_size;
    size_t max_len;
    std::deque<std::vector<uint8_t>> q;
};
typedef SimQueue* QueueHandle_t;

inline QueueHandle_t xQueueCreate(size_t len, size_t item_size) {
    auto* sq = new SimQueue();
    sq->item_size = item_size;
    sq->max_len = len;
    return sq;
}
inline BaseType_t xQueueSend(QueueHandle_t h, const void* item, TickType_t) {
    if (!h || h->q.size() >= h->max_len) return pdFALSE;
    std::vector<uint8_t> buf(h->item_size);
    memcpy(buf.data(), item, h->item_size);
    h->q.push_back(std::move(buf));
    return pdTRUE;
}
inline BaseType_t xQueueReceive(QueueHandle_t h, void* out, TickType_t) {
    if (!h || h->q.empty()) return pdFALSE;
    memcpy(out, h->q.front().data(), h->item_size);
    h->q.pop_front();
    return pdTRUE;
}
inline BaseType_t xQueuePeek(QueueHandle_t h, void* out, TickType_t) {
    if (!h || h->q.empty()) return pdFALSE;
    memcpy(out, h->q.front().data(), h->item_size);
    return pdTRUE;
}
