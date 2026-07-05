#include <cstdint>
#include <optional>
#include <gtest/gtest.h>

#include <femto/order.hpp>
#include <femto/order_book.hpp>
#include <femto/order_pool.hpp>
#include <femto/price_level.hpp>

using namespace femto;

namespace {
constexpr std::size_t POOL_SIZE = 1024;

struct Fixture {
    OrderPool pool{POOL_SIZE};
    OrderBook book{pool};
};
}  // namespace

TEST(OrderBook, EmptyBookHasNoBestPrices) {
    Fixture f;
    EXPECT_FALSE(f.book.best_bid_price().has_value());
    EXPECT_FALSE(f.book.best_ask_price().has_value());
    EXPECT_FALSE(f.book.spread_ticks().has_value());
    EXPECT_EQ(f.book.bid_level_count(),   0u);
    EXPECT_EQ(f.book.ask_level_count(),   0u);
    EXPECT_EQ(f.book.total_order_count(), 0u);
}

TEST(OrderBook, AddSingleBidUpdatesBest) {
    Fixture f;
    Order* o = f.book.add_limit_order(1, Side::BUY, 10025, 100, 1000);
    ASSERT_NE(o, nullptr);
    EXPECT_EQ(f.book.best_bid_price().value(), 10025u);
    EXPECT_FALSE(f.book.best_ask_price().has_value());
    EXPECT_EQ(f.book.bid_level_count(),   1u);
    EXPECT_EQ(f.book.total_order_count(), 1u);
    EXPECT_EQ(f.book.depth_at(Side::BUY, 10025), 100u);
}

TEST(OrderBook, AddSingleAskUpdatesBest) {
    Fixture f;
    Order* o = f.book.add_limit_order(1, Side::SELL, 10050, 200, 1000);
    ASSERT_NE(o, nullptr);
    EXPECT_EQ(f.book.best_ask_price().value(), 10050u);
    EXPECT_FALSE(f.book.best_bid_price().has_value());
    EXPECT_EQ(f.book.ask_level_count(), 1u);
    EXPECT_EQ(f.book.depth_at(Side::SELL, 10050), 200u);
}

TEST(OrderBook, BidsSortedHighestFirst) {
    Fixture f;
    f.book.add_limit_order(1, Side::BUY, 10000, 10, 1000);
    f.book.add_limit_order(2, Side::BUY, 10025, 10, 1001);
    f.book.add_limit_order(3, Side::BUY,  9975, 10, 1002);
    EXPECT_EQ(f.book.best_bid_price().value(), 10025u);
    EXPECT_EQ(f.book.bid_level_count(), 3u);
}

TEST(OrderBook, AsksSortedLowestFirst) {
    Fixture f;
    f.book.add_limit_order(1, Side::SELL, 10050, 10, 1000);
    f.book.add_limit_order(2, Side::SELL, 10025, 10, 1001);
    f.book.add_limit_order(3, Side::SELL, 10075, 10, 1002);
    EXPECT_EQ(f.book.best_ask_price().value(), 10025u);
    EXPECT_EQ(f.book.ask_level_count(), 3u);
}

TEST(OrderBook, AddManyOrdersSamePriceOneLevel) {
    Fixture f;
    f.book.add_limit_order(1, Side::BUY, 10000, 10, 1000);
    f.book.add_limit_order(2, Side::BUY, 10000, 20, 1001);
    f.book.add_limit_order(3, Side::BUY, 10000, 30, 1002);
    EXPECT_EQ(f.book.bid_level_count(),   1u);
    EXPECT_EQ(f.book.total_order_count(), 3u);
    EXPECT_EQ(f.book.depth_at(Side::BUY, 10000), 60u);
    const PriceLevel* lvl = f.book.best_bid_level();
    ASSERT_NE(lvl, nullptr);
    EXPECT_EQ(lvl->head()->order_id, 1u);
    EXPECT_EQ(lvl->tail()->order_id, 3u);
}

TEST(OrderBook, DepthAtMissingPriceReturnsZero) {
    Fixture f;
    f.book.add_limit_order(1, Side::BUY, 10000, 10, 1000);
    EXPECT_EQ(f.book.depth_at(Side::BUY,  9999),  0u);
    EXPECT_EQ(f.book.depth_at(Side::SELL, 10000), 0u);
}

TEST(OrderBook, SpreadIsAskMinusBid) {
    Fixture f;
    f.book.add_limit_order(1, Side::BUY,   9975, 10, 1000);
    f.book.add_limit_order(2, Side::SELL, 10025, 10, 1001);
    EXPECT_EQ(f.book.spread_ticks().value(), 50u);
}

TEST(OrderBook, SpreadNulloptWhenOneSideEmpty) {
    Fixture f;
    f.book.add_limit_order(1, Side::BUY, 10000, 10, 1000);
    EXPECT_FALSE(f.book.spread_ticks().has_value());
}

TEST(OrderBook, CancelRemovesOrderAndUpdatesIndex) {
    Fixture f;
    f.book.add_limit_order(1, Side::BUY, 10000, 10, 1000);
    EXPECT_TRUE(f.book.cancel(1));
    EXPECT_EQ(f.book.total_order_count(), 0u);
    EXPECT_EQ(f.book.find_order(1), nullptr);
    EXPECT_FALSE(f.book.best_bid_price().has_value());
}

TEST(OrderBook, CancelKeepsLevelWhenOthersRemain) {
    Fixture f;
    f.book.add_limit_order(1, Side::BUY, 10000, 10, 1000);
    f.book.add_limit_order(2, Side::BUY, 10000, 20, 1001);
    EXPECT_TRUE(f.book.cancel(1));
    EXPECT_EQ(f.book.bid_level_count(), 1u);
    EXPECT_EQ(f.book.depth_at(Side::BUY, 10000), 20u);
    EXPECT_EQ(f.book.total_order_count(), 1u);
}

TEST(OrderBook, CancelDestroysEmptyLevelAndPromotesBest) {
    Fixture f;
    f.book.add_limit_order(1, Side::BUY, 10025, 10, 1000);
    f.book.add_limit_order(2, Side::BUY, 10000, 20, 1001);
    EXPECT_TRUE(f.book.cancel(1));
    EXPECT_EQ(f.book.bid_level_count(), 1u);
    EXPECT_EQ(f.book.best_bid_price().value(), 10000u);
}

TEST(OrderBook, CancelUnknownReturnsFalse) {
    Fixture f;
    EXPECT_FALSE(f.book.cancel(999));
    f.book.add_limit_order(1, Side::BUY, 10000, 10, 1000);
    EXPECT_FALSE(f.book.cancel(2));
}

TEST(OrderBook, PoolReleasedOnCancel) {
    Fixture f;
    const std::size_t before = f.pool.free_count();
    f.book.add_limit_order(1, Side::BUY, 10000, 10, 1000);
    EXPECT_EQ(f.pool.free_count(), before - 1);
    f.book.cancel(1);
    EXPECT_EQ(f.pool.free_count(), before);
}

TEST(OrderBook, ModifyDecreaseSucceedsAndKeepsPosition) {
    Fixture f;
    f.book.add_limit_order(1, Side::BUY, 10000, 100, 1000);
    EXPECT_EQ(f.book.depth_at(Side::BUY, 10000), 100u);
    EXPECT_TRUE(f.book.modify_qty(1, 60));
    EXPECT_EQ(f.book.depth_at(Side::BUY, 10000), 60u);
    // Order stayed put -- still head of the level.
    EXPECT_EQ(f.book.best_bid_level()->head()->order_id, 1u);
}

TEST(OrderBook, ModifyIncreaseRejected) {
    Fixture f;
    f.book.add_limit_order(1, Side::BUY, 10000, 100, 1000);
    EXPECT_FALSE(f.book.modify_qty(1, 200));
    EXPECT_EQ(f.book.depth_at(Side::BUY, 10000), 100u);
}

TEST(OrderBook, ModifyBelowFilledRejected) {
    Fixture f;
    Order* o = f.book.add_limit_order(1, Side::BUY, 10000, 100, 1000);
    o->filled_qty = 40;  // simulate a partial fill from the matcher
    EXPECT_FALSE(f.book.modify_qty(1, 30));
    EXPECT_FALSE(f.book.modify_qty(1, 40));
}

TEST(OrderBook, ModifyUnknownReturnsFalse) {
    Fixture f;
    EXPECT_FALSE(f.book.modify_qty(999, 50));
}

TEST(OrderBook, FullMixedScenario) {
    Fixture f;
    // Build a realistic small book.
    f.book.add_limit_order(1, Side::BUY,   9975, 10, 1000);
    f.book.add_limit_order(2, Side::BUY,  10000, 20, 1001);
    f.book.add_limit_order(3, Side::BUY,  10000, 30, 1002);
    f.book.add_limit_order(4, Side::SELL, 10025, 15, 1003);
    f.book.add_limit_order(5, Side::SELL, 10025, 25, 1004);
    f.book.add_limit_order(6, Side::SELL, 10050, 40, 1005);

    EXPECT_EQ(f.book.best_bid_price().value(), 10000u);
    EXPECT_EQ(f.book.best_ask_price().value(), 10025u);
    EXPECT_EQ(f.book.spread_ticks().value(),   25u);
    EXPECT_EQ(f.book.depth_at(Side::BUY,  10000), 50u);
    EXPECT_EQ(f.book.depth_at(Side::SELL, 10025), 40u);
    EXPECT_EQ(f.book.total_order_count(), 6u);

    // Cancel one order at 10025; level survives with order 5.
    EXPECT_TRUE(f.book.cancel(4));
    EXPECT_EQ(f.book.depth_at(Side::SELL, 10025), 25u);
    EXPECT_EQ(f.book.best_ask_price().value(),   10025u);

    // Cancel the last order at 10025; level dies, best ask promotes.
    EXPECT_TRUE(f.book.cancel(5));
    EXPECT_EQ(f.book.best_ask_price().value(), 10050u);
    EXPECT_EQ(f.book.ask_level_count(), 1u);
    EXPECT_EQ(f.book.total_order_count(), 4u);
}
