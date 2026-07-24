#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <femto/journal.hpp>  // reuse fnv1a

namespace femto {

// Fixed 40-byte snapshot header. A snapshot is "state as of seq", so recovery
// replays only journal records with seq > seq.
struct SnapshotHeader {
    std::uint64_t magic;     // format id
    std::uint64_t version;   // schema version
    std::uint64_t seq;       // highest seq folded into this image
    std::uint64_t count;     // number of records that follow
    std::uint64_t checksum;  // fnv1a over the record array
};

template <typename Record>
class SnapshotStore {
public:
    static constexpr std::uint64_t kMagic   = 0x464D544F534E4150ULL;  // FMTOSNAP
    static constexpr std::uint64_t kVersion = 1;

    // Atomic publish: write a temp file, fsync it, then rename onto the target.
    // A crash mid-write can never corrupt the previous good snapshot.
    static void save(const std::string& path, std::uint64_t seq,
                     const std::vector<Record>& records) {
        const std::string tmp = path + ".tmp";
        const int fd = ::open(tmp.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) throw std::runtime_error("snapshot: open tmp failed");

        SnapshotHeader h{};
        h.magic    = kMagic;
        h.version  = kVersion;
        h.seq      = seq;
        h.count    = records.size();
        h.checksum = records.empty()
                         ? 0
                         : fnv1a(records.data(), records.size() * sizeof(Record));

        write_all(fd, &h, sizeof(h));
        if (!records.empty())
            write_all(fd, records.data(), records.size() * sizeof(Record));
        ::fsync(fd);
        ::close(fd);
        if (::rename(tmp.c_str(), path.c_str()) != 0)
            throw std::runtime_error("snapshot: rename failed");
    }

    // Load + validate. Returns false on missing / foreign / corrupt file, so
    // the caller can fall back to a full replay from seq 1.
    static bool load(const std::string& path, std::uint64_t& seq_out,
                     std::vector<Record>& records_out) {
        const int fd = ::open(path.c_str(), O_RDONLY);
        if (fd < 0) return false;
        SnapshotHeader h{};
        if (!read_all(fd, &h, sizeof(h))) { ::close(fd); return false; }
        if (h.magic != kMagic || h.version != kVersion) {
            ::close(fd);
            return false;
        }
        std::vector<Record> recs(h.count);
        if (h.count && !read_all(fd, recs.data(), h.count * sizeof(Record))) {
            ::close(fd);
            return false;
        }
        ::close(fd);
        const std::uint64_t crc =
            h.count ? fnv1a(recs.data(), h.count * sizeof(Record)) : 0;
        if (crc != h.checksum) return false;  // torn / corrupt image
        seq_out     = h.seq;
        records_out = std::move(recs);
        return true;
    }

private:
    static void write_all(int fd, const void* p, std::size_t n) {
        const char* c   = static_cast<const char*>(p);
        std::size_t off = 0;
        while (off < n) {
            const ssize_t w = ::write(fd, c + off, n - off);
            if (w <= 0) throw std::runtime_error("snapshot: write failed");
            off += static_cast<std::size_t>(w);
        }
    }
    static bool read_all(int fd, void* p, std::size_t n) {
        char*       c   = static_cast<char*>(p);
        std::size_t off = 0;
        while (off < n) {
            const ssize_t r = ::read(fd, c + off, n - off);
            if (r <= 0) return false;
            off += static_cast<std::size_t>(r);
        }
        return true;
    }
};

}  // namespace femto
