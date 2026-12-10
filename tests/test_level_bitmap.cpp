#include <gtest/gtest.h>
#include "level_bitmap.h"
#include <random>
#include <set>

using lob::LevelBitmap;

TEST(LevelBitmapTest, EmptyReturnsNpos) {
    LevelBitmap<100000> b;
    EXPECT_EQ(b.next_at_or_after(0), b.npos);
    EXPECT_EQ(b.prev_at_or_before(99999), b.npos);
}

TEST(LevelBitmapTest, WordAndSummaryBoundaries) {
    LevelBitmap<100000> b;
    for (size_t i : {0u, 63u, 64u, 4095u, 4096u, 99999u}) {
        b.set(i);
        EXPECT_EQ(b.next_at_or_after(0), i);
        EXPECT_EQ(b.next_at_or_after(i), i);
        EXPECT_EQ(b.prev_at_or_before(99999), i);
        EXPECT_EQ(b.prev_at_or_before(i), i);
        if (i > 0) EXPECT_EQ(b.prev_at_or_before(i - 1), b.npos);
        if (i < 99999) EXPECT_EQ(b.next_at_or_after(i + 1), b.npos);
        b.clear(i);
    }
}

// Random set/clear/query against std::set, over a size that is not a
// multiple of 64 so the last partial words are exercised.
TEST(LevelBitmapTest, RandomMatchesStdSet) {
    constexpr size_t N = 70001;
    LevelBitmap<N> b;
    std::set<size_t> ref;
    std::mt19937_64 rng(99);
    for (int step = 0; step < 200000; ++step) {
        size_t i = rng() % N;
        switch (rng() % 4) {
            case 0: b.set(i); ref.insert(i); break;
            case 1: b.clear(i); ref.erase(i); break;
            case 2: {
                auto it = ref.lower_bound(i);
                ASSERT_EQ(b.next_at_or_after(i), it == ref.end() ? b.npos : *it) << step;
                break;
            }
            default: {
                auto it = ref.upper_bound(i);
                size_t want = it == ref.begin() ? b.npos : *std::prev(it);
                ASSERT_EQ(b.prev_at_or_before(i), want) << step;
            }
        }
    }
}
