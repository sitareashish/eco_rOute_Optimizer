#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <utility>

#include <femto/wire.hpp>

namespace femto {

// ---- packet framing ----------------------------------------------
// Each datagram carries a monotonically increasing sequence number and a count
// of order frames that follow. seq_num identifies the FIRST message; a packet
// with msg_count = k covers seq_num .. seq_num + k - 1.
struct PacketHeader {
    std::uint64_t seq_num;
    std::uint16_t msg_count;
};

constexpr std::size_t kPacketHeaderSize = 10;  // u64 seq_num + u16 msg_count

inline std::size_t encode_packet_header(std::uint8_t* buf, std::size_t cap,
                                        const PacketHeader& h) noexcept {
    if (cap < kPacketHeaderSize) return 0;
    store_le<std::uint64_t>(buf + 0, h.seq_num);
    store_le<std::uint16_t>(buf + 8, h.msg_count);
    return kPacketHeaderSize;
}

inline bool decode_packet_header(const std::uint8_t* buf, std::size_t len,
                                 PacketHeader& out) noexcept {
    if (len < kPacketHeaderSize) return false;
    out.seq_num   = load_le<std::uint64_t>(buf + 0);
    out.msg_count = load_le<std::uint16_t>(buf + 8);
    return true;
}

// Encode header + n order frames into one packet. Returns bytes, or 0 if the
// buffer is too small.
inline std::size_t encode_packet(std::uint8_t* buf, std::size_t cap,
                                 std::uint64_t seq_num, const WireOrder* msgs,
                                 std::size_t n) noexcept {
    if (cap < kPacketHeaderSize + n * kOrderFrameSize) return 0;
    encode_packet_header(buf, cap,
                         PacketHeader{seq_num, static_cast<std::uint16_t>(n)});
    std::size_t off = kPacketHeaderSize;
    for (std::size_t i = 0; i < n; ++i)
        off += encode_order(buf + off, cap - off, msgs[i]);
    return off;
}

// ---- feed state machine ------------------------------------------
enum class FeedState : std::uint8_t {
    kSynchronizing,  // before the first in-order message
    kSynchronized,   // in lockstep with the live feed
    kRecovering,     // a gap is open; buffering ahead while we catch up
};

struct FeedStats {
    std::uint64_t delivered  = 0;  // messages handed to the engine, in order
    std::uint64_t duplicates = 0;  // already-seen messages dropped (A/B / replay)
    std::uint64_t gaps       = 0;  // distinct gap episodes opened
    std::uint64_t recovered  = 0;  // messages replayed out of the ahead-buffer
    std::uint64_t buffered   = 0;  // messages currently held aside
};

// Consumes sequenced datagrams and emits a complete, in-order, deduplicated
// stream. Detection is pure sequence-number comparison; recovery is either a
// retransmit (feed the missing packet) or a snapshot jump.
class FeedHandler {
public:
    using OrderSink = std::function<void(std::uint64_t seq, const WireOrder&)>;
    using GapSink   = std::function<void(std::uint64_t expected, std::uint64_t got)>;

    explicit FeedHandler(OrderSink on_order, GapSink on_gap = {})
        : on_order_(std::move(on_order)), on_gap_(std::move(on_gap)) {}

    FeedState     state() const noexcept { return state_; }
    std::uint64_t next_expected() const noexcept { return next_seq_; }
    const FeedStats& stats() const noexcept { return stats_; }

    // Join mid-session: we already hold state through snapshot_seq, so the next
    // live message we expect is snapshot_seq + 1.
    void start_from_snapshot(std::uint64_t snapshot_seq) noexcept {
        next_seq_ = snapshot_seq + 1;
        state_    = FeedState::kSynchronized;
    }

    // Feed one raw datagram (exactly what recvfrom would hand you). Returns
    // false — applying nothing — if the header or any body frame is malformed.
    bool on_datagram(const std::uint8_t* buf, std::size_t len) {
        PacketHeader h;
        if (!decode_packet_header(buf, len, h)) return false;
        // Pass 1: validate every frame decodes within bounds before applying.
        std::size_t pos = kPacketHeaderSize;
        for (std::size_t i = 0; i < h.msg_count; ++i) {
            WireOrder tmp{};
            if (!decode_order(buf + pos, len - pos, tmp)) return false;
            pos += order_frame_size(buf + pos);
        }
        // Pass 2: the packet is fully valid — ingest each message by its seq.
        pos = kPacketHeaderSize;
        for (std::size_t i = 0; i < h.msg_count; ++i) {
            WireOrder o{};
            decode_order(buf + pos, len - pos, o);
            ingest(h.seq_num + i, o);
            pos += order_frame_size(buf + pos);
        }
        return true;
    }

    // Snapshot recovery: we obtained state as-of snapshot_seq (Day 12), so we
    // abandon the open gap and resume at snapshot_seq + 1, draining any buffered
    // packets the snapshot doesn't already cover.
    void resync_from_snapshot(std::uint64_t snapshot_seq) {
        if (snapshot_seq + 1 > next_seq_) next_seq_ = snapshot_seq + 1;
        pending_.erase(pending_.begin(), pending_.lower_bound(next_seq_));
        drain_buffer();
        state_ = pending_.empty() ? FeedState::kSynchronized
                                  : FeedState::kRecovering;
        stats_.buffered = pending_.size();
    }

private:
    void ingest(std::uint64_t s, const WireOrder& o) {
        if (s < next_seq_) { ++stats_.duplicates; return; }  // already have it
        if (s > next_seq_) {                                  // future: buffer it
            const auto [it, inserted] = pending_.try_emplace(s, o);
            (void)it;
            if (!inserted) { ++stats_.duplicates; return; }   // dup future copy
            if (state_ != FeedState::kRecovering) {
                state_ = FeedState::kRecovering;
                ++stats_.gaps;
                if (on_gap_) on_gap_(next_seq_, s);
            }
            stats_.buffered = pending_.size();
            return;
        }
        // s == next_seq_: deliver in order, then drain anything now contiguous.
        on_order_(s, o);
        ++stats_.delivered;
        ++next_seq_;
        drain_buffer();
    }

    void drain_buffer() {
        auto it = pending_.find(next_seq_);
        while (it != pending_.end()) {
            on_order_(it->first, it->second);
            ++stats_.delivered;
            ++stats_.recovered;
            ++next_seq_;
            pending_.erase(it);
            it = pending_.find(next_seq_);
        }
        stats_.buffered = pending_.size();
        if (pending_.empty()) state_ = FeedState::kSynchronized;
    }

    OrderSink on_order_;
    GapSink   on_gap_;
    FeedState state_    = FeedState::kSynchronizing;
    std::uint64_t next_seq_ = 1;  // sequence numbers are 1-based
    std::map<std::uint64_t, WireOrder> pending_;  // seq -> message held ahead
    FeedStats stats_;
};

}  // namespace femto
