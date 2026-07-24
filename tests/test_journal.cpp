#include <cstdint>
#include <filesystem>
#include <string>

#include <gtest/gtest.h>

#include <femto/journal.hpp>

using namespace femto;

namespace {
struct Payload {
    std::uint64_t a;
    std::uint64_t b;
};
std::string tmp_path(const char* name) {
    return (std::filesystem::temp_directory_path() / name).string();
}
}  // namespace

TEST(Journal, AppendAndReadBack) {
    const std::string p = tmp_path("femto_j_readback.wal");
    {
        Journal<Payload> j{p, 8};
        for (std::uint64_t i = 0; i < 5; ++i)
            j.append(i + 1, Payload{i, i * 10});
        EXPECT_EQ(j.count(), 5u);
        j.sync();
    }
    JournalReader<Payload> r{p};
    ASSERT_EQ(r.recover_count(), 5u);
    for (std::size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(r[i].seq, i + 1);
        EXPECT_EQ(r[i].payload.a, i);
        EXPECT_EQ(r[i].payload.b, i * 10);
    }
}

TEST(Journal, ChecksumMatchesCleanRecord) {
    const std::string p = tmp_path("femto_j_crc.wal");
    Journal<Payload> j{p, 4};
    j.append(1, Payload{42, 43});
    JournalReader<Payload> r{p};
    const auto&         rec = r[0];
    const std::uint64_t crc =
        fnv1a(&rec.seq, sizeof(rec.seq) + sizeof(rec.payload));
    EXPECT_EQ(crc, rec.checksum);
}

TEST(Journal, ChecksumDetectsCorruption) {
    JournalRecord<Payload> rec{};
    rec.seq      = 1;
    rec.payload  = Payload{7, 8};
    rec.checksum = fnv1a(&rec.seq, sizeof(rec.seq) + sizeof(rec.payload));
    rec.payload.a = 999;  // torn write / bit rot after the checksum was taken
    const std::uint64_t crc =
        fnv1a(&rec.seq, sizeof(rec.seq) + sizeof(rec.payload));
    EXPECT_NE(crc, rec.checksum);
}

TEST(Journal, RecoverStopsAtFirstEmptySlot) {
    const std::string p = tmp_path("femto_j_recover.wal");
    {
        Journal<Payload> j{p, 16};  // 16 slots...
        j.append(1, Payload{1, 1});
        j.append(2, Payload{2, 2});
        j.append(3, Payload{3, 3});  // ...only 3 written
        j.sync();
    }
    JournalReader<Payload> r{p};
    EXPECT_EQ(r.capacity(), 16u);
    EXPECT_EQ(r.recover_count(), 3u);
}
