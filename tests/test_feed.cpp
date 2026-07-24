#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <femto/feed.hpp>
#include <femto/wire.hpp>

using namespace femto;

namespace {
WireOrder ord(std::uint64_t id) {
    WireOrder o{};
    o.order_id      = id;
    o.instrument_id = 1;
    o.price_ticks   = static_cast<std::int64_t>(id);
    o.qty           = 10;
    o.side          = static_cast<std::uint8_t>(id & 1u);
    o.order_type    = 0;
    o.tif           = 0;
    o.client_ts_ns  = id;
    return o;
}

std::vector<std::uint8_t> pkt(std::uint64_t seq, std::vector<WireOrder> msgs) {
    std::vector<std::uint8_t> b(kPacketHeaderSize + msgs.size() * kOrderFrameSize);
    const std::size_t n = encode_packet(b.data(), b.size(), seq, msgs.data(), msgs.size());
    b.resize(n);
    return b;
}
}  // namespace

TEST(Feed, PacketHeaderRoundTrip) {
    std::uint8_t buf[kPacketHeaderSize];
    ASSERT_EQ(encode_packet_header(buf, sizeof(buf), PacketHeader{42, 7}), kPacketHeaderSize);
    PacketHeader out{};
    ASSERT_TRUE(decode_packet_header(buf, sizeof(buf), out));
    EXPECT_EQ(out.seq_num, 42u);
    EXPECT_EQ(out.msg_count, 7u);
}

TEST(Feed, InOrderDelivery) {
    std::vector<std::uint64_t> got;
    FeedHandler f([&](std::uint64_t, const WireOrder& o) { got.push_back(o.order_id); });
    for (std::uint64_t i = 1; i <= 5; ++i) {
        const auto p = pkt(i, {ord(i)});
        EXPECT_TRUE(f.on_datagram(p.data(), p.size()));
    }
    EXPECT_EQ(got.size(), 5u);
    EXPECT_EQ(f.state(), FeedState::kSynchronized);
    EXPECT_EQ(f.stats().gaps, 0u);
    EXPECT_EQ(f.next_expected(), 6u);
}

TEST(Feed, DetectsGapAndBuffersAhead) {
    std::vector<std::uint64_t> got;
    FeedHandler f([&](std::uint64_t, const WireOrder& o) { got.push_back(o.order_id); });
    const auto p1 = pkt(1, {ord(1)});
    const auto p3 = pkt(3, {ord(3)});  // seq 2 is missing
    f.on_datagram(p1.data(), p1.size());
    f.on_datagram(p3.data(), p3.size());
    EXPECT_EQ(got.size(), 1u);  // only seq 1 delivered; 3 buffered behind the hole
    EXPECT_EQ(f.state(), FeedState::kRecovering);
    EXPECT_EQ(f.stats().gaps, 1u);
    EXPECT_EQ(f.next_expected(), 2u);
}

TEST(Feed, RetransmitFillsGapAndDrains) {
    std::vector<std::uint64_t> got;
    FeedHandler f([&](std::uint64_t, const WireOrder& o) { got.push_back(o.order_id); });
    const auto p1 = pkt(1, {ord(1)});
    const auto p3 = pkt(3, {ord(3)});
    const auto p2 = pkt(2, {ord(2)});  // the retransmit
    f.on_datagram(p1.data(), p1.size());
    f.on_datagram(p3.data(), p3.size());
    f.on_datagram(p2.data(), p2.size());
    ASSERT_EQ(got.size(), 3u);
    EXPECT_EQ(got[0], 1u);
    EXPECT_EQ(got[1], 2u);
    EXPECT_EQ(got[2], 3u);  // delivered strictly in order
    EXPECT_EQ(f.state(), FeedState::kSynchronized);
    EXPECT_GE(f.stats().recovered, 1u);
}

TEST(Feed, DuplicatesAreDropped) {
    std::vector<std::uint64_t> got;
    FeedHandler f([&](std::uint64_t, const WireOrder& o) { got.push_back(o.order_id); });
    const auto p1 = pkt(1, {ord(1)});
    f.on_datagram(p1.data(), p1.size());
    f.on_datagram(p1.data(), p1.size());  // the redundant A/B copy
    EXPECT_EQ(got.size(), 1u);
    EXPECT_EQ(f.stats().duplicates, 1u);
}

TEST(Feed, MultiMessagePacketFansOut) {
    std::vector<std::uint64_t> got;
    FeedHandler f([&](std::uint64_t, const WireOrder& o) { got.push_back(o.order_id); });
    const auto p = pkt(1, {ord(1), ord(2), ord(3)});
    EXPECT_TRUE(f.on_datagram(p.data(), p.size()));
    ASSERT_EQ(got.size(), 3u);
    EXPECT_EQ(f.next_expected(), 4u);
}

TEST(Feed, RejectsMalformedPacket) {
    std::vector<std::uint64_t> got;
    FeedHandler f([&](std::uint64_t, const WireOrder& o) { got.push_back(o.order_id); });
    std::uint8_t tiny[4] = {};
    EXPECT_FALSE(f.on_datagram(tiny, sizeof(tiny)));  // header too short
    const auto p = pkt(1, {ord(1), ord(2)});
    EXPECT_FALSE(f.on_datagram(p.data(), kPacketHeaderSize + 4));  // body truncated
    EXPECT_TRUE(got.empty());  // nothing applied from a malformed packet
}

TEST(Feed, SnapshotResyncClosesGap) {
    std::vector<std::uint64_t> got;
    FeedHandler f([&](std::uint64_t, const WireOrder& o) { got.push_back(o.order_id); });
    f.start_from_snapshot(100);  // joined mid-session; state known through seq 100
    const auto p101 = pkt(101, {ord(101)});
    f.on_datagram(p101.data(), p101.size());
    ASSERT_EQ(got.size(), 1u);
    EXPECT_EQ(got[0], 101u);
    const auto p103 = pkt(103, {ord(103)});  // seq 102 lost
    f.on_datagram(p103.data(), p103.size());
    EXPECT_EQ(f.state(), FeedState::kRecovering);
    f.resync_from_snapshot(102);  // snapshot supplies state through 102
    ASSERT_EQ(got.size(), 2u);
    EXPECT_EQ(got[1], 103u);  // buffered 103 drains after the resync
    EXPECT_EQ(f.state(), FeedState::kSynchronized);
}
