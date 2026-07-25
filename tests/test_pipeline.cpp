#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <femto/pipeline.hpp>

using namespace femto;

namespace {
// Single-threaded oracle: run the same stream through one engine.
std::vector<TradeReport> reference_tape(const std::vector<OrderEvent>& stream) {
    OrderPool      pool{1u << 16};
    OrderBook      book{pool};
    MatchingEngine engine{book};
    std::vector<TradeReport> tape;
    for (const auto& ev : stream) {
        if (ev.kind == OrderEvent::Kind::New) {
            engine.clear_trades();
            engine.submit(ev.id, ev.side, ev.price_ticks, ev.qty, ev.seq,
                          ev.type);
            for (const auto& t : engine.trades())
                tape.push_back({t.aggressor_id, t.resting_id, t.price_ticks,
                                ev.ts_submit, t.qty, t.aggressor_side});
        } else {
            book.cancel(ev.id);
        }
    }
    return tape;
}
}  // namespace

TEST(Pipeline, MessagesAreTriviallyCopyable) {
    EXPECT_TRUE(std::is_trivially_copyable_v<OrderEvent>);
    EXPECT_TRUE(std::is_trivially_copyable_v<TradeReport>);
}

TEST(Pipeline, MatcherStageProducesFill) {
    auto out = std::make_unique<ExecQueue>();
    OrderPool      pool{1u << 12};
    OrderBook      book{pool};
    MatchingEngine engine{book};

    OrderEvent sell{};
    sell.kind = OrderEvent::Kind::New; sell.id = 1; sell.side = Side::SELL;
    sell.type = OrderType::LIMIT; sell.price_ticks = 10000; sell.qty = 10;
    sell.seq = 1;
    OrderEvent buy = sell;
    buy.id = 2; buy.side = Side::BUY; buy.seq = 2;

    matcher_process(sell, book, engine, *out);
    matcher_process(buy,  book, engine, *out);

    TradeReport r;
    ASSERT_TRUE(out->try_pop(r));
    EXPECT_EQ(r.aggressor_id, 2u);
    EXPECT_EQ(r.resting_id, 1u);
    EXPECT_EQ(r.price_ticks, 10000u);
    EXPECT_EQ(r.qty, 10u);
    EXPECT_FALSE(out->try_pop(r));        // exactly one fill
}

TEST(Pipeline, CancelRemovesResting) {
    auto out = std::make_unique<ExecQueue>();
    OrderPool      pool{1u << 12};
    OrderBook      book{pool};
    MatchingEngine engine{book};

    OrderEvent sell{};
    sell.kind = OrderEvent::Kind::New; sell.id = 1; sell.side = Side::SELL;
    sell.type = OrderType::LIMIT; sell.price_ticks = 10000; sell.qty = 10;
    sell.seq = 1;
    OrderEvent cancel{};
    cancel.kind = OrderEvent::Kind::Cancel; cancel.id = 1;
    OrderEvent buy = sell;
    buy.id = 2; buy.side = Side::BUY; buy.seq = 2;

    matcher_process(sell,   book, engine, *out);
    matcher_process(cancel, book, engine, *out);
    matcher_process(buy,    book, engine, *out);

    TradeReport r;
    EXPECT_FALSE(out->try_pop(r));        // resting was cancelled: no fill
}

// The big one: threaded 3-stage pipeline must match the single-thread engine.
TEST(Pipeline, EndToEndMatchesReference) {
    const auto stream = make_stream(20000, 7);

    auto in  = std::make_unique<OrderQueue>();
    auto out = std::make_unique<ExecQueue>();
    OrderPool      pool{1u << 18};
    OrderBook      book{pool};
    MatchingEngine engine{book};

    std::atomic<bool> rx_done{false}, mt_done{false};
    std::vector<TradeReport>    sink;
    std::vector<std::uint64_t> lat;

    std::thread rx(run_receiver, std::ref(*in), std::cref(stream),
                   std::ref(rx_done), -1);
    std::thread mt(run_matcher, std::ref(*in), std::ref(*out), std::ref(book),
                   std::ref(engine), std::ref(rx_done), std::ref(mt_done), -1);
    std::thread lg(run_logger, std::ref(*out), std::ref(mt_done),
                   std::ref(sink), std::ref(lat), -1);
    rx.join(); mt.join(); lg.join();

    const auto ref = reference_tape(stream);
    ASSERT_EQ(sink.size(), ref.size());
    for (std::size_t k = 0; k < ref.size(); ++k) {
        EXPECT_EQ(sink[k].aggressor_id, ref[k].aggressor_id) << "k=" << k;
        EXPECT_EQ(sink[k].resting_id,   ref[k].resting_id)   << "k=" << k;
        EXPECT_EQ(sink[k].price_ticks,  ref[k].price_ticks)  << "k=" << k;
        EXPECT_EQ(sink[k].qty,          ref[k].qty)          << "k=" << k;
        EXPECT_EQ(sink[k].aggressor_side == Side::BUY,
                  ref[k].aggressor_side == Side::BUY)        << "k=" << k;
    }
}
