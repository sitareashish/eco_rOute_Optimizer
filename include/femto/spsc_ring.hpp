#pragma once

#include <array>
#include <atomic>
#include <cstddef>

namespace femto {

// Single-producer / single-consumer bounded lock-free ring buffer.
//
// Contract: exactly ONE thread calls try_push (the producer) and exactly ONE
// other thread calls try_pop (the consumer). Any other usage is undefined.
//
// Correctness rests on a single acquire/release edge in each direction:
//   * producer writes a slot, then RELEASE-stores head_;
//     consumer ACQUIRE-loads head_, so the slot write is visible before read.
//   * consumer frees a slot, then RELEASE-stores tail_;
//     producer ACQUIRE-loads tail_, so it never overwrites an unread slot.
//
// cached_head_ / cached_tail_ hold a stale view of the other thread's counter
// so the common path never touches the remote (cross-core) cache line.
template <typename T, std::size_t N>
class SpscRing {
    static_assert(N >= 2, "SpscRing needs at least 2 slots");
    static_assert((N & (N - 1)) == 0, "N must be a power of two");

    static constexpr std::size_t MASK      = N - 1;
    static constexpr std::size_t CACHELINE = 64;

public:
    SpscRing()                           = default;
    SpscRing(const SpscRing&)            = delete;
    SpscRing& operator=(const SpscRing&) = delete;

    // ---- producer side only ----
    bool try_push(const T& value) noexcept {
        const std::size_t head = head_.load(std::memory_order_relaxed);
        if (head - cached_tail_ >= N) {                     // maybe full
            cached_tail_ = tail_.load(std::memory_order_acquire);
            if (head - cached_tail_ >= N) return false;     // really full
        }
        slots_[head & MASK] = value;
        head_.store(head + 1, std::memory_order_release);   // publish slot
        return true;
    }

    // ---- consumer side only ----
    bool try_pop(T& out) noexcept {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);
        if (tail == cached_head_) {                         // maybe empty
            cached_head_ = head_.load(std::memory_order_acquire);
            if (tail == cached_head_) return false;         // really empty
        }
        out = slots_[tail & MASK];
        tail_.store(tail + 1, std::memory_order_release);   // free the slot
        return true;
    }

    // ---- observers (exact only when quiescent) ----
    std::size_t size() const noexcept {
        const std::size_t h = head_.load(std::memory_order_acquire);
        const std::size_t t = tail_.load(std::memory_order_acquire);
        return h - t;
    }
    bool empty() const noexcept { return size() == 0; }
    bool full()  const noexcept { return size() == N; }
    static constexpr std::size_t capacity() noexcept { return N; }

private:
    alignas(CACHELINE) std::atomic<std::size_t> head_{0};   // producer writes
    alignas(CACHELINE) std::atomic<std::size_t> tail_{0};   // consumer writes
    alignas(CACHELINE) std::size_t              cached_head_{0};  // consumer-local
    alignas(CACHELINE) std::size_t              cached_tail_{0};  // producer-local
    alignas(CACHELINE) std::array<T, N>         slots_{};
};

}  // namespace femto
