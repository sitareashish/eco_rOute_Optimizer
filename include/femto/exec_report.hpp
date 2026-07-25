#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <utility>

namespace femto {

enum class ExecType : std::uint8_t {
    kNew,          // order accepted and resting / working
    kPartialFill,  // partially filled, still has leaves
    kFill,         // fully filled
    kCanceled,     // order canceled
    kRejected,     // order rejected downstream of the gateway
    kReplaced,     // Day 18: order superseded by a cancel/replace
};

// One execution report: the private, per-order confirmation sent to the owner.
// Invariant across an order's life: cum_qty + leaves_qty == original_qty.
struct ExecReport {
    std::uint64_t exec_seq          = 0;  // per-client, assigned by the router
    std::uint32_t client_id         = 0;
    std::uint64_t client_seq        = 0;  // ties back to the originating request
    std::uint64_t exchange_order_id = 0;
    std::uint32_t instrument_id     = 0;
    ExecType      type              = ExecType::kNew;
    std::int64_t  last_px_ticks     = 0;  // price of this fill (0 if n/a)
    std::uint32_t last_qty          = 0;  // qty of this event
    std::uint32_t leaves_qty        = 0;  // remaining open qty
    std::uint32_t cum_qty           = 0;  // cumulative filled qty
    std::uint64_t ts_ns             = 0;
};

// Factory: the "your order is live" acknowledgement (nothing filled yet).
inline ExecReport ack_new(std::uint32_t client_id, std::uint64_t client_seq,
                          std::uint64_t oid, std::uint32_t instrument,
                          std::uint32_t qty, std::uint64_t ts) noexcept {
    ExecReport r{};
    r.client_id = client_id;
    r.client_seq = client_seq;
    r.exchange_order_id = oid;
    r.instrument_id = instrument;
    r.type = ExecType::kNew;
    r.leaves_qty = qty;
    r.ts_ns = ts;
    return r;
}

// Factory: a full fill (leaves -> 0, cum -> qty).
inline ExecReport fill(std::uint32_t client_id, std::uint64_t client_seq,
                       std::uint64_t oid, std::uint32_t instrument,
                       std::int64_t px, std::uint32_t qty, std::uint64_t ts) noexcept {
    ExecReport r{};
    r.client_id = client_id;
    r.client_seq = client_seq;
    r.exchange_order_id = oid;
    r.instrument_id = instrument;
    r.type = ExecType::kFill;
    r.last_px_ticks = px;
    r.last_qty = qty;
    r.leaves_qty = 0;
    r.cum_qty = qty;
    r.ts_ns = ts;
    return r;
}

// Private per-client execution feed with a drop-copy tap. The reliable, private
// mirror of the Day 15 publisher: every report is stamped with a per-client
// sequence, buffered for replay, delivered to the owning client only, and
// copied to a supervisory drop-copy consumer.
class ReportRouter {
public:
    using ReportSink = std::function<void(const ExecReport&)>;

    explicit ReportRouter(ReportSink dropcopy = {}, std::size_t replay_capacity = 4096)
        : dropcopy_(std::move(dropcopy)), replay_capacity_(replay_capacity) {}

    // A client connects or RECONNECTS: register its private sink. Server-side
    // sequence and replay history are preserved across reconnects.
    void attach(std::uint32_t client_id, ReportSink sink) {
        Session& s = sessions_[client_id];
        s.sink = std::move(sink);
        s.connected = true;
    }
    void detach(std::uint32_t client_id) {
        auto it = sessions_.find(client_id);
        if (it != sessions_.end()) it->second.connected = false;
    }

    // Publish a matcher-generated report: stamp the per-client exec_seq, buffer
    // for replay, deliver live if connected, and always copy to drop-copy.
    ExecReport publish(ExecReport r) {
        Session& s = sessions_[r.client_id];
        r.exec_seq = s.next_exec_seq++;
        s.replay.push_back(r);
        if (s.replay.size() > replay_capacity_) s.replay.pop_front();
        ++published_;
        if (s.connected && s.sink) { s.sink(r); ++delivered_; }
        if (dropcopy_) dropcopy_(r);  // the audit trail is always complete
        return r;
    }

    // A reconnecting client asks for everything from from_seq onward. Replays
    // through the client's current sink; returns how many reports were resent.
    std::size_t resend(std::uint32_t client_id, std::uint64_t from_seq) {
        auto it = sessions_.find(client_id);
        if (it == sessions_.end()) return 0;
        Session& s = it->second;
        std::size_t n = 0;
        for (const auto& r : s.replay) {
            if (r.exec_seq >= from_seq) {
                if (s.sink) s.sink(r);
                ++n;
                ++resent_;
            }
        }
        return n;
    }

    std::uint64_t next_exec_seq(std::uint32_t client_id) { return sessions_[client_id].next_exec_seq; }
    std::uint64_t published() const noexcept { return published_; }
    std::uint64_t delivered() const noexcept { return delivered_; }
    std::uint64_t resent()    const noexcept { return resent_; }

private:
    struct Session {
        ReportSink             sink;
        bool                   connected     = false;
        std::uint64_t          next_exec_seq = 1;
        std::deque<ExecReport> replay;
    };

    ReportSink    dropcopy_;
    std::size_t   replay_capacity_;
    std::uint64_t published_ = 0;
    std::uint64_t delivered_ = 0;
    std::uint64_t resent_    = 0;
    std::map<std::uint32_t, Session> sessions_;
};

}  // namespace femto
