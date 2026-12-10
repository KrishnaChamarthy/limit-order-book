#include <benchmark/benchmark.h>
#include "matching_engine.h"
#include <memory>
#include <random>
#include <vector>

using lob::LimitOrderBook;

namespace {

    constexpr uint32_t MID = 50000;

    // Counts fills so the compiler cannot elide matching work.
    struct FillSink {
        uint64_t fills = 0;
        uint64_t shares = 0;
        void operator()(const lob::Fill& f) { ++fills; shares += f.quantity; }
    };

    // Rest `levels` price levels per side around MID with `per_level` orders
    // each. Bids use IDs from `next_id` upward.
    void seed_book(LimitOrderBook& book, uint32_t levels, uint32_t per_level, uint64_t& next_id) {
        for (uint32_t l = 1; l <= levels; ++l) {
            for (uint32_t k = 0; k < per_level; ++k) {
                book.add_order(next_id++, true, MID - l, 100);
                book.add_order(next_id++, false, MID + l, 100);
            }
        }
    }

}

// Add then cancel one order on an empty book. Lower bound for the
// non-matching path; touches very little memory.
static void BM_AddCancel_EmptyBook(benchmark::State& state) {
    auto book = std::make_unique<LimitOrderBook>();
    uint64_t id = 1;
    for (auto _ : state) {
        book->add_order(id, true, MID, 100);
        book->cancel_order(id);
        ++id;
    }
    state.SetItemsProcessed(state.iterations() * 2);
}
BENCHMARK(BM_AddCancel_EmptyBook);

// Add a passive order, then cancel a random resting order, on a book that
// holds ~state.range(0) orders. Book size stays constant. Cancel lookups hit
// a large index and scattered Order objects, so this is cache-sensitive.
static void BM_AddCancel_DeepBook(benchmark::State& state) {
    const uint32_t total = static_cast<uint32_t>(state.range(0));
    const uint32_t levels = 100;
    auto book = std::make_unique<LimitOrderBook>(total + 16);
    uint64_t next_id = 1;
    seed_book(*book, levels, total / (2 * levels), next_id);

    struct Live { uint64_t id; bool is_buy; };
    std::vector<Live> live;
    live.reserve(next_id);
    for (uint64_t i = 1; i < next_id; ++i) live.push_back({i, (i & 1) == 1});   // seed_book: odd = bid

    std::mt19937_64 rng(42);
    std::vector<uint32_t> picks(1 << 16), offs(1 << 16);
    for (auto& p : picks) p = static_cast<uint32_t>(rng());
    for (auto& o : offs) o = 1 + static_cast<uint32_t>(rng() % levels);

    size_t i = 0;
    for (auto _ : state) {
        size_t slot = picks[i & 0xffff] % live.size();
        auto [victim, is_buy] = live[slot];
        uint32_t price = is_buy ? MID - offs[i & 0xffff] : MID + offs[i & 0xffff];
        uint64_t id = next_id++;
        book->add_order(id, is_buy, price, 100);
        book->cancel_order(victim);
        live[slot] = {id, is_buy};
        ++i;
    }
    state.SetItemsProcessed(state.iterations() * 2);
}
BENCHMARK(BM_AddCancel_DeepBook)->Arg(1000)->Arg(100000)->Arg(1000000);

// Rest one ask, then send a buy that fills it exactly. Two orders, one fill.
static void BM_Match_SingleFill(benchmark::State& state) {
    auto book = std::make_unique<LimitOrderBook>();
    FillSink sink;
    book->set_fill_handler(sink);
    uint64_t id = 1;
    for (auto _ : state) {
        book->add_order(id++, false, MID, 100);
        book->add_order(id++, true, MID, 100);
    }
    benchmark::DoNotOptimize(sink.shares);
    state.SetItemsProcessed(state.iterations() * 2);
    state.counters["fills"] = benchmark::Counter(static_cast<double>(sink.fills), benchmark::Counter::kIsRate);
}
BENCHMARK(BM_Match_SingleFill);

// Rebuild `levels` ask levels of `per_level` orders, then sweep all of them
// with one aggressive buy. Time includes the rebuild (levels * per_level
// passive adds) because the book must be replenished each iteration; items
// counts every order processed (adds + the sweep).
static void BM_Match_Sweep(benchmark::State& state) {
    const uint32_t levels = static_cast<uint32_t>(state.range(0));
    const uint32_t per_level = static_cast<uint32_t>(state.range(1));
    auto book = std::make_unique<LimitOrderBook>();
    FillSink sink;
    book->set_fill_handler(sink);
    uint64_t id = 1;
    for (auto _ : state) {
        for (uint32_t l = 0; l < levels; ++l)
            for (uint32_t k = 0; k < per_level; ++k)
                book->add_order(id++, false, MID + l, 10);
        book->add_order(id++, true, MID + levels - 1, levels * per_level * 10);
    }
    benchmark::DoNotOptimize(sink.shares);
    state.SetItemsProcessed(state.iterations() * (levels * per_level + 1));
    state.counters["fills"] = benchmark::Counter(static_cast<double>(sink.fills), benchmark::Counter::kIsRate);
}
BENCHMARK(BM_Match_Sweep)->Args({1, 10})->Args({10, 1})->Args({10, 10})->Args({50, 4});

// Pre-generated random order flow replayed against a fresh book seeded with
// ~10k resting orders: ~50% passive adds, ~30% cancels of live orders,
// ~20% marketable orders that cross 1-3 levels. Reported time is per
// operation. Book construction and seeding are excluded from timing.
static void BM_MixedWorkload(benchmark::State& state) {
    struct Op { uint64_t id; uint32_t price; uint32_t qty; uint8_t kind; bool is_buy; };   // kind: 0 add, 1 cancel
    constexpr size_t N = 1 << 20;
    constexpr uint32_t LEVELS = 50, PER_LEVEL = 100;

    // Generate the stream once, tracking live IDs so cancels target real orders.
    std::vector<Op> ops;
    ops.reserve(N);
    {
        std::mt19937_64 rng(7);
        std::vector<uint64_t> live;
        uint64_t next_id = 1 + 2ull * LEVELS * PER_LEVEL;
        for (uint64_t i = 1; i < next_id; ++i) live.push_back(i);
        while (ops.size() < N) {
            uint32_t r = rng() % 100;
            bool is_buy = rng() & 1;
            if (r < 30 && !live.empty()) {
                size_t s = rng() % live.size();
                ops.push_back({live[s], 0, 0, 1, false});
                live[s] = live.back();
                live.pop_back();
            } else if (r < 50) {
                uint32_t depth = 1 + rng() % 3;
                uint32_t price = is_buy ? MID + depth : MID - depth;
                ops.push_back({next_id++, price, 50 + static_cast<uint32_t>(rng() % 500), 0, is_buy});
            } else {
                uint32_t off = 1 + rng() % LEVELS;
                uint64_t id = next_id++;
                ops.push_back({id, is_buy ? MID - off : MID + off, 1 + static_cast<uint32_t>(rng() % 200), 0, is_buy});
                live.push_back(id);   // may have filled; a cancel of it is then a miss, as in real flow
            }
        }
    }

    FillSink sink;
    for (auto _ : state) {
        state.PauseTiming();
        auto book = std::make_unique<LimitOrderBook>(N + 2 * LEVELS * PER_LEVEL);
        book->set_fill_handler(sink);
        uint64_t seed_id = 1;
        seed_book(*book, LEVELS, PER_LEVEL, seed_id);
        state.ResumeTiming();

        for (const Op& op : ops) {
            if (op.kind == 1) book->cancel_order(op.id);
            else book->add_order(op.id, op.is_buy, op.price, op.qty);
        }

        state.PauseTiming();
        book.reset();
        state.ResumeTiming();
    }
    benchmark::DoNotOptimize(sink.shares);
    state.SetItemsProcessed(state.iterations() * N);
    state.counters["time/op"] = benchmark::Counter(static_cast<double>(state.iterations() * N),
                                                   benchmark::Counter::kIsRate | benchmark::Counter::kInvert);
}
BENCHMARK(BM_MixedWorkload)->Unit(benchmark::kMillisecond);

BENCHMARK_MAIN();
