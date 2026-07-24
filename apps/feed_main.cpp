#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include <femto/feed.hpp>
#include <femto/wire.hpp>

using namespace femto;

static WireOrder make_order(std::uint64_t i) {
    WireOrder o{};
    o.order_id      = i + 1;
    o.instrument_id = static_cast<std::uint32_t>(i % 8);
    o.price_ticks   = 10000 + static_cast<std::int64_t>(i % 200) - 100;
    o.qty           = static_cast<std::uint32_t>(1 + (i % 100));
    o.side          = static_cast<std::uint8_t>(i & 1u);
    o.order_type    = static_cast<std::uint8_t>((i % 5 == 0) ? 1 : 0);
    o.tif           = static_cast<std::uint8_t>(i % 3);
    o.client_ts_ns  = 1'000'000'000ULL + i;
    return o;
}

int main(int argc, char** argv) {
    const std::size_t N =
        (argc > 1) ? std::strtoull(argv[1], nullptr, 10) : 1'000'000ULL;
    constexpr std::size_t kMsgsPerPacket = 4;

    // ---- Publisher: batch orders into sequenced packets -----------
    struct Packet { std::uint64_t seq; std::vector<std::uint8_t> bytes; };
    std::vector<Packet> packets;
    {
        std::vector<WireOrder> batch;
        std::uint64_t seq = 1;  // 1-based sequence numbers
        for (std::size_t i = 0; i < N; ++i) {
            batch.push_back(make_order(i));
            if (batch.size() == kMsgsPerPacket || i + 1 == N) {
                std::vector<std::uint8_t> buf(
                    kPacketHeaderSize + batch.size() * kOrderFrameSize);
                const std::size_t n = encode_packet(
                    buf.data(), buf.size(), seq, batch.data(), batch.size());
                buf.resize(n);
                packets.push_back({seq, std::move(buf)});
                seq += batch.size();
                batch.clear();
            }
        }
    }

    // ---- Engine sink: record what is delivered, in order ----------
    std::vector<WireOrder> received;
    received.reserve(N);
    FeedHandler feed(
        [&](std::uint64_t, const WireOrder& o) { received.push_back(o); });

    // ---- Redundant A/B multicast with independent packet loss -----
    // Line A drops when idx%7==3, line B when idx%11==5. A packet is truly lost
    // only when BOTH drop it; those we recover by prompt retransmit.
    auto dropA = [](std::size_t p) { return p % 7 == 3; };
    auto dropB = [](std::size_t p) { return p % 11 == 5; };

    std::size_t sentA = 0, sentB = 0, retransmits = 0;
    for (std::size_t p = 0; p < packets.size(); ++p) {
        if (!dropA(p)) { feed.on_datagram(packets[p].bytes.data(), packets[p].bytes.size()); ++sentA; }
        if (!dropB(p)) { feed.on_datagram(packets[p].bytes.data(), packets[p].bytes.size()); ++sentB; }
        // Prompt recovery: if a hole is open, retransmit the missing packet now.
        while (feed.state() == FeedState::kRecovering) {
            const std::uint64_t want = feed.next_expected();
            const std::size_t idx = static_cast<std::size_t>((want - 1) / kMsgsPerPacket);
            feed.on_datagram(packets[idx].bytes.data(), packets[idx].bytes.size());
            ++retransmits;
        }
    }

    // ---- Verify: complete, in order, deduplicated -----------------
    std::uint64_t mismatches = 0;
    for (std::size_t i = 0; i < received.size() && i < N; ++i)
        if (!(received[i] == make_order(i))) ++mismatches;
    const bool ok = (received.size() == N) && (mismatches == 0) &&
                    (feed.state() == FeedState::kSynchronized);

    const FeedStats& s = feed.stats();
    std::printf("orders                : %zu\n", N);
    std::printf("packets               : %zu  (%zu msgs/packet)\n", packets.size(), kMsgsPerPacket);
    std::printf("line A packets sent   : %zu\n", sentA);
    std::printf("line B packets sent   : %zu\n", sentB);
    std::printf("gap episodes          : %llu\n", (unsigned long long)s.gaps);
    std::printf("duplicates dropped    : %llu\n", (unsigned long long)s.duplicates);
    std::printf("recovered (buffered)  : %llu\n", (unsigned long long)s.recovered);
    std::printf("retransmit requests   : %zu\n", retransmits);
    std::printf("delivered in order    : %zu\n", received.size());
    std::printf("mismatches            : %llu\n", (unsigned long long)mismatches);
    std::printf("final state           : %s\n", feed.state() == FeedState::kSynchronized ? "SYNCHRONIZED" : "RECOVERING");
    std::printf("result                : %s\n", ok ? "YES (complete, in-order, deduplicated)" : "NO (INCOMPLETE!)");
    return ok ? 0 : 1;
}
