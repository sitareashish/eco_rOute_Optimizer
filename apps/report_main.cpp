#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include <femto/exec_report.hpp>
#include <femto/gateway.hpp>
#include <femto/wire.hpp>

using namespace femto;

static ClientOrder make_order(std::uint32_t client_id, std::uint64_t client_seq) {
    ClientOrder c{};
    c.client_id     = client_id;
    c.client_seq    = client_seq;
    c.instrument_id = static_cast<std::uint32_t>(client_seq % 8);
    c.price_ticks   = 10000 + static_cast<std::int64_t>(client_seq % 200) - 100;
    c.qty           = static_cast<std::uint32_t>(1 + (client_seq % 100));
    c.side          = static_cast<std::uint8_t>(client_seq & 1u);
    c.order_type    = 0;
    c.tif           = static_cast<std::uint8_t>(client_seq % 3);
    c.client_ts_ns  = 1'000'000'000ULL + client_seq;
    return c;
}

int main(int argc, char** argv) {
    const std::size_t N =
        (argc > 1) ? std::strtoull(argv[1], nullptr, 10) : 1'000'000ULL;
    constexpr std::uint32_t C = 4;
    const std::uint64_t K = N / C;

    struct ClientState { std::uint64_t received = 0; std::uint64_t last_seq = 0; };
    std::vector<ClientState> cs(C);

    // Drop-copy consumer: sees EVERY report across all clients.
    std::uint64_t dropcopy = 0;
    ReportRouter router([&](const ExecReport&) { ++dropcopy; }, /*replay_capacity=*/8192);

    // Each client attaches a private sink.
    for (std::uint32_t c = 0; c < C; ++c)
        router.attach(c, [&cs, c](const ExecReport& r) { ++cs[c].received; cs[c].last_seq = r.exec_seq; });

    // Gateway admits orders (generous limits; we care about the reply path).
    std::uint64_t admitted = 0;
    RiskLimits big;
    big.max_order_qty   = 1'000'000;
    big.max_notional_ticks = (std::int64_t)1 << 60;
    big.max_open_orders = 0xFFFFFFFFu;
    OrderGateway gw([&](const WireOrder&) { ++admitted; }, big, static_cast<std::uint32_t>(2 * K));
    for (std::uint32_t c = 0; c < C; ++c) gw.logon(c);

    // Client 0 will disconnect for the middle half of the session.
    const std::uint64_t dropStart = K / 4;
    const std::uint64_t dropEnd   = 3 * K / 4;

    for (std::uint64_t j = 1; j <= K; ++j) {
        for (std::uint32_t c = 0; c < C; ++c) {
            const ClientOrder co = make_order(c, j);
            const GwResult res = gw.submit(co);
            if (res.status != GwStatus::kAccepted) continue;

            if (c == 0 && j == dropStart) {
                router.detach(0);  // client 0 loses its connection
            }
            if (c == 0 && j == dropEnd) {
                const std::uint64_t from = cs[0].last_seq + 1;  // last report it saw
                router.attach(0, [&cs](const ExecReport& r) { ++cs[0].received; cs[0].last_seq = r.exec_seq; });
                router.resend(0, from);  // recover everything missed while down
            }

            const std::uint64_t ts = 2'000'000'000ULL + j;
            // Simulated match: acknowledge, then fully fill at the limit price.
            router.publish(ack_new(c, j, res.exchange_order_id, co.instrument_id, co.qty, ts));
            router.publish(fill(c, j, res.exchange_order_id, co.instrument_id, co.price_ticks, co.qty, ts));
        }
    }

    const std::uint64_t reports    = router.published();
    const std::uint64_t perClient  = K * 2;  // New + Fill per order
    const std::uint64_t missed     = (dropEnd - dropStart) * 2;
    std::uint64_t totalReceived = 0;
    bool converged = true;
    for (std::uint32_t c = 0; c < C; ++c) {
        totalReceived += cs[c].received;
        if (cs[c].received != perClient) converged = false;
    }
    const bool ok = converged && (dropcopy == reports) && (totalReceived == reports);

    std::printf("orders admitted          : %llu\n", (unsigned long long)admitted);
    std::printf("exec reports published   : %llu  (New + Fill per order)\n", (unsigned long long)reports);
    std::printf("drop-copy reports seen   : %llu\n", (unsigned long long)dropcopy);
    std::printf("private client sessions  : %u\n", C);
    std::printf("reports delivered/client : %llu\n", (unsigned long long)perClient);
    std::printf("client 0 disconnect      : missed %llu, recovered %llu on resend\n",
                (unsigned long long)missed, (unsigned long long)router.resent());
    std::printf("cross-talk (misrouted)   : %lld\n", (long long)((std::int64_t)totalReceived - (std::int64_t)reports));
    std::printf("all clients converged    : %s\n", converged ? "YES" : "NO");
    std::printf("result                   : %s\n", ok ? "YES (private delivery exactly-once, drop-copy complete)" : "NO (INVARIANT BROKEN!)");
    return ok ? 0 : 1;
}
