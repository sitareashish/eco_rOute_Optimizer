#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <femto/lifecycle.hpp>

using namespace femto;

TEST(Lifecycle, OpenEmitsNewAck) {
    std::vector<ExecReport> out;
    OrderLifecycle lc([&](const ExecReport& r) { out.push_back(r); });
    EXPECT_EQ(lc.open(1, 7, 1, 0, 100, 0, 10, 0), LcStatus::kOk);
    const auto* o = lc.find(1);
    ASSERT_NE(o, nullptr);
    EXPECT_EQ(o->state, OrderState::kNew);
    EXPECT_EQ(o->leaves_qty, 10u);
    EXPECT_EQ(o->cum_qty, 0u);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].type, ExecType::kNew);
}

TEST(Lifecycle, FullFillReachesFilled) {
    std::vector<ExecReport> out;
    OrderLifecycle lc([&](const ExecReport& r) { out.push_back(r); });
    lc.open(1, 7, 1, 0, 100, 0, 10, 0);
    EXPECT_EQ(lc.fill(1, 100, 10, 0), LcStatus::kOk);
    const auto* o = lc.find(1);
    ASSERT_NE(o, nullptr);
    EXPECT_EQ(o->state, OrderState::kFilled);
    EXPECT_EQ(o->leaves_qty, 0u);
    EXPECT_EQ(o->cum_qty, 10u);
    ASSERT_EQ(out.size(), 2u);
    EXPECT_EQ(out.back().type, ExecType::kFill);
}

TEST(Lifecycle, PartialThenFullFill) {
    std::vector<ExecReport> out;
    OrderLifecycle lc([&](const ExecReport& r) { out.push_back(r); });
    lc.open(1, 7, 1, 0, 100, 0, 10, 0);
    EXPECT_EQ(lc.fill(1, 100, 4, 0), LcStatus::kOk);
    EXPECT_EQ(lc.find(1)->state, OrderState::kPartiallyFilled);
    EXPECT_EQ(lc.find(1)->leaves_qty, 6u);
    EXPECT_EQ(out.back().type, ExecType::kPartialFill);
    EXPECT_EQ(lc.fill(1, 100, 6, 0), LcStatus::kOk);
    EXPECT_EQ(lc.find(1)->state, OrderState::kFilled);
    EXPECT_EQ(out.back().type, ExecType::kFill);
    EXPECT_EQ(out.back().cum_qty, 10u);
}

TEST(Lifecycle, RejectsOverfill) {
    OrderLifecycle lc;
    lc.open(1, 7, 1, 0, 100, 0, 10, 0);
    EXPECT_EQ(lc.fill(1, 100, 11, 0), LcStatus::kRejOverfill);
    EXPECT_EQ(lc.find(1)->state, OrderState::kNew);  // unchanged
    EXPECT_EQ(lc.find(1)->leaves_qty, 10u);
}

TEST(Lifecycle, RejectsActionOnTerminal) {
    OrderLifecycle lc;
    lc.open(1, 7, 1, 0, 100, 0, 10, 0);
    lc.fill(1, 100, 10, 0);  // -> Filled (terminal)
    EXPECT_EQ(lc.fill(1, 100, 1, 0), LcStatus::kRejTerminal);
    EXPECT_EQ(lc.cancel(1, 0), LcStatus::kRejTerminal);
    EXPECT_EQ(lc.replace(1, 2, 100, 20, 0), LcStatus::kRejTerminal);
    EXPECT_EQ(lc.find(2), nullptr);  // no order minted by the rejected replace
}

TEST(Lifecycle, CancelPreservesCum) {
    std::vector<ExecReport> out;
    OrderLifecycle lc([&](const ExecReport& r) { out.push_back(r); });
    lc.open(1, 7, 1, 0, 100, 0, 10, 0);
    lc.fill(1, 100, 4, 0);
    EXPECT_EQ(lc.cancel(1, 0), LcStatus::kOk);
    const auto* o = lc.find(1);
    EXPECT_EQ(o->state, OrderState::kCanceled);
    EXPECT_EQ(o->leaves_qty, 0u);
    EXPECT_EQ(o->cum_qty, 4u);  // prior fills are permanent
    EXPECT_EQ(out.back().type, ExecType::kCanceled);
}

TEST(Lifecycle, ReplacePreservesCumAndSupersedes) {
    std::vector<ExecReport> out;
    OrderLifecycle lc([&](const ExecReport& r) { out.push_back(r); });
    lc.open(1, 7, 1, 0, 100, 0, 10, 0);
    lc.fill(1, 100, 4, 0);                       // cum 4
    EXPECT_EQ(lc.replace(1, 2, 101, 20, 0), LcStatus::kOk);
    EXPECT_EQ(lc.find(1)->state, OrderState::kReplaced);
    const auto* n = lc.find(2);
    ASSERT_NE(n, nullptr);
    EXPECT_EQ(n->cum_qty, 4u);
    EXPECT_EQ(n->leaves_qty, 16u);               // 20 - 4
    EXPECT_EQ(n->state, OrderState::kPartiallyFilled);
    // a replacement qty must exceed what's already filled
    lc.open(5, 7, 2, 0, 100, 0, 10, 0);
    lc.fill(5, 100, 8, 0);
    EXPECT_EQ(lc.replace(5, 6, 100, 8, 0), LcStatus::kRejReplaceQty);
}

TEST(Lifecycle, RejectsUnknownAndDuplicate) {
    OrderLifecycle lc;
    EXPECT_EQ(lc.cancel(999, 0), LcStatus::kRejUnknownOrder);
    EXPECT_EQ(lc.fill(999, 100, 1, 0), LcStatus::kRejUnknownOrder);
    EXPECT_EQ(lc.open(1, 7, 1, 0, 100, 0, 10, 0), LcStatus::kOk);
    EXPECT_EQ(lc.open(1, 7, 2, 0, 100, 0, 10, 0), LcStatus::kRejDuplicateId);
}
