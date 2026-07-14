#include <cstdint>
#include <thread>

#include <gtest/gtest.h>

#include <femto/spsc_ring.hpp>

using namespace femto;

TEST(SpscRing, PushThenPopIsFifo) {
    SpscRing<int, 8> r;
    for (int i = 0; i < 5; ++i) ASSERT_TRUE(r.try_push(i));
    int v = -1;
    for (int i = 0; i < 5; ++i) {
        ASSERT_TRUE(r.try_pop(v));
        EXPECT_EQ(v, i);                 // strict FIFO
    }
    EXPECT_TRUE(r.empty());
}

TEST(SpscRing, RejectsWhenFull) {
    SpscRing<int, 4> r;                  // capacity == 4
    EXPECT_TRUE(r.try_push(1));
    EXPECT_TRUE(r.try_push(2));
    EXPECT_TRUE(r.try_push(3));
    EXPECT_TRUE(r.try_push(4));
    EXPECT_TRUE(r.full());
    EXPECT_FALSE(r.try_push(5));         // full -> backpressure
}

TEST(SpscRing, RejectsWhenEmpty) {
    SpscRing<int, 4> r;
    int v = -1;
    EXPECT_FALSE(r.try_pop(v));
    EXPECT_EQ(v, -1);                    // out untouched on failure
}

TEST(SpscRing, WrapsAroundManyTimes) {
    SpscRing<int, 4> r;
    int v = 0;
    for (int i = 0; i < 1000; ++i) {     // exercises the mask wrap
        ASSERT_TRUE(r.try_push(i));
        ASSERT_TRUE(r.try_pop(v));
        EXPECT_EQ(v, i);
    }
    EXPECT_TRUE(r.empty());
}

TEST(SpscRing, SizeReflectsOccupancy) {
    SpscRing<int, 8> r;
    EXPECT_EQ(r.size(), 0u);
    r.try_push(10);
    r.try_push(20);
    EXPECT_EQ(r.size(), 2u);
    int v;
    r.try_pop(v);
    EXPECT_EQ(r.size(), 1u);
    EXPECT_EQ(r.capacity(), 8u);
}

// The real test: two threads, verified byte-for-byte AND under TSan.
TEST(SpscRing, SpscStressPreservesOrder) {
    constexpr std::size_t  CAP   = 1024;
    constexpr std::uint64_t COUNT = 2'000'000;
    SpscRing<std::uint64_t, CAP> ring;

    std::thread producer([&] {
        for (std::uint64_t i = 0; i < COUNT;) {
            if (ring.try_push(i)) ++i;   // spin on backpressure
        }
    });

    std::uint64_t expected = 0, v = 0;
    while (expected < COUNT) {
        if (ring.try_pop(v)) {
            ASSERT_EQ(v, expected);      // no gaps, no reorder, no dupes
            ++expected;
        }
    }
    producer.join();
    EXPECT_EQ(expected, COUNT);
}

// Tiny ring + huge volume => maximal full/empty churn; checksum must match.
TEST(SpscRing, SpscStressNoLossHighVolume) {
    constexpr std::uint32_t COUNT = 1'000'000;
    SpscRing<std::uint32_t, 16> ring;    // deliberately tiny

    std::thread producer([&] {
        for (std::uint32_t i = 0; i < COUNT;) {
            if (ring.try_push(i + 1)) ++i;
        }
    });

    std::uint64_t sum = 0;
    std::uint32_t got = 0, v = 0;
    while (got < COUNT) {
        if (ring.try_pop(v)) { sum += v; ++got; }
    }
    producer.join();

    const std::uint64_t expected =
        static_cast<std::uint64_t>(COUNT) * (COUNT + 1) / 2;
    EXPECT_EQ(sum, expected);            // every value delivered exactly once
}
