#include <gtest/gtest.h>
#include "order_index.h"
#include <random>
#include <unordered_map>
#include <vector>

using namespace lob;

TEST(OrderIndexTest, InsertFindErase) {
    OrderIndex idx(8);
    Order a{}, b{};
    EXPECT_TRUE(idx.insert(1, &a));
    EXPECT_FALSE(idx.insert(1, &b));        // duplicate
    EXPECT_TRUE(idx.insert(2, &b));
    EXPECT_EQ(idx.find(1), &a);
    EXPECT_EQ(idx.find(2), &b);
    EXPECT_EQ(idx.find(3), nullptr);
    EXPECT_TRUE(idx.erase(1));
    EXPECT_FALSE(idx.erase(1));
    EXPECT_EQ(idx.find(1), nullptr);
    EXPECT_EQ(idx.find(2), &b);
    EXPECT_EQ(idx.size(), 1u);
}

TEST(OrderIndexTest, RespectsCapacity) {
    OrderIndex idx(3);
    Order o{};
    EXPECT_TRUE(idx.insert(1, &o));
    EXPECT_TRUE(idx.insert(2, &o));
    EXPECT_TRUE(idx.insert(3, &o));
    EXPECT_FALSE(idx.insert(4, &o));
    EXPECT_TRUE(idx.erase(2));
    EXPECT_TRUE(idx.insert(4, &o));
}

// Random churn against std::unordered_map, near full load, to exercise
// collisions, wrap-around and backward-shift deletion.
TEST(OrderIndexTest, RandomChurnMatchesUnorderedMap) {
    const size_t cap = 512;
    OrderIndex idx(cap);
    std::unordered_map<uint64_t, Order*> ref;
    std::vector<Order> storage(4096);
    std::mt19937_64 rng(12345);

    for (int step = 0; step < 200000; ++step) {
        uint64_t key = rng() % 2048;
        Order* val = &storage[rng() % storage.size()];
        switch (rng() % 3) {
            case 0: {
                bool expected = !ref.count(key) && ref.size() < cap;
                ASSERT_EQ(idx.insert(key, val), expected) << "step " << step;
                if (expected) ref[key] = val;
                break;
            }
            case 1:
                ASSERT_EQ(idx.erase(key), ref.erase(key) == 1) << "step " << step;
                break;
            default: {
                auto it = ref.find(key);
                ASSERT_EQ(idx.find(key), it == ref.end() ? nullptr : it->second) << "step " << step;
            }
        }
        ASSERT_EQ(idx.size(), ref.size());
    }
    for (auto& [k, v] : ref) ASSERT_EQ(idx.find(k), v);
}
