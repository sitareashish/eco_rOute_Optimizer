#pragma once

#include <cstdint>

#include <femto/journal.hpp>

namespace femto {

// The single point that assigns a strictly increasing total order and durably
// records every accepted event *before* it reaches the matcher.
template <typename Event>
class Sequencer {
public:
    explicit Sequencer(Journal<Event>& journal) : journal_(journal) {}

    // Stamp the next sequence number, journal the event, return the seq.
    std::uint64_t accept(const Event& ev) noexcept {
        const std::uint64_t seq = next_seq_++;
        journal_.append(seq, ev);
        return seq;
    }

    std::uint64_t sequenced() const noexcept { return next_seq_ - 1; }

private:
    Journal<Event>& journal_;
    std::uint64_t   next_seq_ = 1;  // 1-based; 0 is reserved for "empty slot"
};

// Rejects duplicate or out-of-order sequence numbers on ingress / replay.
class SequenceGate {
public:
    // True iff seq is exactly the next expected value.
    bool accept(std::uint64_t seq) noexcept {
        if (seq != expected_) return false;
        ++expected_;
        return true;
    }
    std::uint64_t expected() const noexcept { return expected_; }

private:
    std::uint64_t expected_ = 1;
};

}  // namespace femto
