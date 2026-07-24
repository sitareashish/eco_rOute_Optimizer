#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace femto {

// ---- explicit little-endian, alignment-safe integer (de)serialization ----
template <typename T>
inline void store_le(std::uint8_t* p, T v) noexcept {
    static_assert(std::is_unsigned_v<T>, "store_le requires an unsigned type");
    for (std::size_t i = 0; i < sizeof(T); ++i)
        p[i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFFu);
}

template <typename T>
inline T load_le(const std::uint8_t* p) noexcept {
    static_assert(std::is_unsigned_v<T>, "load_le requires an unsigned type");
    T v = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i)
        v |= static_cast<T>(p[i]) << (8 * i);
    return v;
}

// ---- SBE-style message header (8 bytes) --------------------------
// Layout on the wire: block_length | template_id | schema_id | version
struct MessageHeader {
    std::uint16_t block_length;
    std::uint16_t template_id;
    std::uint16_t schema_id;
    std::uint16_t version;
};

constexpr std::uint16_t kSchemaId      = 0xFE12;  // 'femto' protocol id
constexpr std::uint16_t kVersion       = 1;
constexpr std::uint16_t kTemplateOrder = 1;

constexpr std::size_t kHeaderSize      = 8;
constexpr std::size_t kOrderBlockLength = 36;  // fixed body block
constexpr std::size_t kOrderFrameSize  = kHeaderSize + kOrderBlockLength;  // 44

// ---- the decoded logical message --------------------------------
struct WireOrder {
    std::uint64_t order_id;
    std::uint32_t instrument_id;
    std::int64_t  price_ticks;   // signed: rebates / negative marks are legal
    std::uint32_t qty;
    std::uint8_t  side;          // 0 = buy, 1 = sell
    std::uint8_t  order_type;    // 0 = limit, 1 = market
    std::uint8_t  tif;           // 0 = GTC, 1 = IOC, 2 = FOK
    std::uint64_t client_ts_ns;

    bool operator==(const WireOrder& o) const noexcept {
        return order_id == o.order_id && instrument_id == o.instrument_id &&
               price_ticks == o.price_ticks && qty == o.qty &&
               side == o.side && order_type == o.order_type &&
               tif == o.tif && client_ts_ns == o.client_ts_ns;
    }
};

// Encode one order frame. Returns bytes written, or 0 if the buffer is too
// small. No allocation, no exceptions.
inline std::size_t encode_order(std::uint8_t* buf, std::size_t cap,
                                const WireOrder& o) noexcept {
    if (cap < kOrderFrameSize) return 0;
    // header
    store_le<std::uint16_t>(buf + 0, static_cast<std::uint16_t>(kOrderBlockLength));
    store_le<std::uint16_t>(buf + 2, kTemplateOrder);
    store_le<std::uint16_t>(buf + 4, kSchemaId);
    store_le<std::uint16_t>(buf + 6, kVersion);
    // body (fixed offsets)
    std::uint8_t* b = buf + kHeaderSize;
    store_le<std::uint64_t>(b + 0,  o.order_id);
    store_le<std::uint32_t>(b + 8,  o.instrument_id);
    store_le<std::uint64_t>(b + 12, std::bit_cast<std::uint64_t>(o.price_ticks));
    store_le<std::uint32_t>(b + 20, o.qty);
    b[24] = o.side;
    b[25] = o.order_type;
    b[26] = o.tif;
    b[27] = 0;  // reserved / padding
    store_le<std::uint64_t>(b + 28, o.client_ts_ns);
    return kOrderFrameSize;
}

// Advance-by-this to reach the next frame (uses the wire's block_length, so it
// still steps correctly over frames from a newer schema with extra fields).
inline std::size_t order_frame_size(const std::uint8_t* buf) noexcept {
    return kHeaderSize + load_le<std::uint16_t>(buf + 0);
}

// Decode one order frame. Validates schema/template and bounds before reading
// any body byte. Returns false on foreign, wrong-type, or truncated input.
inline bool decode_order(const std::uint8_t* buf, std::size_t len,
                         WireOrder& out) noexcept {
    if (len < kHeaderSize) return false;
    const std::uint16_t block_length = load_le<std::uint16_t>(buf + 0);
    const std::uint16_t template_id  = load_le<std::uint16_t>(buf + 2);
    const std::uint16_t schema_id    = load_le<std::uint16_t>(buf + 4);
    // version (buf+6) is read-tolerant: newer minor versions still decode.
    if (schema_id != kSchemaId) return false;       // foreign protocol
    if (template_id != kTemplateOrder) return false;  // wrong message type
    if (block_length < kOrderBlockLength) return false;      // missing fields
    if (len < kHeaderSize + block_length) return false;      // truncated frame

    const std::uint8_t* b = buf + kHeaderSize;
    out.order_id      = load_le<std::uint64_t>(b + 0);
    out.instrument_id = load_le<std::uint32_t>(b + 8);
    out.price_ticks   = std::bit_cast<std::int64_t>(load_le<std::uint64_t>(b + 12));
    out.qty           = load_le<std::uint32_t>(b + 20);
    out.side          = b[24];
    out.order_type    = b[25];
    out.tif           = b[26];
    out.client_ts_ns  = load_le<std::uint64_t>(b + 28);
    // Forward-compat: any bytes in [kOrderBlockLength, block_length) belong to
    // a newer schema and are intentionally ignored.
    return true;
}

}  // namespace femto
