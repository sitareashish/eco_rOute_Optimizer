#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace femto {

// FNV-1a: cheap, allocation-free integrity hash for torn-write detection.
inline std::uint64_t fnv1a(const void* data, std::size_t n) noexcept {
    const auto* p = static_cast<const unsigned char*>(data);
    std::uint64_t h = 1469598103934665603ULL;
    for (std::size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

// One fixed-size log record. checksum is first so it can cover everything
// after it (seq + payload) as a single contiguous span.
template <typename T>
struct JournalRecord {
    std::uint64_t checksum;
    std::uint64_t seq;
    T             payload;
};

// Append-only, memory-mapped write-ahead log. Single writer; append() never
// allocates and issues no syscall (it stores straight into the mapping).
template <typename T>
class Journal {
public:
    using Record = JournalRecord<T>;

    Journal(const std::string& path, std::size_t capacity)
        : capacity_(capacity), bytes_(sizeof(Record) * capacity) {
        fd_ = ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
        if (fd_ < 0) throw std::runtime_error("journal: open failed");
        if (::ftruncate(fd_, static_cast<off_t>(bytes_)) != 0)
            throw std::runtime_error("journal: ftruncate failed");
        void* m =
            ::mmap(nullptr, bytes_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
        if (m == MAP_FAILED) throw std::runtime_error("journal: mmap failed");
        base_ = static_cast<Record*>(m);
    }

    ~Journal() {
        if (base_) ::munmap(base_, bytes_);
        if (fd_ >= 0) ::close(fd_);
    }

    Journal(const Journal&)            = delete;
    Journal& operator=(const Journal&) = delete;

    // Append one record; O(1), no allocation. Returns the seq written (0=full).
    std::uint64_t append(std::uint64_t seq, const T& payload) noexcept {
        if (count_ >= capacity_) return 0;  // full: caller would rotate
        Record& r  = base_[count_];
        r.seq      = seq;
        r.payload  = payload;
        r.checksum = fnv1a(&r.seq, sizeof(r.seq) + sizeof(r.payload));
        ++count_;
        return seq;
    }

    // Durability checkpoint. Batch this — do NOT call once per event.
    void sync() noexcept { ::msync(base_, bytes_, MS_SYNC); }

    std::size_t   count() const noexcept { return count_; }
    const Record& operator[](std::size_t i) const noexcept { return base_[i]; }

private:
    int         fd_       = -1;
    std::size_t capacity_ = 0;
    std::size_t bytes_    = 0;
    std::size_t count_    = 0;
    Record*     base_     = nullptr;
};

// Read-only view over a journal file for crash recovery / replay.
template <typename T>
class JournalReader {
public:
    using Record = JournalRecord<T>;

    explicit JournalReader(const std::string& path) {
        fd_ = ::open(path.c_str(), O_RDONLY);
        if (fd_ < 0) throw std::runtime_error("journal: open (read) failed");
        struct stat st {};
        if (::fstat(fd_, &st) != 0)
            throw std::runtime_error("journal: fstat failed");
        bytes_    = static_cast<std::size_t>(st.st_size);
        capacity_ = bytes_ / sizeof(Record);
        if (bytes_ == 0) return;
        void* m = ::mmap(nullptr, bytes_, PROT_READ, MAP_SHARED, fd_, 0);
        if (m == MAP_FAILED)
            throw std::runtime_error("journal: mmap (read) failed");
        base_ = static_cast<const Record*>(m);
    }

    ~JournalReader() {
        if (base_) ::munmap(const_cast<Record*>(base_), bytes_);
        if (fd_ >= 0) ::close(fd_);
    }

    JournalReader(const JournalReader&)            = delete;
    JournalReader& operator=(const JournalReader&) = delete;

    std::size_t   capacity() const noexcept { return capacity_; }
    const Record& operator[](std::size_t i) const noexcept { return base_[i]; }

    // A pre-sized file is zero-filled; written records have seq >= 1, so the
    // valid log ends at the first empty (seq == 0) slot.
    std::size_t recover_count() const noexcept {
        std::size_t n = 0;
        while (n < capacity_ && base_[n].seq != 0) ++n;
        return n;
    }

private:
    int           fd_       = -1;
    std::size_t   bytes_    = 0;
    std::size_t   capacity_ = 0;
    const Record* base_     = nullptr;
};

}  // namespace femto
