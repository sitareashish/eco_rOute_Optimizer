#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace femto {

// A resting order, reduced to what a book image needs. Trivially copyable so it
// can be memcpy'd straight into a snapshot.
struct RestingOrder {
    std::uint64_t id;
    std::uint64_t price;
    std::uint64_t qty;
    std::uint32_t side;  // 0 = buy, 1 = sell
    std::uint32_t pad;   // explicit padding -> no uninitialized bytes in image
};

// A command applied to the book, consumed in total order.
struct BookCmd {
    enum Op : std::uint32_t { kNew = 0, kCancel = 1 };
    std::uint32_t op;
    std::uint32_t side;
    std::uint64_t id;
    std::uint64_t price;
    std::uint64_t qty;
};

// Deterministic keyed book: NEW inserts, CANCEL removes by id. Orders are kept
// sorted by id so image() is *canonical* -> identical bytes for identical state,
// which is what makes the snapshot checksum meaningful.
class SnapshotBook {
public:
    void apply(const BookCmd& c) {
        const auto it = std::lower_bound(
            orders_.begin(), orders_.end(), c.id,
            [](const RestingOrder& o, std::uint64_t id) { return o.id < id; });
        if (c.op == BookCmd::kNew) {
            if (it == orders_.end() || it->id != c.id)
                orders_.insert(it, RestingOrder{c.id, c.price, c.qty, c.side, 0});
        } else {  // kCancel
            if (it != orders_.end() && it->id == c.id) orders_.erase(it);
        }
    }

    const std::vector<RestingOrder>& image() const noexcept { return orders_; }
    void restore(std::vector<RestingOrder> image) { orders_ = std::move(image); }
    std::size_t size() const noexcept { return orders_.size(); }

    bool operator==(const SnapshotBook& o) const noexcept {
        if (orders_.size() != o.orders_.size()) return false;
        for (std::size_t i = 0; i < orders_.size(); ++i) {
            const RestingOrder& a = orders_[i];
            const RestingOrder& b = o.orders_[i];
            if (a.id != b.id || a.price != b.price || a.qty != b.qty ||
                a.side != b.side)
                return false;
        }
        return true;
    }

private:
    std::vector<RestingOrder> orders_;
};

}  // namespace femto
