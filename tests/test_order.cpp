#include <cstdint>
#include <gtest/gtest.h>
#include <femto/order.hpp>

using namespace femto;

TEST(Order, SizeIsOneCacheLine) {
    EXPECT_EQ(sizeof(Order), 64u);
}

TEST(Order, AlignmentIsCacheLine) {
    EXPECT_EQ(alignof(Order), 64u);
}

TEST(Order, RemainingQtyBasic) {
    Order o{};
    o.qty        = 100;
    o.filled_qty = 30;
    EXPECT_EQ(o.remaining_qty(), 70u);
    EXPECT_FALSE(o.is_filled());
}

TEST(Order, IsFilledWhenComplete) {
    Order o{};
    o.qty        = 50;
    o.filled_qty = 50;
    EXPECT_EQ(o.remaining_qty(), 0u);
    EXPECT_TRUE(o.is_filled());
}

TEST(Order, SideOpposite) {
    EXPECT_EQ(opposite(Side::BUY),  Side::SELL);
    EXPECT_EQ(opposite(Side::SELL), Side::BUY);
}

TEST(Order, StackAllocatedIsAligned) {
    Order o{};
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(&o) % 64u, 0u);
}
