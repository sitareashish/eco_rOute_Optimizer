#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <utility>

#include <femto/wire.hpp>

namespace femto {

// ---- inbound client request --------------------------------------
// What a client session submits. client_seq is the client's own monotonic
// per-session counter; the pair (client_id, client_seq) is the idempotency key.
struct ClientOrder {
    std::uint32_t client_id;
    std::uint64_t client_seq;
    std::uint32_t instrument_id;
    std::int64_t  price_ticks;
    std::uint32_t qty;
    std::uint8_t  side;        // 0 = buy, 1 = sell
    std::uint8_t  order_type;  // 0 = limit, 1 = market
    std::uint8_t  tif;         // 0 = GTC, 1 = IOC, 2 = FOK
    std::uint64_t client_ts_ns;
};

enum class GwStatus : std::uint8_t {
    kAccepted,             // validated, risk-checked, forwarded to the sequencer
    kDuplicate,            // seq < expected: idempotent replay of a prior result
    kRejectedAuth,         // session not logged on
    kRejectedSeqGap,       // seq > expected: client must resend in order
    kRejectedValidation,   // malformed fields
    kRejectedRisk,         // exceeded a risk limit
    kRejectedThrottle,     // exceeded the rate limit
};

struct GwResult {
    GwStatus      status = GwStatus::kRejectedValidation;
    std::uint64_t exchange_order_id = 0;  // assigned iff accepted
};

struct RiskLimits {
    std::uint32_t max_order_qty      = 10'000;
    std::int64_t  max_notional_ticks = 100'000'000;  // price_ticks * qty
    std::uint32_t max_open_orders    = 1'000;         // per client
};

struct GwStats {
    std::uint64_t received       = 0;
    std::uint64_t forwarded      = 0;  // == accepted
    std::uint64_t duplicates     = 0;
    std::uint64_t seq_gaps       = 0;
    std::uint64_t rej_auth       = 0;
    std::uint64_t rej_validation = 0;
    std::uint64_t rej_risk       = 0;
    std::uint64_t rej_throttle   = 0;
};

// The exchange's front door. Turns an untrusted client request stream into a
// clean, authenticated, de-duplicated, validated, risk-checked command stream.
class OrderGateway {
public:
    using CommandSink = std::function<void(const WireOrder&)>;

    explicit OrderGateway(CommandSink sink, RiskLimits risk = {},
                          std::uint32_t rate_capacity = 100)
        : sink_(std::move(sink)), risk_(risk), rate_capacity_(rate_capacity) {}

    // ---- session lifecycle ----
    void logon(std::uint32_t client_id) {
        Session& s = sessions_[client_id];
        s.authenticated = true;
        s.next_seq      = 1;
        s.tokens        = rate_capacity_;
        s.open_orders   = 0;
        s.seen.clear();
    }
    void logout(std::uint32_t client_id) {
        auto it = sessions_.find(client_id);
        if (it != sessions_.end()) it->second.authenticated = false;
    }

    // Refill every session's rate-limit tokens (call once per time window).
    void replenish() { for (auto& [id, s] : sessions_) s.tokens = rate_capacity_; }

    // A fill/cancel frees one of the client's open-order slots.
    void on_order_complete(std::uint32_t client_id) {
        auto it = sessions_.find(client_id);
        if (it != sessions_.end() && it->second.open_orders > 0) --it->second.open_orders;
    }

    const GwStats& stats() const noexcept { return stats_; }

    // ---- the hot path ----
    GwResult submit(const ClientOrder& c) {
        ++stats_.received;

        auto it = sessions_.find(c.client_id);
        if (it == sessions_.end() || !it->second.authenticated) {
            ++stats_.rej_auth;
            return {GwStatus::kRejectedAuth, 0};
        }
        Session& s = it->second;

        // Idempotency / ordering: the same three-way compare as the feed handler.
        if (c.client_seq < s.next_seq) {          // duplicate / replay
            ++stats_.duplicates;
            const auto cached = s.seen.find(c.client_seq);
            GwResult r = (cached != s.seen.end()) ? cached->second : GwResult{};
            r.status = GwStatus::kDuplicate;      // same order id, flagged as replay
            return r;
        }
        if (c.client_seq > s.next_seq) {          // gap: a client message was lost
            ++stats_.seq_gaps;
            return {GwStatus::kRejectedSeqGap, 0};
        }

        // In order: this sequence number is consumed regardless of outcome.
        GwResult result;
        if (!validate(c)) {
            ++stats_.rej_validation;
            result = {GwStatus::kRejectedValidation, 0};
        } else if (s.tokens == 0) {
            ++stats_.rej_throttle;
            result = {GwStatus::kRejectedThrottle, 0};
        } else if (!risk_ok(s, c)) {
            ++stats_.rej_risk;
            result = {GwStatus::kRejectedRisk, 0};
        } else {
            --s.tokens;
            ++s.open_orders;
            const std::uint64_t oid = next_order_id_++;
            sink_(to_wire(c, oid));
            ++stats_.forwarded;
            result = {GwStatus::kAccepted, oid};
        }
        s.seen[c.client_seq] = result;  // cache so a resend replays this outcome
        ++s.next_seq;
        return result;
    }

private:
    struct Session {
        bool          authenticated = false;
        std::uint64_t next_seq      = 1;
        std::uint32_t tokens        = 0;
        std::uint32_t open_orders   = 0;
        std::map<std::uint64_t, GwResult> seen;  // client_seq -> outcome
    };

    bool validate(const ClientOrder& c) const noexcept {
        if (c.qty == 0) return false;
        if (c.side > 1) return false;
        if (c.order_type > 1) return false;
        if (c.tif > 2) return false;
        if (c.order_type == 0 && c.price_ticks <= 0) return false;  // limit needs a price
        return true;
    }

    bool risk_ok(const Session& s, const ClientOrder& c) const noexcept {
        if (c.qty > risk_.max_order_qty) return false;
        const std::int64_t notional =
            c.price_ticks * static_cast<std::int64_t>(c.qty);
        if (notional > risk_.max_notional_ticks) return false;
        if (s.open_orders >= risk_.max_open_orders) return false;
        return true;
    }

    static WireOrder to_wire(const ClientOrder& c, std::uint64_t oid) noexcept {
        WireOrder w{};
        w.order_id      = oid;
        w.instrument_id = c.instrument_id;
        w.price_ticks   = c.price_ticks;
        w.qty           = c.qty;
        w.side          = c.side;
        w.order_type    = c.order_type;
        w.tif           = c.tif;
        w.client_ts_ns  = c.client_ts_ns;
        return w;
    }

    CommandSink   sink_;
    RiskLimits    risk_;
    std::uint32_t rate_capacity_;
    std::uint64_t next_order_id_ = 1;  // exchange-assigned, monotonic
    std::map<std::uint32_t, Session> sessions_;
    GwStats       stats_;
};

}  // namespace femto
