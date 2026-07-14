#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>

#include <femto/matching_engine.hpp>
#include <femto/order_book.hpp>
#include <femto/order_pool.hpp>

using namespace femto;

// Differential-test driver: one event per stdin line, one trade per stdout line.
//   N,<id>,<B|S>,<price>,<qty>,<ts>,<L|M>   -> submit
//   C,<id>                                   -> cancel
int main() {
    std::ios::sync_with_stdio(false);
    OrderPool      pool{1u << 20};
    OrderBook      book{pool};
    MatchingEngine engine{book};

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        std::stringstream ss(line);
        std::string       kind;
        std::getline(ss, kind, ',');

        if (kind == "C") {
            std::string ids;
            std::getline(ss, ids, ',');
            book.cancel(std::stoull(ids));
            continue;
        }

        std::string sid, sside, sprice, sqty, sts, stype;
        std::getline(ss, sid,   ',');
        std::getline(ss, sside, ',');
        std::getline(ss, sprice, ',');
        std::getline(ss, sqty,  ',');
        std::getline(ss, sts,   ',');
        std::getline(ss, stype, ',');

        const std::uint64_t id    = std::stoull(sid);
        const Side          side  = (sside == "B") ? Side::BUY : Side::SELL;
        const std::uint64_t price = std::stoull(sprice);
        const std::uint32_t qty   = static_cast<std::uint32_t>(std::stoul(sqty));
        const std::uint64_t ts    = std::stoull(sts);
        const OrderType     type  =
            (stype == "M") ? OrderType::MARKET : OrderType::LIMIT;

        engine.clear_trades();
        engine.submit(id, side, price, qty, ts, type);
        for (const auto& t : engine.trades()) {
            std::cout << t.aggressor_id << ',' << t.resting_id << ','
                      << t.price_ticks << ',' << t.qty << ','
                      << (t.aggressor_side == Side::BUY ? 'B' : 'S') << '\n';
        }
    }
    return 0;
}
