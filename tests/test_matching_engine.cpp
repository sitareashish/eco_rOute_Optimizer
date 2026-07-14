#include <cstdint>
#include <gtest/gtest.h>

#include <femto/matching_engine.hpp>
#include <femto/order.hpp>
#include <femto/order_book.hpp>
#include <femto/order_pool.hpp>

using namespace femto;

namespace {
constexpr std::size_t POOL_SIZE = 1024;

struct Fixture {
    OrderPool     pool{POOL_SIZE};
    OrderBook     book{pool};
    MatchingEngine engine{book};
};
}  // namespace

TEST(MatchingEngine, EmptyBookRestsAggressor) {
    Fixture f;
    auto r = f.engine.submit(1, Side::BUY, 10000, 100, 1000);
    EXPECT_EQ(r.trade_count, 0u);
    EXPECT_EQ(r.filled_qty,  0u);
    EXPECT_TRUE(r.rested);
    EXPECT_EQ(f.book.best_bid_price().value(), 10000u);
    EXPECT_EQ(f.book.total_order_count(), 1u);
}

TEST(MatchingEngine, NoCrossRestsBelowAsk) {
    Fixture f;
    f.engine.submit(1, Side::SELL, 10050, 50, 1000);   // resting ask
    auto r = f.engine.submit(2, Side::BUY, 10000, 50, 1001);
    EXPECT_EQ(r.trade_count, 0u);
    EXPECT_TRUE(r.rested);
    EXPECT_EQ(f.book.spread_ticks().value(), 50u);
    EXPECT_EQ(f.book.total_order_count(), 2u);
}

TEST(MatchingEngine, FullCrossExactQty) {
    Fixture f;
    f.engine.submit(1, Side::SELL, 10050, 100, 1000);
    auto r = f.engine.submit(2, Side::BUY, 10050, 100, 1001);
    EXPECT_EQ(r.trade_count, 1u);
    EXPECT_EQ(r.filled_qty,  100u);
    EXPECT_FALSE(r.rested);
    EXPECT_EQ(f.book.total_order_count(), 0u);            // book empty
    ASSERT_EQ(f.engine.trades().size(), 1u);
    EXPECT_EQ(f.engine.trades()[0].price_ticks, 10050u);
    EXPECT_EQ(f.engine.trades()[0].qty,         100u);
}

TEST(MatchingEngine, BuyGetsPriceImprovement) {
    Fixture f;
    f.engine.submit(1, Side::SELL, 10050, 100, 1000);
    auto r = f.engine.submit(2, Side::BUY, 10060, 100, 1001);  // willing to pay more
    EXPECT_EQ(r.trade_count, 1u);
    ASSERT_EQ(f.engine.trades().size(), 1u);
    EXPECT_EQ(f.engine.trades()[0].price_ticks, 10050u);      // resting price!
}

TEST(MatchingEngine, SellGetsPriceImprovement) {
    Fixture f;
    f.engine.submit(1, Side::BUY, 10000, 100, 1000);
    auto r = f.engine.submit(2, Side::SELL, 9990, 60, 1001);  // willing to sell lower
    EXPECT_EQ(r.trade_count, 1u);
    ASSERT_EQ(f.engine.trades().size(), 1u);
    EXPECT_EQ(f.engine.trades()[0].price_ticks, 10000u);     // resting price!
    EXPECT_EQ(f.book.depth_at(Side::BUY, 10000), 40u);       // maker keeps 40
}

TEST(MatchingEngine, AggressorPartialFillRests) {
    Fixture f;
    f.engine.submit(1, Side::SELL, 10050, 50, 1000);
    auto r = f.engine.submit(2, Side::BUY, 10050, 100, 1001);
    EXPECT_EQ(r.trade_count, 1u);
    EXPECT_EQ(r.filled_qty,  50u);
    EXPECT_TRUE(r.rested);
    EXPECT_EQ(f.book.best_bid_price().value(), 10050u);      // residual rests
    EXPECT_EQ(f.book.depth_at(Side::BUY, 10050), 50u);
    EXPECT_FALSE(f.book.best_ask_price().has_value());       // ask consumed
}

TEST(MatchingEngine, RestingPartialFillStays) {
    Fixture f;
    f.engine.submit(1, Side::SELL, 10050, 100, 1000);
    auto r = f.engine.submit(2, Side::BUY, 10050, 40, 1001);
    EXPECT_EQ(r.trade_count, 1u);
    EXPECT_FALSE(r.rested);
    EXPECT_EQ(f.book.depth_at(Side::SELL, 10050), 60u);      // maker keeps 60
    EXPECT_EQ(f.book.total_order_count(), 1u);
}

TEST(MatchingEngine, SweepsMultipleAskLevels) {
    Fixture f;
    f.engine.submit(1, Side::SELL, 10050, 30, 1000);
    f.engine.submit(2, Side::SELL, 10055, 30, 1001);
    auto r = f.engine.submit(3, Side::BUY, 10060, 50, 1002);
    EXPECT_EQ(r.trade_count, 2u);
    EXPECT_EQ(r.filled_qty,  50u);
    EXPECT_FALSE(r.rested);
    ASSERT_EQ(f.engine.trades().size(), 2u);
    EXPECT_EQ(f.engine.trades()[0].price_ticks, 10050u);
    EXPECT_EQ(f.engine.trades()[0].qty,         30u);
    EXPECT_EQ(f.engine.trades()[1].price_ticks, 10055u);
    EXPECT_EQ(f.engine.trades()[1].qty,         20u);
    EXPECT_EQ(f.book.best_ask_price().value(),  10055u);
    EXPECT_EQ(f.book.depth_at(Side::SELL, 10055), 10u);
}

TEST(MatchingEngine, SweepsMultipleBidLevels) {
    Fixture f;
    f.engine.submit(1, Side::BUY, 10000, 30, 1000);
    f.engine.submit(2, Side::BUY,  9995, 30, 1001);
    auto r = f.engine.submit(3, Side::SELL, 9990, 50, 1002);
    EXPECT_EQ(r.trade_count, 2u);
    ASSERT_EQ(f.engine.trades().size(), 2u);
    EXPECT_EQ(f.engine.trades()[0].price_ticks, 10000u);    // best bid first
    EXPECT_EQ(f.engine.trades()[1].price_ticks, 9995u);
    EXPECT_EQ(f.book.best_bid_price().value(),  9995u);
    EXPECT_EQ(f.book.depth_at(Side::BUY, 9995), 10u);
}

TEST(MatchingEngine, FifoWithinLevelOldestFirst) {
    Fixture f;
    f.engine.submit(1, Side::SELL, 10050, 20, 1000);   // older
    f.engine.submit(2, Side::SELL, 10050, 20, 1001);   // newer
    auto r = f.engine.submit(3, Side::BUY, 10050, 20, 1002);
    EXPECT_EQ(r.trade_count, 1u);
    ASSERT_EQ(f.engine.trades().size(), 1u);
    EXPECT_EQ(f.engine.trades()[0].resting_id, 1u);         // oldest filled
    EXPECT_EQ(f.book.find_order(1), nullptr);
    ASSERT_NE(f.book.best_ask_level(), nullptr);
    EXPECT_EQ(f.book.best_ask_level()->head()->order_id, 2u);
    EXPECT_EQ(f.book.depth_at(Side::SELL, 10050), 20u);
}

TEST(MatchingEngine, MarketBuyFillsBestAsk) {
    Fixture f;
    f.engine.submit(1, Side::SELL, 10050, 100, 1000);
    auto r = f.engine.submit(2, Side::BUY, 0, 40, 1001, OrderType::MARKET);
    EXPECT_EQ(r.trade_count, 1u);
    ASSERT_EQ(f.engine.trades().size(), 1u);
    EXPECT_EQ(f.engine.trades()[0].price_ticks, 10050u);    // trades at market
    EXPECT_EQ(f.book.depth_at(Side::SELL, 10050), 60u);
}

TEST(MatchingEngine, MarketNoLiquidityDiscarded) {
    Fixture f;
    auto r = f.engine.submit(1, Side::BUY, 0, 40, 1000, OrderType::MARKET);
    EXPECT_EQ(r.trade_count, 0u);
    EXPECT_FALSE(r.rested);
    EXPECT_EQ(f.book.total_order_count(), 0u);
}

TEST(MatchingEngine, MarketPartialDiscardsRemainder) {
    Fixture f;
    f.engine.submit(1, Side::SELL, 10050, 30, 1000);
    auto r = f.engine.submit(2, Side::BUY, 0, 50, 1001, OrderType::MARKET);
    EXPECT_EQ(r.trade_count, 1u);
    EXPECT_EQ(r.filled_qty,  30u);
    EXPECT_FALSE(r.rested);                                  // remainder discarded
    EXPECT_EQ(f.book.total_order_count(), 0u);
}

TEST(MatchingEngine, TradeRecordedAtRestingPrice) {
    Fixture f;
    f.engine.submit(1, Side::BUY, 10000, 100, 1000);
    f.engine.submit(2, Side::SELL, 9980, 100, 1001);
    ASSERT_EQ(f.engine.trades().size(), 1u);
    const Trade& t = f.engine.trades()[0];
    EXPECT_EQ(t.aggressor_id,   2u);
    EXPECT_EQ(t.resting_id,     1u);
    EXPECT_EQ(t.price_ticks,    10000u);
    EXPECT_EQ(t.aggressor_side, Side::SELL);
}

TEST(MatchingEngine, PoolReleasedAfterFullFill) {
    Fixture f;
    const std::size_t before = f.pool.free_count();
    f.engine.submit(1, Side::SELL, 10050, 100, 1000);       // acquires 1
    EXPECT_EQ(f.pool.in_use(), 1u);
    f.engine.submit(2, Side::BUY, 10050, 100, 1001);        // full cross
    EXPECT_EQ(f.pool.free_count(), before);                 // slot released
    EXPECT_EQ(f.pool.in_use(), 0u);
}

TEST(MatchingEngine, PoolConsumedWhenResidualRests) {
    Fixture f;
    f.engine.submit(1, Side::SELL, 10050, 50, 1000);        // in_use = 1
    f.engine.submit(2, Side::BUY, 10050, 100, 1001);        // fills 50, rests 50
    EXPECT_EQ(f.pool.in_use(), 1u);                          // only residual held
}

TEST(MatchingEngine, TradeLogAccumulatesAndClears) {
    Fixture f;
    f.engine.submit(1, Side::SELL, 10050, 10, 1000);
    f.engine.submit(2, Side::SELL, 10055, 10, 1001);
    f.engine.submit(3, Side::BUY, 10060, 20, 1002);         // 2 trades
    EXPECT_EQ(f.engine.trades().size(), 2u);
    f.engine.clear_trades();
    EXPECT_TRUE(f.engine.trades().empty());
}

TEST(MatchingEngine, FullMixedScenario) {
    Fixture f;
    // Build a small resting book.
    f.engine.submit(1, Side::BUY,   9975, 10, 1000);
    f.engine.submit(2, Side::BUY,  10000, 20, 1001);
    f.engine.submit(3, Side::SELL, 10025, 15, 1002);
    f.engine.submit(4, Side::SELL, 10050, 40, 1003);
    EXPECT_EQ(f.book.best_bid_price().value(), 10000u);
    EXPECT_EQ(f.book.best_ask_price().value(), 10025u);

    // Aggressive BUY sweeps 10025 fully and rests the remainder at 10030.
    auto r = f.engine.submit(5, Side::BUY, 10030, 35, 1004);
    EXPECT_EQ(r.trade_count, 1u);
    EXPECT_EQ(r.filled_qty,  15u);
    EXPECT_TRUE(r.rested);
    EXPECT_EQ(f.book.best_ask_price().value(), 10050u);      // 10025 emptied
    EXPECT_EQ(f.book.best_bid_price().value(), 10030u);      // residual is new best bid
    EXPECT_EQ(f.book.depth_at(Side::BUY, 10030), 20u);
    EXPECT_EQ(f.book.spread_ticks().value(),   20u);
}
