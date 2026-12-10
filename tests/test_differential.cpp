// Randomized differential test: drive LimitOrderBook and a deliberately
// simple std::map-based reference book with the same operation stream and
// require identical results, fills and book state after every operation.
#include <gtest/gtest.h>
#include "matching_engine.h"
#include <deque>
#include <functional>
#include <map>
#include <random>
#include <unordered_map>
#include <vector>

using namespace lob;

namespace {

struct RefFill {
    uint64_t maker, taker;
    uint32_t price, qty;
    bool operator==(const RefFill&) const = default;
};

class ReferenceBook {
    struct Resting { uint64_t id; uint32_t qty; };
    std::map<uint32_t, std::deque<Resting>, std::greater<>> bids;
    std::map<uint32_t, std::deque<Resting>> asks;
    std::unordered_map<uint64_t, std::pair<bool, uint32_t>> where;   // id -> (is_buy, price)
    size_t capacity;

    template <class Levels>
    void sweep(Levels& levels, uint64_t taker, uint32_t& qty, bool crosses_fn(uint32_t, uint32_t),
               uint32_t limit, std::vector<RefFill>& out) {
        while (qty > 0 && !levels.empty() && crosses_fn(limit, levels.begin()->first)) {
            auto& [price, queue] = *levels.begin();
            while (qty > 0 && !queue.empty()) {
                Resting& r = queue.front();
                uint32_t f = std::min(qty, r.qty);
                out.push_back({r.id, taker, price, f});
                qty -= f;
                r.qty -= f;
                if (r.qty == 0) { where.erase(r.id); queue.pop_front(); }
            }
            if (queue.empty()) levels.erase(levels.begin());
        }
    }

public:
    explicit ReferenceBook(size_t cap) : capacity(cap) {}

    AddResult add(uint64_t id, bool is_buy, uint32_t price, uint32_t qty, std::vector<RefFill>& out) {
        if (price == 0 || price >= MAX_PRICE_TICKS) return AddResult::InvalidPrice;
        if (qty == 0) return AddResult::InvalidQuantity;
        if (where.count(id)) return AddResult::DuplicateId;
        if (where.size() >= capacity) return AddResult::BookFull;

        if (is_buy) {
            sweep(asks, id, qty, [](uint32_t lim, uint32_t p) { return p <= lim; }, price, out);
            if (qty > 0) { bids[price].push_back({id, qty}); where[id] = {true, price}; }
        } else {
            sweep(bids, id, qty, [](uint32_t lim, uint32_t p) { return p >= lim; }, price, out);
            if (qty > 0) { asks[price].push_back({id, qty}); where[id] = {false, price}; }
        }
        return AddResult::Accepted;
    }

    bool cancel(uint64_t id) {
        auto it = where.find(id);
        if (it == where.end()) return false;
        auto [is_buy, price] = it->second;
        auto erase_from = [&](auto& levels) {
            auto& q = levels.at(price);
            for (auto qi = q.begin(); qi != q.end(); ++qi)
                if (qi->id == id) { q.erase(qi); break; }
            if (q.empty()) levels.erase(price);
        };
        if (is_buy) erase_from(bids); else erase_from(asks);
        where.erase(it);
        return true;
    }

    std::optional<uint32_t> best_bid() const { if (bids.empty()) return std::nullopt; return bids.begin()->first; }
    std::optional<uint32_t> best_ask() const { if (asks.empty()) return std::nullopt; return asks.begin()->first; }
    uint64_t volume(bool is_buy, uint32_t price) const {
        uint64_t v = 0;
        auto sum = [&](auto& levels) {
            auto it = levels.find(price);
            if (it != levels.end()) for (auto& r : it->second) v += r.qty;
        };
        if (is_buy) sum(bids); else sum(asks);
        return v;
    }
    size_t size() const { return where.size(); }
};

struct Params {
    uint64_t seed;
    size_t capacity;       // small values exercise BookFull
    uint32_t mid;          // centre of the price distribution
    uint32_t spread;       // prices drawn from mid +/- spread
    int ops;
};

void run_differential(const Params& p) {
    LimitOrderBook book(p.capacity);
    ReferenceBook ref(p.capacity);
    std::mt19937_64 rng(p.seed);

    std::vector<RefFill> got, want;
    auto handler = [&](const Fill& f) { got.push_back({f.maker_id, f.taker_id, f.price, f.quantity}); };
    book.set_fill_handler(handler);

    std::vector<uint64_t> ids;   // every ID ever submitted, for cancels/duplicates
    uint64_t next_id = 1;
    uint32_t lo = p.mid > p.spread ? p.mid - p.spread : 1;
    uint32_t hi = std::min(p.mid + p.spread, MAX_PRICE_TICKS - 1);

    for (int step = 0; step < p.ops; ++step) {
        got.clear();
        want.clear();
        uint32_t roll = rng() % 100;

        if (roll < 30 && !ids.empty()) {
            uint64_t id = ids[rng() % ids.size()];
            ASSERT_EQ(book.cancel_order(id), ref.cancel(id)) << "seed " << p.seed << " step " << step;
        } else {
            uint64_t id = (roll < 33 && !ids.empty()) ? ids[rng() % ids.size()] : next_id++;
            bool is_buy = rng() & 1;
            uint32_t price = lo + rng() % (hi - lo + 1);
            uint32_t qty = 1 + rng() % 100;
            uint32_t edge = rng() % 200;
            if (edge == 0) price = 0;
            else if (edge == 1) price = MAX_PRICE_TICKS + (rng() % 3);
            else if (edge == 2) qty = 0;
            else if (edge == 3) qty = 1000;   // large sweep

            ids.push_back(id);
            AddResult r1 = book.add_order(id, is_buy, price, qty);
            AddResult r2 = ref.add(id, is_buy, price, qty, want);
            ASSERT_EQ(r1, r2) << "seed " << p.seed << " step " << step;
            ASSERT_EQ(got, want) << "seed " << p.seed << " step " << step;
        }

        ASSERT_EQ(book.best_bid(), ref.best_bid()) << "seed " << p.seed << " step " << step;
        ASSERT_EQ(book.best_ask(), ref.best_ask()) << "seed " << p.seed << " step " << step;
        ASSERT_EQ(book.order_count(), ref.size()) << "seed " << p.seed << " step " << step;
        if (book.best_bid() && book.best_ask()) ASSERT_LT(*book.best_bid(), *book.best_ask());

        if (step % 64 == 0) {
            for (uint32_t px = lo; px <= hi; ++px) {
                ASSERT_EQ(book.volume_at(true, px), ref.volume(true, px)) << "px " << px << " step " << step;
                ASSERT_EQ(book.volume_at(false, px), ref.volume(false, px)) << "px " << px << " step " << step;
            }
        }
    }
}

}  // namespace

TEST(DifferentialTest, TightBookManySeeds) {
    for (uint64_t seed = 1; seed <= 40; ++seed)
        run_differential({seed, 100000, 1000, 10, 5000});
}

TEST(DifferentialTest, WideBook) {
    for (uint64_t seed = 100; seed < 110; ++seed)
        run_differential({seed, 100000, 50000, 2000, 20000});
}

TEST(DifferentialTest, PriceRangeEdges) {
    for (uint64_t seed = 200; seed < 210; ++seed) {
        run_differential({seed, 100000, 1, 15, 5000});
        run_differential({seed, 100000, MAX_PRICE_TICKS - 1, 15, 5000});
    }
}

TEST(DifferentialTest, SmallCapacityHitsBookFull) {
    for (uint64_t seed = 300; seed < 320; ++seed)
        run_differential({seed, 16, 1000, 10, 5000});
}
