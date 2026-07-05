#include <cstdint>
#include <gtest/gtest.h>
#include <femto/order.hpp>
#include <femto/price_level.hpp>

using namespace femto;

// Small helper: build a stack-allocated Order ready to be pushed.
static Order makeOrder(std::uint64_t id, std::uint32_t qty) {
    Order o{};
    o.order_id     = id;
    o.qty          = qty;
    o.filled_qty   = 0;
    o.parent_level = nullptr;
    return o;
}

TEST(PriceLevel, StartsEmpty) {
    PriceLevel lvl(10025);
    EXPECT_TRUE(lvl.empty());
    EXPECT_EQ(lvl.head(),         nullptr);
    EXPECT_EQ(lvl.tail(),         nullptr);
    EXPECT_EQ(lvl.order_count(),  0u);
    EXPECT_EQ(lvl.total_qty(),    0u);
    EXPECT_EQ(lvl.price_ticks(),  10025u);
}

TEST(PriceLevel, PushBackSingle) {
    PriceLevel lvl(10025);
    Order o = makeOrder(1, 100);
    lvl.push_back(&o);
    EXPECT_FALSE(lvl.empty());
    EXPECT_EQ(lvl.order_count(), 1u);
    EXPECT_EQ(lvl.total_qty(),   100u);
    EXPECT_EQ(lvl.head(),        &o);
    EXPECT_EQ(lvl.tail(),        &o);
    EXPECT_EQ(o.parent_level,    &lvl);
    EXPECT_EQ(o.prev,            nullptr);
    EXPECT_EQ(o.next,            nullptr);
}

TEST(PriceLevel, PushBackMaintainsFifoOrder) {
    PriceLevel lvl(10025);
    Order a = makeOrder(1, 10);
    Order b = makeOrder(2, 20);
    Order c = makeOrder(3, 30);
    lvl.push_back(&a);
    lvl.push_back(&b);
    lvl.push_back(&c);
    EXPECT_EQ(lvl.order_count(), 3u);
    EXPECT_EQ(lvl.total_qty(),   60u);
    EXPECT_EQ(lvl.head(),        &a);
    EXPECT_EQ(lvl.tail(),        &c);
    // Forward walk
    EXPECT_EQ(a.next, &b);
    EXPECT_EQ(b.next, &c);
    EXPECT_EQ(c.next, nullptr);
    // Backward walk
    EXPECT_EQ(c.prev, &b);
    EXPECT_EQ(b.prev, &a);
    EXPECT_EQ(a.prev, nullptr);
}

TEST(PriceLevel, PushBackSetsParentLevelOnEveryOrder) {
    PriceLevel lvl(10025);
    Order a = makeOrder(1, 10);
    Order b = makeOrder(2, 20);
    lvl.push_back(&a);
    lvl.push_back(&b);
    EXPECT_EQ(a.parent_level, &lvl);
    EXPECT_EQ(b.parent_level, &lvl);
}

TEST(PriceLevel, RemoveFromMiddle) {
    PriceLevel lvl(10025);
    Order a = makeOrder(1, 10);
    Order b = makeOrder(2, 20);
    Order c = makeOrder(3, 30);
    lvl.push_back(&a);
    lvl.push_back(&b);
    lvl.push_back(&c);
    lvl.remove(&b);
    EXPECT_EQ(lvl.order_count(), 2u);
    EXPECT_EQ(lvl.total_qty(),   40u);
    EXPECT_EQ(lvl.head(), &a);
    EXPECT_EQ(lvl.tail(), &c);
    EXPECT_EQ(a.next, &c);
    EXPECT_EQ(c.prev, &a);
    // Removed order was fully detached
    EXPECT_EQ(b.parent_level, nullptr);
    EXPECT_EQ(b.prev, nullptr);
    EXPECT_EQ(b.next, nullptr);
}

TEST(PriceLevel, RemoveHead) {
    PriceLevel lvl(10025);
    Order a = makeOrder(1, 10);
    Order b = makeOrder(2, 20);
    lvl.push_back(&a);
    lvl.push_back(&b);
    lvl.remove(&a);
    EXPECT_EQ(lvl.order_count(), 1u);
    EXPECT_EQ(lvl.total_qty(),   20u);
    EXPECT_EQ(lvl.head(), &b);
    EXPECT_EQ(lvl.tail(), &b);
    EXPECT_EQ(b.prev, nullptr);
}

TEST(PriceLevel, RemoveTail) {
    PriceLevel lvl(10025);
    Order a = makeOrder(1, 10);
    Order b = makeOrder(2, 20);
    lvl.push_back(&a);
    lvl.push_back(&b);
    lvl.remove(&b);
    EXPECT_EQ(lvl.order_count(), 1u);
    EXPECT_EQ(lvl.total_qty(),   10u);
    EXPECT_EQ(lvl.head(), &a);
    EXPECT_EQ(lvl.tail(), &a);
    EXPECT_EQ(a.next, nullptr);
}

TEST(PriceLevel, RemoveOnlyOrderEmptiesLevel) {
    PriceLevel lvl(10025);
    Order a = makeOrder(1, 10);
    lvl.push_back(&a);
    lvl.remove(&a);
    EXPECT_TRUE(lvl.empty());
    EXPECT_EQ(lvl.head(), nullptr);
    EXPECT_EQ(lvl.tail(), nullptr);
    EXPECT_EQ(lvl.order_count(), 0u);
    EXPECT_EQ(lvl.total_qty(),   0u);
}

TEST(PriceLevel, TotalQtyReflectsRemainingNotOriginal) {
    PriceLevel lvl(10025);
    Order o = makeOrder(1, 100);
    o.filled_qty = 30;   // already partially filled before entering the book
    lvl.push_back(&o);
    EXPECT_EQ(lvl.total_qty(), 70u);
}

TEST(PriceLevel, NotifyFillReducesTotalQty) {
    PriceLevel lvl(10025);
    Order a = makeOrder(1, 100);
    Order b = makeOrder(2, 50);
    lvl.push_back(&a);
    lvl.push_back(&b);
    EXPECT_EQ(lvl.total_qty(), 150u);
    lvl.notify_fill(40);
    EXPECT_EQ(lvl.total_qty(), 110u);
}

TEST(PriceLevel, RemoveThenReinsertLosesTimePriority) {
    PriceLevel lvl(10025);
    Order a = makeOrder(1, 10);
    Order b = makeOrder(2, 20);
    lvl.push_back(&a);
    lvl.push_back(&b);
    lvl.remove(&a);
    lvl.push_back(&a);   // re-enters at the BACK -- loses time priority
    EXPECT_EQ(lvl.head(),      &b);
    EXPECT_EQ(lvl.tail(),      &a);
    EXPECT_EQ(lvl.order_count(), 2u);
    EXPECT_EQ(lvl.total_qty(),   30u);
}

TEST(PriceLevel, OrderStaysOneCacheLine) {
    // The whole point of intrusive: no wrapper allocation.
    // Order size must remain 64 bytes even now that PriceLevel uses it.
    static_assert(sizeof(Order) == 64,
                  "Order must remain one cache line after PriceLevel usage");
    EXPECT_EQ(sizeof(Order), 64u);
}
