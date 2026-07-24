#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <femto/gateway.hpp>
#include <femto/wire.hpp>

using namespace femto;

namespace {
ClientOrder ord(std::uint32_t client, std::uint64_t seq) {
    ClientOrder c{};
    c.client_id     = client;
    c.client_seq    = seq;
    c.instrument_id = 1;
    c.price_ticks   = 100;
    c.qty           = 10;
    c.side          = 0;
    c.order_type    = 0;
    c.tif           = 0;
    c.client_ts_ns  = seq;
    return c;
}
}  // namespace

TEST(Gateway, RejectsUnauthenticated) {
    std::vector<WireOrder> out;
    OrderGateway gw([&](const WireOrder& w) { out.push_back(w); });
    const GwResult r = gw.submit(ord(1, 1));  // never logged on
    EXPECT_EQ(r.status, GwStatus::kRejectedAuth);
    EXPECT_TRUE(out.empty());
}

TEST(Gateway, AcceptsAndForwardsInOrder) {
    std::vector<WireOrder> out;
    OrderGateway gw([&](const WireOrder& w) { out.push_back(w); });
    gw.logon(1);
    for (std::uint64_t j = 1; j <= 3; ++j) {
        const GwResult r = gw.submit(ord(1, j));
        EXPECT_EQ(r.status, GwStatus::kAccepted);
    }
    ASSERT_EQ(out.size(), 3u);
    EXPECT_LT(out[0].order_id, out[1].order_id);
    EXPECT_LT(out[1].order_id, out[2].order_id);
}

TEST(Gateway, DuplicateIsIdempotent) {
    std::vector<WireOrder> out;
    OrderGateway gw([&](const WireOrder& w) { out.push_back(w); });
    gw.logon(1);
    const GwResult first = gw.submit(ord(1, 1));
    ASSERT_EQ(first.status, GwStatus::kAccepted);
    const GwResult again = gw.submit(ord(1, 1));  // the resend
    EXPECT_EQ(again.status, GwStatus::kDuplicate);
    EXPECT_EQ(again.exchange_order_id, first.exchange_order_id);  // same booking
    EXPECT_EQ(out.size(), 1u);                                    // NOT re-forwarded
}

TEST(Gateway, RejectsSequenceGap) {
    std::vector<WireOrder> out;
    OrderGateway gw([&](const WireOrder& w) { out.push_back(w); });
    gw.logon(1);
    EXPECT_EQ(gw.submit(ord(1, 1)).status, GwStatus::kAccepted);
    const GwResult gap = gw.submit(ord(1, 3));  // seq 2 skipped
    EXPECT_EQ(gap.status, GwStatus::kRejectedSeqGap);
    EXPECT_EQ(out.size(), 1u);
    EXPECT_EQ(gw.submit(ord(1, 2)).status, GwStatus::kAccepted);  // resume in order
}

TEST(Gateway, RejectsInvalidOrder) {
    std::vector<WireOrder> out;
    OrderGateway gw([&](const WireOrder& w) { out.push_back(w); });
    gw.logon(1);
    ClientOrder bad = ord(1, 1); bad.qty = 0;
    EXPECT_EQ(gw.submit(bad).status, GwStatus::kRejectedValidation);
    EXPECT_TRUE(out.empty());
    EXPECT_EQ(gw.submit(ord(1, 2)).status, GwStatus::kAccepted);  // seq advanced past bad one
}

TEST(Gateway, EnforcesRateLimit) {
    std::vector<WireOrder> out;
    OrderGateway gw([&](const WireOrder& w) { out.push_back(w); }, RiskLimits{}, /*rate_capacity=*/2);
    gw.logon(1);
    EXPECT_EQ(gw.submit(ord(1, 1)).status, GwStatus::kAccepted);
    EXPECT_EQ(gw.submit(ord(1, 2)).status, GwStatus::kAccepted);
    EXPECT_EQ(gw.submit(ord(1, 3)).status, GwStatus::kRejectedThrottle);
    gw.replenish();
    EXPECT_EQ(gw.submit(ord(1, 4)).status, GwStatus::kAccepted);  // tokens refilled
}

TEST(Gateway, EnforcesRiskLimits) {
    std::vector<WireOrder> out;
    RiskLimits r; r.max_order_qty = 100; r.max_notional_ticks = 100'000;
    OrderGateway gw([&](const WireOrder& w) { out.push_back(w); }, r, /*rate_capacity=*/100);
    gw.logon(1);
    ClientOrder tooBig = ord(1, 1); tooBig.qty = 1'000;      // > max_order_qty
    EXPECT_EQ(gw.submit(tooBig).status, GwStatus::kRejectedRisk);
    ClientOrder tooRich = ord(1, 2); tooRich.qty = 50; tooRich.price_ticks = 10'000;  // 500k notional
    EXPECT_EQ(gw.submit(tooRich).status, GwStatus::kRejectedRisk);
    EXPECT_TRUE(out.empty());
}

TEST(Gateway, RejectionIsCachedForReplay) {
    std::vector<WireOrder> out;
    OrderGateway gw([&](const WireOrder& w) { out.push_back(w); });
    gw.logon(1);
    ClientOrder bad = ord(1, 1); bad.qty = 0;
    EXPECT_EQ(gw.submit(bad).status, GwStatus::kRejectedValidation);
    EXPECT_EQ(gw.submit(bad).status, GwStatus::kDuplicate);  // resend of the bad one -> replay
    EXPECT_EQ(gw.submit(ord(1, 2)).status, GwStatus::kAccepted);
    EXPECT_EQ(out.size(), 1u);
}
