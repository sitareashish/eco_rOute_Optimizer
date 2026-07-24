#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <utility>
#include <vector>

#include <femto/feed.hpp>
#include <femto/wire.hpp>

namespace femto {

// Which redundant multicast line a packet is sent on.
enum class Line : std::uint8_t { kA = 0, kB = 1 };

// ---- conflation: keep only the latest update per key --------------
// A slow consumer or a periodic snapshot needs only the most recent state of
// each instrument, not every tick. Conflation collapses a burst of updates to
// one entry per key. Valid ONLY for overwrite-idempotent state (latest wins).
class Conflator {
public:
    void update(std::uint32_t key, const WireOrder& o) {
        const auto [it, inserted] = latest_.try_emplace(key, o);
        if (!inserted) { it->second = o; ++coalesced_; }
    }
    std::size_t   size() const noexcept { return latest_.size(); }
    std::uint64_t coalesced() const noexcept { return coalesced_; }
    template <typename F>
    void for_each(F&& f) const { for (const auto& [k, o] : latest_) f(k, o); }
    void clear() { latest_.clear(); }
private:
    std::map<std::uint32_t, WireOrder> latest_;
    std::uint64_t coalesced_ = 0;
};

// ---- the publisher -----------------------------------------------
// Owns the authoritative sequence counter, batches messages into packets, fans
// them out on A/B lines, retains recent packets for retransmit, and emits a
// conflated snapshot on demand.
class MdPublisher {
public:
    // A sink receives (line, seq_of_first_msg, bytes, len). In production A and
    // B map to two multicast groups; here the caller decides what to do.
    using PacketSink =
        std::function<void(Line, std::uint64_t, const std::uint8_t*, std::size_t)>;

    explicit MdPublisher(PacketSink sink, std::size_t msgs_per_packet = 4,
                         std::size_t retransmit_capacity = 4096)
        : sink_(std::move(sink)),
          msgs_per_packet_(msgs_per_packet),
          retransmit_capacity_(retransmit_capacity) {}

    std::uint64_t next_seq() const noexcept { return next_seq_; }
    std::uint64_t published() const noexcept { return published_; }
    std::uint64_t snapshots() const noexcept { return snapshots_; }
    const Conflator& conflator() const noexcept { return conflator_; }

    // Publish one incremental order update: assign the next sequence number,
    // fold it into the running conflated image, and flush when the batch fills.
    void publish(const WireOrder& o) {
        batch_.push_back(o);
        conflator_.update(o.instrument_id, o);
        ++published_;
        if (batch_.size() >= msgs_per_packet_) flush();
    }

    // Force a partially-filled batch onto the wire (end of burst / timer tick).
    void flush() {
        if (batch_.empty()) return;
        const std::uint64_t seq = next_seq_;
        std::vector<std::uint8_t> buf(kPacketHeaderSize +
                                      batch_.size() * kOrderFrameSize);
        const std::size_t n =
            encode_packet(buf.data(), buf.size(), seq, batch_.data(), batch_.size());
        buf.resize(n);
        next_seq_ += batch_.size();
        sink_(Line::kA, seq, buf.data(), buf.size());  // redundant line A
        sink_(Line::kB, seq, buf.data(), buf.size());  // redundant line B
        store_for_retransmit(seq, std::move(buf));
        batch_.clear();
    }

    // Replay stored packets whose seq lies in [from_seq, to_seq] through the
    // given sink (a reliable unicast channel in production). Returns how many.
    std::size_t request_retransmit(std::uint64_t from_seq, std::uint64_t to_seq,
                                   const PacketSink& out) const {
        std::size_t replayed = 0;
        for (const auto& p : retransmit_) {
            if (p.seq >= from_seq && p.seq <= to_seq) {
                out(Line::kA, p.seq, p.bytes.data(), p.bytes.size());
                ++replayed;
            }
        }
        return replayed;
    }

    // Emit the conflated latest-state image as a single packet, tagged with the
    // sequence it is current as-of (next_seq_ - 1). A late joiner applies this,
    // then follows the live feed from snapshot_seq + 1.
    std::uint64_t publish_snapshot(const PacketSink& out) {
        flush();  // the snapshot must be consistent with all published increments
        const std::uint64_t snap_seq = next_seq_ - 1;
        std::vector<WireOrder> image;
        conflator_.for_each(
            [&](std::uint32_t, const WireOrder& o) { image.push_back(o); });
        std::vector<std::uint8_t> buf(kPacketHeaderSize +
                                      image.size() * kOrderFrameSize);
        const std::size_t n =
            encode_packet(buf.data(), buf.size(), snap_seq, image.data(), image.size());
        buf.resize(n);
        out(Line::kA, snap_seq, buf.data(), buf.size());  // snapshot channel
        ++snapshots_;
        return snap_seq;
    }

private:
    struct Stored { std::uint64_t seq; std::vector<std::uint8_t> bytes; };

    void store_for_retransmit(std::uint64_t seq, std::vector<std::uint8_t> bytes) {
        retransmit_.push_back({seq, std::move(bytes)});
        if (retransmit_.size() > retransmit_capacity_) retransmit_.pop_front();
    }

    PacketSink   sink_;
    std::size_t  msgs_per_packet_;
    std::size_t  retransmit_capacity_;
    std::uint64_t next_seq_  = 1;  // authoritative, 1-based
    std::uint64_t published_ = 0;
    std::uint64_t snapshots_ = 0;
    std::vector<WireOrder>   batch_;
    std::deque<Stored>       retransmit_;
    Conflator                conflator_;
};

}  // namespace femto
