#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <femto/exec_report.hpp>

using namespace femto;

TEST(Report, AssignsPerClientExecSeq) {
    ReportRouter r;
    std::vector<std::uint64_t> seqs1, seqs2;
    r.attach(1, [&](const ExecReport& e) { seqs1.push_back(e.exec_seq); });
    r.attach(2, [&](const ExecReport& e) { seqs2.push_back(e.exec_seq); });
    r.publish(ack_new(1, 1, 10, 0, 5, 0));
    r.publish(fill(1, 1, 10, 0, 100, 5, 0));
    r.publish(ack_new(2, 1, 11, 0, 7, 0));
    ASSERT_EQ(seqs1.size(), 2u);
    EXPECT_EQ(seqs1[0], 1u);
    EXPECT_EQ(seqs1[1], 2u);
    ASSERT_EQ(seqs2.size(), 1u);
    EXPECT_EQ(seqs2[0], 1u);  // per-client numbering is independent
}

TEST(Report, DeliversToOwningClientOnly) {
    ReportRouter r;
    std::size_t c1 = 0, c2 = 0;
    r.attach(1, [&](const ExecReport&) { ++c1; });
    r.attach(2, [&](const ExecReport&) { ++c2; });
    r.publish(ack_new(1, 1, 10, 0, 5, 0));
    r.publish(ack_new(1, 2, 11, 0, 5, 0));
    EXPECT_EQ(c1, 2u);
    EXPECT_EQ(c2, 0u);  // no cross-talk
}

TEST(Report, DropCopySeesEveryReport) {
    std::size_t dc = 0;
    ReportRouter r([&](const ExecReport&) { ++dc; });
    r.attach(1, [](const ExecReport&) {});
    r.attach(2, [](const ExecReport&) {});
    r.publish(ack_new(1, 1, 10, 0, 5, 0));
    r.publish(ack_new(2, 1, 11, 0, 5, 0));
    r.publish(fill(2, 1, 11, 0, 100, 5, 0));
    EXPECT_EQ(dc, 3u);
    EXPECT_EQ(r.published(), 3u);
}

TEST(Report, NotDeliveredWhileDetached) {
    ReportRouter r;
    std::size_t c1 = 0;
    r.attach(1, [&](const ExecReport&) { ++c1; });
    r.publish(ack_new(1, 1, 10, 0, 5, 0));   // delivered live
    r.detach(1);
    r.publish(fill(1, 1, 10, 0, 100, 5, 0)); // buffered, not delivered
    EXPECT_EQ(c1, 1u);
    EXPECT_EQ(r.published(), 2u);
    EXPECT_EQ(r.delivered(), 1u);
}

TEST(Report, ResendReplaysFromSeq) {
    ReportRouter r;
    std::vector<std::uint64_t> got;
    r.attach(1, [&](const ExecReport& e) { got.push_back(e.exec_seq); });
    for (int i = 0; i < 5; ++i) r.publish(ack_new(1, i + 1, 10 + i, 0, 1, 0));
    got.clear();
    const std::size_t n = r.resend(1, 3);
    EXPECT_EQ(n, 3u);
    ASSERT_EQ(got.size(), 3u);
    EXPECT_EQ(got.front(), 3u);
    EXPECT_EQ(got.back(), 5u);
}

TEST(Report, ReconnectRecoversMissed) {
    ReportRouter r;
    std::size_t c1 = 0;
    std::uint64_t last = 0;
    auto sink = [&](const ExecReport& e) { ++c1; last = e.exec_seq; };
    r.attach(1, sink);
    r.publish(ack_new(1, 1, 10, 0, 5, 0));
    r.publish(fill(1, 1, 10, 0, 100, 5, 0));  // delivered: 2 so far
    r.detach(1);
    r.publish(ack_new(1, 2, 11, 0, 5, 0));
    r.publish(fill(1, 2, 11, 0, 100, 5, 0));
    r.publish(ack_new(1, 3, 12, 0, 5, 0));    // 3 buffered while down
    r.attach(1, sink);
    const std::size_t n = r.resend(1, last + 1);
    EXPECT_EQ(n, 3u);
    EXPECT_EQ(c1, 5u);  // recovered everything, converged
}

TEST(Report, ReplayBufferIsBounded) {
    ReportRouter r({}, /*replay_capacity=*/4);
    r.attach(1, [](const ExecReport&) {});
    for (int i = 0; i < 10; ++i) r.publish(ack_new(1, i + 1, 10 + i, 0, 1, 0));
    std::vector<std::uint64_t> got;
    r.attach(1, [&](const ExecReport& e) { got.push_back(e.exec_seq); });
    const std::size_t n = r.resend(1, 1);
    EXPECT_EQ(n, 4u);            // only the last 4 retained
    ASSERT_EQ(got.size(), 4u);
    EXPECT_EQ(got.front(), 7u);  // seqs 7,8,9,10
    EXPECT_EQ(got.back(), 10u);
}

TEST(Report, FillReportCarriesEconomics) {
    const ExecReport n = ack_new(1, 1, 10, 3, 500, 0);
    EXPECT_EQ(n.type, ExecType::kNew);
    EXPECT_EQ(n.leaves_qty, 500u);
    EXPECT_EQ(n.cum_qty, 0u);
    const ExecReport f = fill(1, 1, 10, 3, 10000, 500, 0);
    EXPECT_EQ(f.type, ExecType::kFill);
    EXPECT_EQ(f.last_px_ticks, 10000);
    EXPECT_EQ(f.last_qty, 500u);
    EXPECT_EQ(f.leaves_qty, 0u);
    EXPECT_EQ(f.cum_qty, 500u);
}
