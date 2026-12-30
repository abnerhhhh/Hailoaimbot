#pragma once
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <chrono>
#include <stdexcept>
namespace hv {
// Bounded handoff. A producer never waits for a slow display or consumer.
template<class T> class LatestQueue {
    mutable std::mutex mutex_; std::condition_variable ready_;
    std::deque<T> queue_; const std::size_t capacity_; bool closed_{};
    std::size_t dropped_{};
public:
    explicit LatestQueue(std::size_t capacity=1):capacity_(capacity) {
        if (!capacity) throw std::invalid_argument("Queue capacity must be positive");
    }
    bool push(T value) {
        std::lock_guard lock(mutex_);
        if (closed_) return false;
        if (queue_.size()==capacity_) { queue_.pop_front(); ++dropped_; }
        queue_.push_back(std::move(value)); ready_.notify_one(); return true;
    }
    std::optional<T> pop(std::chrono::milliseconds timeout=std::chrono::milliseconds(100)) {
        std::unique_lock lock(mutex_);
        ready_.wait_for(lock,timeout,[&]{return closed_ || !queue_.empty();});
        if (queue_.empty()) return {};
        T item=std::move(queue_.front()); queue_.pop_front(); return item;
    }
    void close() { std::lock_guard lock(mutex_); closed_=true; ready_.notify_all(); }
    bool finished() const { std::lock_guard lock(mutex_); return closed_ && queue_.empty(); }
    std::size_t dropped() const { std::lock_guard lock(mutex_); return dropped_; }
};
}
