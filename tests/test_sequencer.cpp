#include <cstdint>
#include <filesystem>
#include <string>

#include <gtest/gtest.h>

#include <femto/journal.hpp>
#include <femto/sequencer.hpp>

using namespace femto;

namespace {
struct Ev {
    std::uint64_t id;
};
std::string tmp_path(const char* name) {
    return (std::filesystem::temp_directory_path() / name).string();
}
}  // namespace

TEST(Sequencer, AssignsMonotonicSeq) {
    Journal<Ev>   j{tmp_path("femto_seq_mono.wal"), 8};
    Sequencer<Ev> s{j};
    EXPECT_EQ(s.accept(Ev{100}), 1u);
    EXPECT_EQ(s.accept(Ev{200}), 2u);
    EXPECT_EQ(s.accept(Ev{300}), 3u);
    EXPECT_EQ(s.sequenced(), 3u);
    EXPECT_EQ(j.count(), 3u);
}

TEST(SequenceGate, AcceptsInOrderRejectsGapsAndDupes) {
    SequenceGate g;
    EXPECT_TRUE(g.accept(1));
    EXPECT_TRUE(g.accept(2));
    EXPECT_FALSE(g.accept(2));  // duplicate
    EXPECT_FALSE(g.accept(4));  // gap (expected 3)
    EXPECT_TRUE(g.accept(3));   // the awaited 3
    EXPECT_EQ(g.expected(), 4u);
}

TEST(Sequencer, JournalRoundTripsSequencedEvents) {
    const std::string p = tmp_path("femto_seq_rt.wal");
    {
        Journal<Ev>   j{p, 8};
        Sequencer<Ev> s{j};
        for (std::uint64_t i = 0; i < 4; ++i) s.accept(Ev{i * 7});
        j.sync();
    }
    JournalReader<Ev> r{p};
    ASSERT_EQ(r.recover_count(), 4u);
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_EQ(r[i].seq, i + 1);
        EXPECT_EQ(r[i].payload.id, i * 7);
    }
}
