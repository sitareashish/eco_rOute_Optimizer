#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <femto/wire.hpp>

using namespace femto;

namespace {
WireOrder sample() {
    WireOrder o{};
    o.order_id      = 0x1122334455667788ULL;
    o.instrument_id = 0x0A0B0C0Du;
    o.price_ticks   = -12345;
    o.qty           = 500;
    o.side          = 1;
    o.order_type    = 0;
    o.tif           = 2;
    o.client_ts_ns  = 1234567890123ULL;
    return o;
}
}  // namespace

TEST(Wire, RoundTripSingle) {
    std::uint8_t buf[kOrderFrameSize];
    const WireOrder in = sample();
    ASSERT_EQ(encode_order(buf, sizeof(buf), in), kOrderFrameSize);
    WireOrder out{};
    ASSERT_TRUE(decode_order(buf, sizeof(buf), out));
    EXPECT_TRUE(out == in);
}

TEST(Wire, LittleEndianOnWire) {
    std::uint8_t buf[kOrderFrameSize] = {};
    WireOrder o{};
    o.order_id = 0x1122334455667788ULL;
    ASSERT_EQ(encode_order(buf, sizeof(buf), o), kOrderFrameSize);
    // block_length = 36 as little-endian u16
    EXPECT_EQ(buf[0], 36u);
    EXPECT_EQ(buf[1], 0u);
    // schema_id 0xFE12 little-endian at bytes 4..5
    EXPECT_EQ(buf[4], 0x12u);
    EXPECT_EQ(buf[5], 0xFEu);
    // order_id: least-significant byte first at body offset 0
    EXPECT_EQ(buf[kHeaderSize + 0], 0x88u);
    EXPECT_EQ(buf[kHeaderSize + 7], 0x11u);
}

TEST(Wire, FrameSizeIsHeaderPlusBlock) {
    std::uint8_t buf[kOrderFrameSize];
    ASSERT_EQ(encode_order(buf, sizeof(buf), sample()), kOrderFrameSize);
    EXPECT_EQ(order_frame_size(buf), kOrderFrameSize);
    EXPECT_EQ(kOrderFrameSize, kHeaderSize + kOrderBlockLength);
}

TEST(Wire, RejectsTruncatedBuffer) {
    std::uint8_t buf[kOrderFrameSize];
    encode_order(buf, sizeof(buf), sample());
    WireOrder out{};
    EXPECT_FALSE(decode_order(buf, kOrderFrameSize - 1, out));  // short body
    EXPECT_FALSE(decode_order(buf, kHeaderSize - 1, out));      // short header
    // encode also refuses a too-small destination
    EXPECT_EQ(encode_order(buf, kOrderFrameSize - 1, sample()), 0u);
}

TEST(Wire, RejectsForeignSchema) {
    std::uint8_t buf[kOrderFrameSize];
    encode_order(buf, sizeof(buf), sample());
    buf[4] ^= 0xFF;  // corrupt schema_id
    WireOrder out{};
    EXPECT_FALSE(decode_order(buf, sizeof(buf), out));
}

TEST(Wire, ForwardCompatSkipsExtraTrailingFields) {
    // Simulate a NEWER sender: same known fields + 8 extra trailing bytes.
    constexpr std::uint16_t kNewBlock = kOrderBlockLength + 8;
    std::vector<std::uint8_t> buf(kHeaderSize + kNewBlock, 0);
    const WireOrder in = sample();
    ASSERT_EQ(encode_order(buf.data(), kHeaderSize + kOrderBlockLength, in),
              kOrderFrameSize);
    // patch block_length up to advertise the larger (newer) block
    buf[0] = static_cast<std::uint8_t>(kNewBlock & 0xFFu);
    buf[1] = static_cast<std::uint8_t>(kNewBlock >> 8);

    WireOrder out{};
    EXPECT_TRUE(decode_order(buf.data(), buf.size(), out));  // known fields OK
    EXPECT_TRUE(out == in);
    EXPECT_EQ(order_frame_size(buf.data()), buf.size());     // steps past extra
}

TEST(Wire, StreamRoundTripMany) {
    constexpr std::size_t N = 1000;
    std::vector<std::uint8_t> buf(N * kOrderFrameSize);
    std::size_t off = 0;
    for (std::size_t i = 0; i < N; ++i) {
        WireOrder o{};
        o.order_id      = i + 1;
        o.instrument_id = static_cast<std::uint32_t>(i % 4);
        o.price_ticks   = 100 + static_cast<std::int64_t>(i);
        o.qty           = static_cast<std::uint32_t>(i + 1);
        o.side          = static_cast<std::uint8_t>(i & 1u);
        off += encode_order(buf.data() + off, buf.size() - off, o);
    }
    ASSERT_EQ(off, N * kOrderFrameSize);

    std::size_t pos = 0, count = 0;
    while (pos < off) {
        WireOrder o{};
        ASSERT_TRUE(decode_order(buf.data() + pos, off - pos, o));
        EXPECT_EQ(o.order_id, count + 1);
        EXPECT_EQ(o.price_ticks, 100 + static_cast<std::int64_t>(count));
        pos += order_frame_size(buf.data() + pos);
        ++count;
    }
    EXPECT_EQ(count, N);
}
