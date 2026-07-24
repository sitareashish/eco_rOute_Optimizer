#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace femto {

// Fixed linear-bucket histogram. All storage is allocated in the ctor;
// record() never allocates, so it is safe on the hot path.
class LatencyHistogram {
public:
    explicit LatencyHistogram(std::uint64_t max_ns = 1'000'000,
                              std::uint64_t bucket_ns = 16)
        : bucket_ns_(bucket_ns ? bucket_ns : 1),
          buckets_(static_cast<std::size_t>(max_ns / (bucket_ns ? bucket_ns : 1)) + 1,
                   0) {}

    void record(std::uint64_t ns) noexcept {
        std::size_t idx = static_cast<std::size_t>(ns / bucket_ns_);
        if (idx >= buckets_.size()) idx = buckets_.size() - 1;  // clamp overflow
        ++buckets_[idx];
        ++count_;
        if (ns > max_seen_) max_seen_ = ns;
    }

    std::uint64_t percentile(double p) const noexcept {
        if (count_ == 0) return 0;
        const std::uint64_t target =
            static_cast<std::uint64_t>(p / 100.0 * static_cast<double>(count_));
        std::uint64_t cum = 0;
        for (std::size_t i = 0; i < buckets_.size(); ++i) {
            cum += buckets_[i];
            if (cum >= target)
                return static_cast<std::uint64_t>(i + 1) * bucket_ns_;
        }
        return max_seen_;
    }

    std::uint64_t count() const noexcept { return count_; }
    std::uint64_t max() const noexcept { return max_seen_; }

private:
    std::uint64_t              bucket_ns_;
    std::vector<std::uint64_t> buckets_;
    std::uint64_t              count_    = 0;
    std::uint64_t              max_seen_ = 0;
};

}  // namespace femto
