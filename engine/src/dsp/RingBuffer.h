// Lock-free single-producer / single-consumer ring buffer of interleaved stereo float frames.
// The producer (capture thread) only calls write(); the consumer (render thread) only calls
// read()/skip()/available(). No locks, no allocation after prepare().
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <vector>

namespace vgr {

class StereoRingBuffer {
public:
    static constexpr int kChannels = 2;

    // Capacity is rounded up to a power of two. Allocates; not real-time safe.
    void prepare(size_t minFrames)
    {
        size_t cap = 1;
        while (cap < minFrames) cap <<= 1;
        capacity_ = cap;
        mask_ = cap - 1;
        data_.assign(cap * kChannels, 0.0f);
        head_.store(0, std::memory_order_relaxed);
        tail_.store(0, std::memory_order_relaxed);
    }

    size_t capacity() const { return capacity_; }

    // Consumer-side view of how many frames can be read.
    size_t available() const
    {
        return head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_relaxed);
    }

    // Producer: returns frames actually written (drops the remainder when full).
    size_t write(const float* frames, size_t count)
    {
        const size_t head = head_.load(std::memory_order_relaxed);
        const size_t tail = tail_.load(std::memory_order_acquire);
        const size_t space = capacity_ - (head - tail);
        const size_t n = std::min(count, space);
        copyIn(head, frames, n);
        head_.store(head + n, std::memory_order_release);
        return n;
    }

    // Consumer: returns frames actually read.
    size_t read(float* frames, size_t count)
    {
        const size_t tail = tail_.load(std::memory_order_relaxed);
        const size_t head = head_.load(std::memory_order_acquire);
        const size_t n = std::min(count, head - tail);
        copyOut(tail, frames, n);
        tail_.store(tail + n, std::memory_order_release);
        return n;
    }

    // Consumer: discard up to count frames (used to shed latency after a stall).
    size_t skip(size_t count)
    {
        const size_t tail = tail_.load(std::memory_order_relaxed);
        const size_t head = head_.load(std::memory_order_acquire);
        const size_t n = std::min(count, head - tail);
        tail_.store(tail + n, std::memory_order_release);
        return n;
    }

private:
    void copyIn(size_t pos, const float* src, size_t n)
    {
        const size_t start = pos & mask_;
        const size_t first = std::min(n, capacity_ - start);
        std::memcpy(&data_[start * kChannels], src, first * kChannels * sizeof(float));
        if (n > first)
            std::memcpy(&data_[0], src + first * kChannels, (n - first) * kChannels * sizeof(float));
    }

    void copyOut(size_t pos, float* dst, size_t n) const
    {
        const size_t start = pos & mask_;
        const size_t first = std::min(n, capacity_ - start);
        std::memcpy(dst, &data_[start * kChannels], first * kChannels * sizeof(float));
        if (n > first)
            std::memcpy(dst + first * kChannels, &data_[0], (n - first) * kChannels * sizeof(float));
    }

    std::vector<float> data_;
    size_t capacity_ = 0;
    size_t mask_ = 0;
    alignas(64) std::atomic<size_t> head_{0};
    alignas(64) std::atomic<size_t> tail_{0};
};

} // namespace vgr
