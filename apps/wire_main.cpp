#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include <femto/wire.hpp>

using namespace femto;

static WireOrder make_order(std::uint64_t i) {
    WireOrder o{};
    o.order_id      = i + 1;
    o.instrument_id = static_cast<std::uint32_t>(i % 8);
    o.price_ticks   = 10000 + static_cast<std::int64_t>(i % 200) - 100;
    o.qty           = static_cast<std::uint32_t>(1 + (i % 100));
    o.side          = static_cast<std::uint8_t>(i & 1u);
    o.order_type    = static_cast<std::uint8_t>((i % 5 == 0) ? 1 : 0);
    o.tif           = static_cast<std::uint8_t>(i % 3);
    o.client_ts_ns  = 1'000'000'000ULL + i;
    return o;
}

int main(int argc, char** argv) {
    const std::size_t N =
        (argc > 1) ? std::strtoull(argv[1], nullptr, 10) : 1'000'000ULL;

    // ---- Encode N orders into one contiguous wire buffer ----------
    std::vector<std::uint8_t> wire(N * kOrderFrameSize);
    std::size_t off = 0;
    for (std::size_t i = 0; i < N; ++i) {
        const std::size_t n =
            encode_order(wire.data() + off, wire.size() - off, make_order(i));
        if (n == 0) { std::fprintf(stderr, "encode overflow\n"); return 1; }
        off += n;
    }
    const std::size_t bytes = off;

    // ---- Decode the whole stream back, frame by frame -------------
    std::size_t   pos = 0, decoded = 0;
    std::uint64_t mismatches = 0;
    while (pos < bytes) {
        WireOrder o{};
        if (!decode_order(wire.data() + pos, bytes - pos, o)) {
            std::fprintf(stderr, "decode failed at byte %zu\n", pos);
            return 1;
        }
        if (!(o == make_order(decoded))) ++mismatches;
        pos += order_frame_size(wire.data() + pos);
        ++decoded;
    }

    const bool ok = (decoded == N && mismatches == 0);
    std::printf("messages           : %zu\n", N);
    std::printf("wire bytes/message : %zu\n", (std::size_t)kOrderFrameSize);
    std::printf("in-memory sizeof   : %zu\n", sizeof(WireOrder));
    std::printf("total wire bytes   : %zu\n", bytes);
    std::printf("decoded messages   : %zu\n", decoded);
    std::printf("mismatches         : %llu\n", (unsigned long long)mismatches);
    std::printf("round-trip         : %s\n", ok ? "YES (identical)" : "NO (MISMATCH!)");
    return ok ? 0 : 1;
}
