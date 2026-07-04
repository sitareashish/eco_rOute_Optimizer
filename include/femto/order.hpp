#pragma once

#include <cstdint>

namespace femto {

enum class Side : std::uint8_t {
    BUY  = 0,
    SELL = 1,
};

constexpr Side opposite(Side s) noexcept {
    return s == Side::BUY ? Side::SELL : Side::BUY;
}

enum class OrderType : std::uint8_t {
    LIMIT  = 0,
    MARKET = 1,
    IOC    = 2,
    FOK    = 3,
};

// Forward decl for the back-pointer to the enclosing price level.
struct PriceLevel;

// A single order. Sized and aligned to exactly one cache line (64 bytes)
// so every access touches at most one cache line.
struct alignas(64) Order {
    std::uint64_t  order_id;         // 8
    std::uint64_t  price_ticks;      // 8   integer price (NO floats!)
    std::uint64_t  ts_received;      // 8   arrival timestamp
    Order*         prev;             // 8   intrusive doubly-linked list
    Order*         next;             // 8
    PriceLevel*    parent_level;     // 8   O(1) unlink back-pointer
    std::uint32_t  qty;              // 4   total size
    std::uint32_t  filled_qty;       // 4   how much has been filled
    Side           side;             // 1
    OrderType      order_type;       // 1
    std::uint8_t   _pad[6];          // 6   explicit padding to 64

    constexpr std::uint32_t remaining_qty() const noexcept {
        return qty - filled_qty;
    }

    constexpr bool is_filled() const noexcept {
        return filled_qty >= qty;
    }
};

static_assert(sizeof(Order) == 64,
              "Order must be exactly one cache line (64 bytes)");
static_assert(alignof(Order) == 64,
              "Order must be 64-byte aligned");

}  // namespace femto
