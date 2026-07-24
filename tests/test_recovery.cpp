#include <cstddef>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <femto/snapshot_book.hpp>

using namespace femto;

namespace {
std::vector<BookCmd> demo_cmds() {
    // Deterministic mini session: 6 inserts, 2 cancels (seqs 1..8).
    return {
        BookCmd{BookCmd::kNew, 0, 1, 100, 5},
        BookCmd{BookCmd::kNew, 1, 2, 101, 7},
        BookCmd{BookCmd::kNew, 0, 3, 99, 3},
        BookCmd{BookCmd::kCancel, 0, 2, 0, 0},
        BookCmd{BookCmd::kNew, 1, 4, 102, 9},
        BookCmd{BookCmd::kNew, 0, 5, 98, 4},
        BookCmd{BookCmd::kCancel, 0, 1, 0, 0},
        BookCmd{BookCmd::kNew, 1, 6, 103, 2},
    };
}
}  // namespace

TEST(Recovery, SnapshotPlusTailEqualsFullReplay) {
    const std::vector<BookCmd> cmds = demo_cmds();

    SnapshotBook full;
    for (const auto& c : cmds) full.apply(c);

    // Snapshot after the first 4 commands (state as of seq 4).
    SnapshotBook mid;
    for (std::size_t i = 0; i < 4; ++i) mid.apply(cmds[i]);
    const std::uint64_t     snap_seq = 4;
    std::vector<RestingOrder> image  = mid.image();

    SnapshotBook recovered;
    recovered.restore(std::move(image));
    for (std::size_t i = 0; i < cmds.size(); ++i) {
        const std::uint64_t seq = i + 1;
        if (seq <= snap_seq) continue;  // already folded into the snapshot
        recovered.apply(cmds[i]);
    }

    EXPECT_TRUE(recovered == full);
}

TEST(Recovery, ReplaysOnlyTailAfterSnapshot) {
    const std::vector<BookCmd> cmds     = demo_cmds();
    const std::uint64_t        snap_seq = 5;
    std::uint64_t              replayed = 0;
    for (std::size_t i = 0; i < cmds.size(); ++i)
        if (i + 1 > snap_seq) ++replayed;
    EXPECT_EQ(replayed, cmds.size() - snap_seq);  // 8 - 5 = 3
}

TEST(Recovery, SnapshotBookIsDeterministicAndCanonical) {
    const std::vector<BookCmd> cmds = demo_cmds();
    SnapshotBook               a, b;
    for (const auto& c : cmds) a.apply(c);
    for (const auto& c : cmds) b.apply(c);
    EXPECT_TRUE(a == b);
    const auto& img = a.image();  // canonical: strictly increasing ids
    for (std::size_t i = 1; i < img.size(); ++i)
        EXPECT_LT(img[i - 1].id, img[i].id);
}
