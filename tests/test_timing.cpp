#include <cstdint>

#include <gtest/gtest.h>

#include <femto/timing.hpp>

using namespace femto;

TEST(Timing, CyclesAreMonotonic) {
    const std::uint64_t a = read_cycles();
    const std::uint64_t b = read_cycles();
    EXPECT_GE(b, a);
}

TEST(Timing, CalibrationIsPositive) {
    EXPECT_GT(calibrate_cycles_per_ns(), 0.0);
}

TEST(Timing, CyclesToNsRoundTrip) {
    TscClock clk{2.0};                 // 2 cycles per ns
    EXPECT_EQ(clk.to_ns(2000), 1000u);
}
