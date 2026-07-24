#include <cstdint>

#include <gtest/gtest.h>

#include <femto/histogram.hpp>

using namespace femto;

TEST(Histogram, EmptyIsZero) {
    LatencyHistogram h{1000, 1};
    EXPECT_EQ(h.count(), 0u);
    EXPECT_EQ(h.percentile(50.0), 0u);
}

TEST(Histogram, KnownDistributionPercentiles) {
    LatencyHistogram h{1000, 1};
    for (std::uint64_t v = 0; v < 1000; ++v) h.record(v);
    EXPECT_EQ(h.count(), 1000u);
    EXPECT_EQ(h.percentile(50.0), 500u);
    EXPECT_EQ(h.percentile(99.0), 990u);
}

TEST(Histogram, OverflowClampsButTracksMax) {
    LatencyHistogram h{100, 1};
    h.record(500);                     // beyond max_ns -> last bucket
    EXPECT_EQ(h.count(), 1u);
    EXPECT_EQ(h.max(), 500u);
}

TEST(Histogram, PercentilesAreOrdered) {
    LatencyHistogram h{100000, 16};
    for (int i = 0; i < 10000; ++i)
        h.record(static_cast<std::uint64_t>((i % 1000) * 10));
    const auto p50   = h.percentile(50.0);
    const auto p99   = h.percentile(99.0);
    const auto p9999 = h.percentile(99.99);
    EXPECT_LE(p50, p99);
    EXPECT_LE(p99, p9999);
}
