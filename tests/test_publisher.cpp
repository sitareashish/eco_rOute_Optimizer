#include <cstdint>
#include <map>
#include <vector>

#include <gtest/gtest.h>

#include <femto/feed.hpp>
#include <femto/publisher.hpp>
#include <femto/wire.hpp>

using namespace femto;

namespace {
WireOrder mk(std::uint64_t id, std::uint32_t instr) {
    WireOrder o{};
    o.order_id      = id;
    o.instrument_id = instr;
    o.price_ticks   = static_cast<std::int64_t>(id);
    o.qty           = 1;
    o.side          = static_cast<std::uint8_t>(id & 1u);
    o.order_type    = 0;
    o.tif           = 0;
    o.client_ts_ns  = id;
    return o;
}

struct Cap { Line line; std::uint64_t seq; std::vector<std::uint8_t> bytes; };
}  // namespace

TEST(Publisher, AssignsSequentialSeqAndPublishes) {
    std::vector<Cap> caps;
    MdPublisher pub([&](Line l, std::uint64_t s, const std::uint8_t* b, std::size_t n) {
        caps.push_back({l, s, {b, b + n}});
    });
    for (std::uint64_t i = 1; i <= 4; ++i) pub.publish(mk(i, 1));
    ASSERT_EQ(caps.size(), 2u);          // one flush -> A and B
    EXPECT_EQ(caps[0].seq, 1u);
    PacketHeader h{};
    ASSERT_TRUE(decode_packet_header(caps[0].bytes.data(), caps[0].bytes.size(), h));
    EXPECT_EQ(h.msg_count, 4u);
    EXPECT_EQ(pub.next_seq(), 5u);
}

TEST(Publisher, PacketGoesToBothLines) {
    std::vector<Cap> caps;
    MdPublisher pub([&](Line l, std::uint64_t s, const std::uint8_t* b, std::size_t n) {
        caps.push_back({l, s, {b, b + n}});
    });
    for (std::uint64_t i = 1; i <= 4; ++i) pub.publish(mk(i, 2));
    ASSERT_EQ(caps.size(), 2u);
    EXPECT_EQ(caps[0].line, Line::kA);
    EXPECT_EQ(caps[1].line, Line::kB);
    EXPECT_EQ(caps[0].bytes, caps[1].bytes);  // byte-identical on both lines
}

TEST(Publisher, FlushEmitsPartialBatch) {
    std::vector<Cap> caps;
    MdPublisher pub([&](Line l, std::uint64_t s, const std::uint8_t* b, std::size_t n) {
        caps.push_back({l, s, {b, b + n}});
    });
    pub.publish(mk(1, 1));
    pub.publish(mk(2, 1));  // only 2 < 4, no auto-flush yet
    EXPECT_TRUE(caps.empty());
    pub.flush();
    ASSERT_EQ(caps.size(), 2u);
    PacketHeader h{};
    decode_packet_header(caps[0].bytes.data(), caps[0].bytes.size(), h);
    EXPECT_EQ(h.msg_count, 2u);
}

TEST(Publisher, RetransmitReplaysStoredPackets) {
    MdPublisher pub([](Line, std::uint64_t, const std::uint8_t*, std::size_t) {});
    for (std::uint64_t i = 1; i <= 12; ++i) pub.publish(mk(i, static_cast<std::uint32_t>(i % 4)));
    std::vector<Cap> rex;
    const std::size_t n = pub.request_retransmit(5, 5,
        [&](Line l, std::uint64_t s, const std::uint8_t* b, std::size_t len) { rex.push_back({l, s, {b, b + len}}); });
    EXPECT_EQ(n, 1u);
    ASSERT_EQ(rex.size(), 1u);
    EXPECT_EQ(rex[0].seq, 5u);  // packet covering seq 5..8
}

TEST(Publisher, ConflationCoalescesPerInstrument) {
    MdPublisher pub([](Line, std::uint64_t, const std::uint8_t*, std::size_t) {});
    for (std::uint64_t i = 1; i <= 100; ++i) pub.publish(mk(i, static_cast<std::uint32_t>(i % 8)));
    EXPECT_EQ(pub.conflator().size(), 8u);
    EXPECT_EQ(pub.conflator().coalesced(), 100u - 8u);
}

TEST(Publisher, SnapshotReflectsLatestState) {
    MdPublisher pub([](Line, std::uint64_t, const std::uint8_t*, std::size_t) {});
    for (std::uint64_t i = 1; i <= 20; ++i) pub.publish(mk(i, static_cast<std::uint32_t>(i % 4)));
    std::vector<Cap> snaps;
    const std::uint64_t snap = pub.publish_snapshot(
        [&](Line l, std::uint64_t s, const std::uint8_t* b, std::size_t n) { snaps.push_back({l, s, {b, b + n}}); });
    ASSERT_EQ(snaps.size(), 1u);
    PacketHeader h{};
    decode_packet_header(snaps[0].bytes.data(), snaps[0].bytes.size(), h);
    EXPECT_EQ(h.msg_count, 4u);      // one record per instrument
    EXPECT_EQ(h.seq_num, snap);
    std::map<std::uint32_t, std::uint64_t> latest;
    std::size_t pos = kPacketHeaderSize;
    for (std::size_t k = 0; k < h.msg_count; ++k) {
        WireOrder o{};
        decode_order(snaps[0].bytes.data() + pos, snaps[0].bytes.size() - pos, o);
        pos += order_frame_size(snaps[0].bytes.data() + pos);
        latest[o.instrument_id] = o.order_id;
    }
    EXPECT_EQ(latest[0], 20u);
    EXPECT_EQ(latest[1], 17u);
    EXPECT_EQ(latest[2], 18u);
    EXPECT_EQ(latest[3], 19u);
}

TEST(Publisher, PublisherFeedsHandlerRoundTrip) {
    std::vector<std::uint64_t> got;
    FeedHandler h([&](std::uint64_t, const WireOrder& o) { got.push_back(o.order_id); });
    MdPublisher pub([&](Line l, std::uint64_t, const std::uint8_t* b, std::size_t n) {
        if (l == Line::kA) h.on_datagram(b, n);  // single line -> no duplicates
    });
    for (std::uint64_t i = 1; i <= 50; ++i) pub.publish(mk(i, static_cast<std::uint32_t>(i % 8)));
    pub.flush();
    ASSERT_EQ(got.size(), 50u);
    for (std::size_t i = 0; i < 50; ++i) EXPECT_EQ(got[i], i + 1);
    EXPECT_EQ(h.state(), FeedState::kSynchronized);
}

TEST(Publisher, LateJoinerSnapshotThenLive) {
    std::map<std::uint32_t, WireOrder> lateState;
    FeedHandler live([&](std::uint64_t, const WireOrder& o) { lateState[o.instrument_id] = o; });
    bool active = false;
    MdPublisher pub([&](Line l, std::uint64_t, const std::uint8_t* b, std::size_t n) {
        if (active && l == Line::kA) live.on_datagram(b, n);
    });
    for (std::uint64_t i = 1; i <= 40; ++i) pub.publish(mk(i, static_cast<std::uint32_t>(i % 8)));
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
    live.start_from_snapshot(snap);
    active = true;
    for (std::uint64_t i = 41; i <= 80; ++i) pub.publish(mk(i, static_cast<std::uint32_t>(i % 8)));
    pub.flush();

    std::map<std::uint32_t, WireOrder> reference;
    for (std::uint64_t i = 1; i <= 80; ++i) reference[static_cast<std::uint32_t>(i % 8)] = mk(i, static_cast<std::uint32_t>(i % 8));
    EXPECT_EQ(lateState, reference);
    EXPECT_EQ(live.state(), FeedState::kSynchronized);
}
