#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

#include <gtest/gtest.h>

#include <femto/snapshot.hpp>
#include <femto/snapshot_book.hpp>

using namespace femto;

namespace {
std::string tmp_path(const char* name) {
    return (std::filesystem::temp_directory_path() / name).string();
}
std::vector<RestingOrder> sample() {
    return {
        RestingOrder{1, 10000, 5, 0, 0},
        RestingOrder{2, 10001, 7, 1, 0},
        RestingOrder{3, 9999, 3, 0, 0},
    };
}
}  // namespace

TEST(Snapshot, SaveLoadRoundTrip) {
    const std::string p = tmp_path("femto_snap_rt.snap");
    SnapshotStore<RestingOrder>::save(p, 42, sample());

    std::uint64_t             seq = 0;
    std::vector<RestingOrder> got;
    ASSERT_TRUE(SnapshotStore<RestingOrder>::load(p, seq, got));
    EXPECT_EQ(seq, 42u);
    ASSERT_EQ(got.size(), 3u);
    EXPECT_EQ(got[0].id, 1u);
    EXPECT_EQ(got[1].price, 10001u);
    EXPECT_EQ(got[2].qty, 3u);
}

TEST(Snapshot, EmptyImageRoundTrips) {
    const std::string p = tmp_path("femto_snap_empty.snap");
    SnapshotStore<RestingOrder>::save(p, 7, {});
    std::uint64_t             seq = 0;
    std::vector<RestingOrder> got{RestingOrder{}};  // non-empty -> must be reset
    ASSERT_TRUE(SnapshotStore<RestingOrder>::load(p, seq, got));
    EXPECT_EQ(seq, 7u);
    EXPECT_EQ(got.size(), 0u);
}

TEST(Snapshot, MissingFileReturnsFalse) {
    const std::string p = tmp_path("femto_snap_absent.snap");
    std::filesystem::remove(p);
    std::uint64_t             seq = 0;
    std::vector<RestingOrder> got;
    EXPECT_FALSE(SnapshotStore<RestingOrder>::load(p, seq, got));
}

TEST(Snapshot, CorruptPayloadRejected) {
    const std::string p = tmp_path("femto_snap_corrupt.snap");
    SnapshotStore<RestingOrder>::save(p, 99, sample());

    // Flip a byte inside the payload region (just past the 40-byte header).
    const int fd = ::open(p.c_str(), O_RDWR);
    ASSERT_GE(fd, 0);
    const off_t pos = static_cast<off_t>(sizeof(SnapshotHeader) + 4);
    char        b   = 0;
    ASSERT_EQ(::pread(fd, &b, 1, pos), 1);
    b = static_cast<char>(b ^ 0xFF);
    ASSERT_EQ(::pwrite(fd, &b, 1, pos), 1);
    ::close(fd);

    std::uint64_t             seq = 0;
    std::vector<RestingOrder> got;
    EXPECT_FALSE(SnapshotStore<RestingOrder>::load(p, seq, got));
}
