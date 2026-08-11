# femto

A nanosecond-class limit order book and matching engine in **C++20**, built
from scratch over 18 days as a full exchange-core pipeline: gateway ->
sequencer -> matcher -> publisher -> lifecycle/exec-report, with durable
journaling and snapshot recovery. Verified by differential fuzzing against a
Python reference implementation.

## Pipeline

```
client order -> Gateway -> Sequencer (journal, total order) -> MatchingEngine (OrderBook)
                                                                      |
                                                    +-----------------+-----------------+
                                                    v                                   v
                                              Lifecycle (exec reports)          Publisher (feed, conflation)
                                                    |                                   |
                                              Snapshot / recovery              Line A / Line B multicast
```

Each stage is header-only (`include/femto/`) and wired together over
lock-free **SPSC rings** in `apps/pipeline_main.cpp` / `pipeline_rt_main.cpp`,
one thread per stage.

## Highlights

- **Price-time priority order book**: sorted bid/ask price levels (`std::map`)
  plus an `order_id -> Order*` hash index for O(1) cancel
- **Durable sequencing**: every accepted event gets a strictly increasing
  sequence number and is journaled (mmap'd, FNV-1a integrity hash for
  torn-write detection) *before* it reaches the matcher
- **Snapshot + recovery**: state-as-of-seq snapshots, recovery replays only
  journal records after that seq
- **Lock-free SPSC ring** between pipeline stages, single acquire/release
  edge per direction
- **Feed conflation**: slow consumers get only the latest state per key
  instead of falling behind
- **Order lifecycle** state machine (new -> partially filled -> filled /
  canceled / replaced) driving exec reports
- **Differential fuzzing**: a parallel Python reference engine
  (`reference/femto_reference.py`) plus `reference/difftest.py` cross-check
  the C++ engine on randomized order streams

## Build & test

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build
```

Sanitizers:

```bash
cmake -S . -B build-tsan -DFEMTO_SANITIZER=thread
cmake --build build-tsan -j && ctest --test-dir build-tsan
```

Benchmarks (Google Benchmark, `benchmarks/`):

```bash
./build/femto_bench
```

## Layout

- `include/femto/` — order book, matching engine, gateway, sequencer,
  journal, snapshot, publisher, lifecycle, SPSC ring, wire (de)serialization
- `apps/` — one executable per pipeline stage, plus end-to-end pipeline
  drivers
- `tests/` — GoogleTest unit tests per component + a differential test
  against the Python reference
- `benchmarks/` — Google Benchmark microbenchmarks for the matcher and SPSC
  ring
- `reference/` — standalone Python matching engine used only for
  differential testing
