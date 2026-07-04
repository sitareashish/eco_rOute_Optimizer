#include <cstdint>
#include <unordered_set>
#include <vector>
#include <gtest/gtest.h>
#include <femto/order_pool.hpp>

using namespace femto;

TEST(OrderPool, StartsFull) {
    OrderPool pool(100);
    EXPECT_EQ(pool.capacity(),   100u);
    EXPECT_EQ(pool.free_count(), 100u);
    EXPECT_EQ(pool.in_use(),       0u);
}

TEST(OrderPool, AcquireDecrementsFreeCount) {
    OrderPool pool(10);
    Order* o = pool.acquire();
    ASSERT_NE(o, nullptr);
    EXPECT_EQ(pool.free_count(), 9u);
    EXPECT_EQ(pool.in_use(),     1u);
}

TEST(OrderPool, ReleaseRestoresFreeCount) {
    OrderPool pool(10);
    Order* o = pool.acquire();
    pool.release(o);
    EXPECT_EQ(pool.free_count(), 10u);
    EXPECT_EQ(pool.in_use(),      0u);
}

TEST(OrderPool, AcquiredOrdersAreCacheLineAligned) {
    OrderPool pool(1000);
    for (int i = 0; i < 100; ++i) {
        Order* o = pool.acquire();
        ASSERT_NE(o, nullptr);
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(o) % 64u, 0u)
            << "Slot at iteration " << i << " is not cache-line aligned";
    }
}

TEST(OrderPool, ExhaustionReturnsNullptr) {
    OrderPool pool(3);
    ASSERT_NE(pool.acquire(), nullptr);
    ASSERT_NE(pool.acquire(), nullptr);
    ASSERT_NE(pool.acquire(), nullptr);
    EXPECT_EQ(pool.acquire(), nullptr);
    EXPECT_EQ(pool.free_count(), 0u);
    EXPECT_EQ(pool.in_use(),     3u);
}

TEST(OrderPool, AllAcquiredPointersAreUnique) {
    OrderPool pool(100);
    std::unordered_set<Order*> seen;
    for (int i = 0; i < 100; ++i) {
        Order* o = pool.acquire();
        ASSERT_NE(o, nullptr);
        auto [_, inserted] = seen.insert(o);
        EXPECT_TRUE(inserted) << "Duplicate pointer at iteration " << i;
    }
}

TEST(OrderPool, ReleasedSlotIsReusedLifo) {
    OrderPool pool(2);
    Order* a = pool.acquire();
    Order* b = pool.acquire();
    EXPECT_EQ(pool.acquire(), nullptr);  // exhausted

    pool.release(a);
    Order* c = pool.acquire();
    EXPECT_EQ(c, a) << "Free-list must return the most recently released slot (LIFO)";

    pool.release(b);
    pool.release(c);
    EXPECT_EQ(pool.free_count(), 2u);
}

TEST(OrderPool, AcquiredSlotIsZeroed) {
    OrderPool pool(1);
    Order* o = pool.acquire();
    ASSERT_NE(o, nullptr);
    EXPECT_EQ(o->order_id,     0u);
    EXPECT_EQ(o->price_ticks,  0u);
    EXPECT_EQ(o->qty,          0u);
    EXPECT_EQ(o->filled_qty,   0u);
    EXPECT_EQ(o->next,         nullptr);
    EXPECT_EQ(o->prev,         nullptr);
    EXPECT_EQ(o->parent_level, nullptr);
}

TEST(OrderPool, ExhaustFullyReleaseReacquire) {
    OrderPool pool(50);
    std::vector<Order*> acquired;
    for (std::size_t i = 0; i < pool.capacity(); ++i) {
        acquired.push_back(pool.acquire());
    }
    EXPECT_EQ(pool.free_count(), 0u);
    for (Order* o : acquired) pool.release(o);
    EXPECT_EQ(pool.free_count(), 50u);
    EXPECT_NE(pool.acquire(), nullptr);
}
