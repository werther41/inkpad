#pragma once
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
struct ShimQueue { std::mutex m; std::condition_variable cv; std::deque<std::string> q; size_t max, size; };
using QueueHandle_t = ShimQueue*;
inline QueueHandle_t xQueueCreate(size_t max, size_t size) { auto* q = new ShimQueue; q->max = max; q->size = size; return q; }
inline void vQueueDelete(QueueHandle_t q) { delete q; }
inline int xQueueSend(QueueHandle_t q, const void* p, int) {
    std::lock_guard l(q->m);
    if (q->q.size() >= q->max) return 0;
    q->q.emplace_back(static_cast<const char*>(p), q->size);
    q->cv.notify_one();
    return pdTRUE;
}
inline int xQueueReceive(QueueHandle_t q, void* p, int ms) {
    std::unique_lock l(q->m);
    if (!q->cv.wait_until(l, std::chrono::system_clock::now() + std::chrono::milliseconds(ms), [&] { return !q->q.empty(); })) return 0;
    memcpy(p, q->q.front().data(), q->size);
    q->q.pop_front();
    return pdTRUE;
}
