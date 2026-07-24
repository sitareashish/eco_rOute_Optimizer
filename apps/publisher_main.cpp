#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>

#include <femto/feed.hpp>
#include <femto/publisher.hpp>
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
    const std::size_t joinAfter = N / 2;
    constexpr std::size_t kMsgsPerPacket = 4;

    // Consumer 1: subscribes from the start (with retransmit recovery).
    std::map<std::uint32_t, WireOrder> fromStart;
    FeedHandler consumerA(
        [&](std::uint64_t, const WireOrder& o) { fromStart[o.instrument_id] = o; });

    // Consumer 2: a late joiner, activated by a snapshot partway through.
    std::map<std::uint32_t, WireOrder> lateState;
    FeedHandler lateJoiner(
        [&](std::uint64_t, const WireOrder& o) { lateState[o.instrument_id] = o; });
    bool lateActive = false;

    std::size_t   packets = 0, droppedA = 0, droppedB = 0;
    std::uint64_t retransmits = 0;

    // The live A/B network: independent per-line loss, feeds both consumers.
    auto liveSink = [&](Line line, std::uint64_t seq, const std::uint8_t* buf,
                        std::size_t len) {
        const std::size_t p = static_cast<std::size_t>((seq - 1) / kMsgsPerPacket);
        bool drop;
        if (line == Line::kA) { ++packets; drop = (p % 7 == 3); if (drop) ++droppedA; }
        else                  { drop = (p % 11 == 5); if (drop) ++droppedB; }
        if (drop) return;
        consumerA.on_datagram(buf, len);
        if (lateActive) lateJoiner.on_datagram(buf, len);
    };

    MdPublisher pub(liveSink, kMsgsPerPacket, /*retransmit_capacity=*/4096);

    for (std::size_t i = 0; i < N; ++i) {
        pub.publish(make_order(i));

        if (i + 1 == joinAfter) {
            const std::uint64_t snap = pub.publish_snapshot(
                [&](Line, std::uint64_t, const std::uint8_t* b, std::size_t n) {
                    PacketHeader hh{};
                    decode_packet_header(b, n, hh);
                    std::size_t pos = kPacketHeaderSize;
                    for (std::size_t k = 0; k < hh.msg_count; ++k) {
                        WireOrder o{};
                        decode_order(b + pos, n - pos, o);
                        pos += order_frame_size(b + pos);
                        lateState[o.instrument_id] = o;
                    }
                });
            lateJoiner.start_from_snapshot(snap);
            lateActive = true;
        }

        while (consumerA.state() == FeedState::kRecovering) {
            const std::uint64_t w = consumerA.next_expected();
            const std::size_t r = pub.request_retransmit(w, w,
                [&](Line, std::uint64_t, const std::uint8_t* b, std::size_t n) { consumerA.on_datagram(b, n); });
            retransmits += r;
            if (r == 0) break;
        }
        while (lateActive && lateJoiner.state() == FeedState::kRecovering) {
            const std::uint64_t w = lateJoiner.next_expected();
            const std::size_t r = pub.request_retransmit(w, w,
                [&](Line, std::uint64_t, const std::uint8_t* b, std::size_t n) { lateJoiner.on_datagram(b, n); });
            retransmits += r;
            if (r == 0) break;
        }
    }
    pub.flush();

    // Reference: the latest update per instrument across the whole session.
    std::map<std::uint32_t, WireOrder> reference;
    for (std::size_t i = 0; i < N; ++i) {
        const WireOrder o = make_order(i);
        reference[o.instrument_id] = o;
    }

    const bool okA = (consumerA.stats().delivered == N) &&
                     (fromStart == reference) &&
                     (consumerA.state() == FeedState::kSynchronized);
    const bool okLate = (lateState == reference) &&
                        (lateJoiner.state() == FeedState::kSynchronized);
    const bool ok = okA && okLate;

    std::printf("orders published        : %zu\n", N);
    std::printf("packets (line A)        : %zu  (%zu msgs/packet)\n", packets, kMsgsPerPacket);
    std::printf("line A packets dropped  : %zu\n", droppedA);
    std::printf("line B packets dropped  : %zu\n", droppedB);
    std::printf("retransmit packets      : %llu\n", (unsigned long long)retransmits);
    std::printf("snapshot records        : %zu  (conflated from %zu increments)\n", pub.conflator().size(), joinAfter);
    std::printf("conflation coalesced    : %llu updates collapsed\n", (unsigned long long)pub.conflator().coalesced());
    std::printf("consumer (from start)   : delivered %llu, converged %s\n", (unsigned long long)consumerA.stats().delivered, okA ? "YES" : "NO");
    std::printf("late joiner (@ %zu) : converged %s\n", joinAfter, okLate ? "YES" : "NO");
    std::printf("result                  : %s\n", ok ? "YES (both consumers converged)" : "NO (DIVERGED!)");
    return ok ? 0 : 1;
}
