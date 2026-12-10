# Limit Order Book

A single-threaded limit order book and matching engine in C++20. It does
price-time priority matching over a fixed range of integer price ticks and
allocates no heap memory after construction.

This is a learning project. There is no networking, persistence or market
data feed, and no order types other than plain limit orders.

## Features

- Limit orders with price-time (FIFO) priority. Executions happen at the
  resting order's price.
- Cancel by order ID.
- Queries: `best_bid()`, `best_ask()`, `volume_at(price)`,
  `volume_at(is_buy, price)`, `order_count()`, `contains(id)`.
- Fills are reported through a callback (function pointer + context, or
  any callable), synchronously and in match order.
- Input validation: `add_order` returns `AddResult` and rejects
  out-of-range prices, zero quantity, IDs that are already resting, and
  orders that arrive when the book is full.

```cpp
lob::LimitOrderBook book(/*capacity=*/1024);

auto on_fill = [](const lob::Fill& f) { /* f.maker_id, f.taker_id, f.price, f.quantity */ };
book.set_fill_handler(on_fill);   // stored by reference: must outlive the book

book.add_order(1, /*is_buy=*/false, /*price=*/101, /*qty=*/50);
book.add_order(2, /*is_buy=*/true,  /*price=*/101, /*qty=*/20);   // fills 20 against #1
book.best_ask();      // 101
book.volume_at(101);  // 30
book.cancel_order(1);
```

## Design

| Part | Choice | Cost |
| --- | --- | --- |
| Order storage | Fixed pool of `Order` objects with a free list, sized at construction | O(1) allocate/free |
| Order lookup by ID | Open-addressing hash table (linear probing, backward-shift delete, load ≤ 0.5), sized at construction | O(1) expected |
| Price levels | Flat array indexed by tick (`1 .. 99,999`), each an intrusive doubly linked FIFO with a running volume | O(1) append/remove |
| Best bid/ask | Cached, and when a level empties the next one is found with a two-level bitmap of non-empty levels | a few word scans, at most 25 summary words |

All memory is allocated in the constructor. `tests/alloc_test.cpp`
replaces global `operator new`, runs about 100k orders through add,
cancel and matching, and fails if any allocation happens. It reports 0.
Before the hash table replaced `std::unordered_map`, it reported one
allocation per resting order.

Limitations:

- The price range is fixed at compile time (`MAX_PRICE_TICKS`), and each
  side's level array is about 2.4 MB.
- Capacity is fixed. A new order is rejected with `BookFull` when the pool
  is empty, even if it would have matched without resting.
- The engine is single-threaded and not thread-safe.
- An ID can be reused once its order has fully filled or been cancelled.

## Testing

- Scenario tests for priority, partial fills, multi-level sweeps,
  cancelling the best level and then crossing, and validation.
- Unit tests for the hash table (against `std::unordered_map`) and the
  bitmap (against `std::set`).
- A randomized differential test. It sends the same random stream of
  adds, cancels, duplicates, invalid inputs and large sweeps to the
  engine and to a simple `std::map`-based reference book, then checks
  that they agree on every result, every fill, the best prices, the order
  count and per-level volume. It runs over many seeds, both ends of the
  price range and a tiny capacity. To check that it can fail, I broke the
  engine on purpose (a stale best price, an off-by-one in fill quantity,
  a missing capacity check). The test caught all three.
- The suite also runs clean under AddressSanitizer and
  UndefinedBehaviorSanitizer.

## Benchmarks

Google Benchmark, Release build (`-O3 -march=native -flto`), median of 5
repetitions. Measured on an **Apple M4 with macOS (arm64)**. I have not
run it on x86-64 Linux, so expect different numbers there.

| Benchmark | What one iteration does | Time |
| --- | --- | --- |
| `AddCancel_EmptyBook` | add 1 order, cancel it | 26.7 ns |
| `AddCancel_DeepBook/1000` | add 1 passive, cancel 1 random resting; ~1k resting | 40.6 ns |
| `AddCancel_DeepBook/100000` | same, ~100k resting | 40.5 ns |
| `AddCancel_DeepBook/1000000` | same, ~1M resting | 97.5 ns |
| `Match_SingleFill` | rest 1 ask, cross it exactly | 49.3 ns |
| `Match_Sweep/10/10` | rest 100 asks over 10 levels, sweep all with 1 order | 1.92 µs (~19 ns per order) |
| `Match_Sweep/50/4` | rest 200 asks over 50 levels, sweep all | 3.88 µs (~19 ns per order) |
| `MixedWorkload` | 1M ops: ~50% passive adds, ~30% cancels, ~20% marketable, ~10k-order book | **27.4 ns per op** (~36M ops/s) |

These are single-threaded throughput numbers from a tight loop, with no
I/O and warm caches. They are not tail latencies and not end-to-end
latencies.

## Build

Requires a C++20 compiler, CMake ≥ 3.14, GoogleTest and Google Benchmark
(`brew install googletest google-benchmark` or your distro's packages).

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

```bash
ctest --test-dir build
```

```bash
./build/benchmarks/run_benchmarks
```

```bash
./build/lob_app
```

## Possible next steps

- Run the benchmarks on x86-64 Linux with the CPU pinned, and record
  per-operation latency percentiles, not just mean throughput.
- Add market, IOC and FOK orders, and order modification.
- Support a configurable or sparse price range.
