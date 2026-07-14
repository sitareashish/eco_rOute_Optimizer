#include <algorithm>
#include <cstdint>
#include <deque>
#include <map>
#include <random>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <femto/matching_engine.hpp>
#include <femto/order.hpp>
#include <femto/order_book.hpp>
#include <femto/order_pool.hpp>

using namespace femto;

namespace {
constexpr std::size_t POOL = 1u << 16;

struct RefResting { std::uint64_t id; std::uint32_t remaining; };

// Obviously-correct oracle: std::map keyed by price (best = begin/rbegin),
// std::deque per level for FIFO time priority. Slow, but transparently right.
class NaiveReference {
public:
    struct Tap {
        std::uint64_t agg, rest, price;
        std::uint32_t qty;
        Side          side;
    };
    std::map<std::uint64_t, std::deque<RefResting>>        bids;
    std::map<std::uint64_t, std::deque<RefResting>>        asks;
    std::map<std::uint64_t, std::pair<Side, std::uint64_t>> index;
    std::vector<Tap>                                       tape;

    void submit(std::uint64_t id, Side side, std::uint64_t price,
                std::uint32_t qty, OrderType type) {
        std::uint32_t rem = qty;
        auto& opp = (side == Side::BUY) ? asks : bids;
        while (rem > 0 && !opp.empty()) {
            // Best opposite level: lowest ask, or highest bid.
            auto it = (side == Side::BUY) ? opp.begin() : std::prev(opp.end());
            const std::uint64_t bp = it->first;
            if (type != OrderType::MARKET) {
                const bool cross =
                    (side == Side::BUY) ? (price >= bp) : (price <= bp);
                if (!cross) break;
            }
            auto&       dq   = it->second;
            RefResting& r    = dq.front();            // oldest at this price
            const std::uint32_t fill = std::min(rem, r.remaining);
            tape.push_back({id, r.id, bp, fill, side});
            rem        -= fill;
            r.remaining -= fill;
            if (r.remaining == 0) {
                index.erase(r.id);
                dq.pop_front();
                if (dq.empty()) opp.erase(it);
            }
        }
        if (rem > 0 && type == OrderType::LIMIT) {
            auto& own = (side == Side::BUY) ? bids : asks;
            own[price].push_back({id, rem});
            index[id] = {side, price};
        }
    }

    void cancel(std::uint64_t id) {
        auto it = index.find(id);
        if (it == index.end()) return;
        const Side          side  = it->second.first;
        const std::uint64_t price = it->second.second;
        auto&               book  = (side == Side::BUY) ? bids : asks;
        auto                lit   = book.find(price);
        if (lit != book.end()) {
            auto& dq = lit->second;
            for (auto d = dq.begin(); d != dq.end(); ++d) {
                if (d->id == id) { dq.erase(d); break; }
            }
            if (dq.empty()) book.erase(lit);
        }
        index.erase(it);
    }
};

void run_case(unsigned seed, int n_events) {
    std::mt19937_64 rng(seed);
    OrderPool       pool{POOL};
    OrderBook       book{pool};
    MatchingEngine  engine{book};
    NaiveReference  ref;

    std::vector<std::uint64_t> live;   // ids we've submitted (cancel targets)
    std::uint64_t next_id = 1, ts = 1;

    for (int i = 0; i < n_events; ++i) {
        if (!live.empty() && (rng() % 100) < 20) {
            const std::uint64_t cid = live[rng() % live.size()];
            book.cancel(cid);
            ref.cancel(cid);
        } else {
            const std::uint64_t id     = next_id++;
            const Side          side   = (rng() % 2) ? Side::BUY : Side::SELL;
            const bool          market = (rng() % 100) < 10;
            const OrderType     type   =
                market ? OrderType::MARKET : OrderType::LIMIT;
            const std::uint64_t price =
                market ? 0
                       : static_cast<std::uint64_t>(10000 + (int)(rng() % 41) - 20);
            const std::uint32_t qty = 1 + static_cast<std::uint32_t>(rng() % 50);
            engine.submit(id, side, price, qty, ts++, type);
            ref.submit(id, side, price, qty, type);
            live.push_back(id);
        }
    }

    const auto& eng = engine.trades();
    ASSERT_EQ(eng.size(), ref.tape.size()) << "seed=" << seed;
    for (std::size_t k = 0; k < eng.size(); ++k) {
        EXPECT_EQ(eng[k].aggressor_id, ref.tape[k].agg)
            << "seed=" << seed << " k=" << k;
        EXPECT_EQ(eng[k].resting_id, ref.tape[k].rest)
            << "seed=" << seed << " k=" << k;
        EXPECT_EQ(eng[k].price_ticks, ref.tape[k].price)
            << "seed=" << seed << " k=" << k;
        EXPECT_EQ(eng[k].qty, ref.tape[k].qty)
            << "seed=" << seed << " k=" << k;
        EXPECT_EQ(eng[k].aggressor_side == Side::BUY,
                  ref.tape[k].side == Side::BUY)
            << "seed=" << seed << " k=" << k;
    }
}
}  // namespace

TEST(DiffReference, Seed1)  { run_case(1, 3000); }
TEST(DiffReference, Seed2)  { run_case(2, 3000); }
TEST(DiffReference, Seed3)  { run_case(3, 3000); }
TEST(DiffReference, Seed7)  { run_case(7, 5000); }
TEST(DiffReference, Seed42) { run_case(42, 5000); }
