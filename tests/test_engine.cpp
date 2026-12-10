#include <gtest/gtest.h>
#include "memory_pool.h"
#include "matching_engine.h"
#include <vector>

using namespace lob;

TEST(MemoryPoolTest, AllocationAndDeallocation) {
    const size_t pool_size = 1000000;
    OrderPool pool(pool_size);

    std::vector<Order*> allocated_orders;
    allocated_orders.reserve(pool_size);

    for (size_t i = 0; i < pool_size; i++){
        Order* order = pool.allocate();
        ASSERT_NE(order, nullptr);

        order->order_id = 1;
        order->price_tick = 100;
        allocated_orders.push_back(order);
    }

    Order* overflow_order = pool.allocate();
    EXPECT_EQ(overflow_order, nullptr);

    for (Order* order : allocated_orders){
        pool.deallocate(order);
    }

    Order* reused_order = pool.allocate();
    EXPECT_NE(reused_order, nullptr);
}


TEST(EngineTest, RejectsInvalidPrice) {
    LimitOrderBook engine(16);
    EXPECT_EQ(engine.add_order(1, true, 0, 10), AddResult::InvalidPrice);
    EXPECT_EQ(engine.add_order(2, false, 0, 10), AddResult::InvalidPrice);   // used to hang
    EXPECT_EQ(engine.add_order(3, true, MAX_PRICE_TICKS, 10), AddResult::InvalidPrice);
    EXPECT_EQ(engine.add_order(4, false, MAX_PRICE_TICKS + 5, 10), AddResult::InvalidPrice);
    EXPECT_EQ(engine.add_order(5, true, MAX_PRICE_TICKS - 1, 10), AddResult::Accepted);
    EXPECT_EQ(engine.add_order(6, false, 1, 10), AddResult::Accepted);
}

TEST(EngineTest, RejectsZeroQuantity) {
    LimitOrderBook engine(16);
    EXPECT_EQ(engine.add_order(1, true, 100, 0), AddResult::InvalidQuantity);
    EXPECT_FALSE(engine.cancel_order(1));
}

TEST(EngineTest, RejectsDuplicateRestingId) {
    LimitOrderBook engine(16);
    EXPECT_EQ(engine.add_order(1, true, 100, 10), AddResult::Accepted);
    EXPECT_EQ(engine.add_order(1, false, 200, 10), AddResult::DuplicateId);
    EXPECT_TRUE(engine.cancel_order(1));
    EXPECT_EQ(engine.add_order(1, false, 200, 10), AddResult::Accepted);   // free again
}

TEST(EngineTest, SellIntoEmptyBookTerminates) {
    LimitOrderBook engine(16);
    EXPECT_EQ(engine.add_order(1, false, 1, 10), AddResult::Accepted);
    EXPECT_EQ(engine.add_order(2, true, MAX_PRICE_TICKS - 1, 10), AddResult::Accepted);
}

TEST(EngineTest, RejectsWhenFullWithoutTouchingBook) {
    LimitOrderBook engine(2);
    EXPECT_EQ(engine.add_order(1, false, 100, 10), AddResult::Accepted);
    EXPECT_EQ(engine.add_order(2, false, 101, 10), AddResult::Accepted);
    EXPECT_EQ(engine.add_order(3, true, 100, 10), AddResult::BookFull);
    EXPECT_TRUE(engine.cancel_order(1));   // still resting, untouched
}

TEST(EngineTest, CancelUnknownIdReturnsFalse) {
    LimitOrderBook engine(16);
    EXPECT_FALSE(engine.cancel_order(42));
}

// ---------------------------------------------------------------------------
// Matching behaviour
// ---------------------------------------------------------------------------

namespace {
    struct Recorder {
        std::vector<Fill> fills;
        void operator()(const Fill& f) { fills.push_back(f); }
    };

    struct BookFixture : ::testing::Test {
        LimitOrderBook book{1024};
        Recorder rec;
        void SetUp() override { book.set_fill_handler(rec); }
    };

    void expect_fill(const Fill& f, uint64_t maker, uint64_t taker, uint32_t price, uint32_t qty) {
        EXPECT_EQ(f.maker_id, maker);
        EXPECT_EQ(f.taker_id, taker);
        EXPECT_EQ(f.price, price);
        EXPECT_EQ(f.quantity, qty);
    }
}

TEST_F(BookFixture, EmptyBookHasNoTouch) {
    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_FALSE(book.best_ask().has_value());
    EXPECT_EQ(book.volume_at(100), 0u);
    EXPECT_EQ(book.order_count(), 0u);
}

TEST_F(BookFixture, NonCrossingOrdersRest) {
    book.add_order(1, true, 99, 10);
    book.add_order(2, true, 99, 5);
    book.add_order(3, false, 101, 7);
    EXPECT_TRUE(rec.fills.empty());
    EXPECT_EQ(book.best_bid(), 99u);
    EXPECT_EQ(book.best_ask(), 101u);
    EXPECT_EQ(book.volume_at(99), 15u);
    EXPECT_EQ(book.volume_at(true, 99), 15u);
    EXPECT_EQ(book.volume_at(false, 99), 0u);
    EXPECT_EQ(book.volume_at(101), 7u);
    EXPECT_EQ(book.order_count(), 3u);
}

TEST_F(BookFixture, PriceTimePriorityWithinLevel) {
    book.add_order(1, false, 100, 10);
    book.add_order(2, false, 100, 10);
    book.add_order(3, false, 100, 10);
    book.add_order(4, true, 100, 25);

    ASSERT_EQ(rec.fills.size(), 3u);
    expect_fill(rec.fills[0], 1, 4, 100, 10);
    expect_fill(rec.fills[1], 2, 4, 100, 10);
    expect_fill(rec.fills[2], 3, 4, 100, 5);
    EXPECT_EQ(book.volume_at(100), 5u);
    EXPECT_TRUE(book.contains(3));
    EXPECT_FALSE(book.contains(1));
}

TEST_F(BookFixture, BetterPriceBeatsEarlierTime) {
    book.add_order(1, true, 99, 10);    // earlier, worse
    book.add_order(2, true, 100, 10);   // later, better
    book.add_order(3, false, 99, 15);

    ASSERT_EQ(rec.fills.size(), 2u);
    expect_fill(rec.fills[0], 2, 3, 100, 10);
    expect_fill(rec.fills[1], 1, 3, 99, 5);
    EXPECT_EQ(book.best_bid(), 99u);
    EXPECT_EQ(book.volume_at(99), 5u);
}

TEST_F(BookFixture, PartialFillOfRestingOrderKeepsQueuePosition) {
    book.add_order(1, false, 100, 10);
    book.add_order(2, false, 100, 10);
    book.add_order(3, true, 100, 4);    // partially fills #1
    book.add_order(4, true, 100, 8);    // #1 must still be first

    ASSERT_EQ(rec.fills.size(), 3u);
    expect_fill(rec.fills[0], 1, 3, 100, 4);
    expect_fill(rec.fills[1], 1, 4, 100, 6);
    expect_fill(rec.fills[2], 2, 4, 100, 2);
    EXPECT_EQ(book.volume_at(100), 8u);
}

TEST_F(BookFixture, PartialFillOfIncomingOrderRestsRemainder) {
    book.add_order(1, false, 100, 10);
    book.add_order(2, true, 101, 25);

    ASSERT_EQ(rec.fills.size(), 1u);
    expect_fill(rec.fills[0], 1, 2, 100, 10);   // executes at maker's price
    EXPECT_FALSE(book.best_ask().has_value());
    EXPECT_EQ(book.best_bid(), 101u);
    EXPECT_EQ(book.volume_at(101), 15u);
    EXPECT_TRUE(book.contains(2));
}

TEST_F(BookFixture, SweepsSeveralLevelsAndStopsAtLimit) {
    book.add_order(1, false, 100, 10);
    book.add_order(2, false, 101, 10);
    book.add_order(3, false, 103, 10);
    book.add_order(4, false, 104, 10);
    book.add_order(5, true, 103, 35);

    ASSERT_EQ(rec.fills.size(), 3u);
    expect_fill(rec.fills[0], 1, 5, 100, 10);
    expect_fill(rec.fills[1], 2, 5, 101, 10);
    expect_fill(rec.fills[2], 3, 5, 103, 10);
    EXPECT_EQ(book.best_bid(), 103u);            // 5 left over rests at limit
    EXPECT_EQ(book.volume_at(true, 103), 5u);
    EXPECT_EQ(book.best_ask(), 104u);            // 104 untouched
}

TEST_F(BookFixture, SellSweepsBidsDownward) {
    book.add_order(1, true, 100, 10);
    book.add_order(2, true, 98, 10);
    book.add_order(3, false, 95, 30);

    ASSERT_EQ(rec.fills.size(), 2u);
    expect_fill(rec.fills[0], 1, 3, 100, 10);
    expect_fill(rec.fills[1], 2, 3, 98, 10);
    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_EQ(book.best_ask(), 95u);
    EXPECT_EQ(book.volume_at(95), 10u);
}

TEST_F(BookFixture, CancelBestLevelThenCross) {
    book.add_order(1, false, 100, 10);
    book.add_order(2, false, 102, 10);
    EXPECT_TRUE(book.cancel_order(1));
    EXPECT_EQ(book.best_ask(), 102u);   // moved off the emptied level

    book.add_order(3, true, 101, 10);   // must not cross: best ask is now 102
    EXPECT_TRUE(rec.fills.empty());
    EXPECT_EQ(book.best_bid(), 101u);

    book.add_order(4, true, 102, 10);
    ASSERT_EQ(rec.fills.size(), 1u);
    expect_fill(rec.fills[0], 2, 4, 102, 10);
    EXPECT_FALSE(book.best_ask().has_value());
}

TEST_F(BookFixture, CancelMiddleOfQueue) {
    book.add_order(1, true, 100, 10);
    book.add_order(2, true, 100, 10);
    book.add_order(3, true, 100, 10);
    EXPECT_TRUE(book.cancel_order(2));
    EXPECT_FALSE(book.cancel_order(2));
    EXPECT_EQ(book.volume_at(100), 20u);

    book.add_order(4, false, 100, 20);
    ASSERT_EQ(rec.fills.size(), 2u);
    EXPECT_EQ(rec.fills[0].maker_id, 1u);
    EXPECT_EQ(rec.fills[1].maker_id, 3u);
    EXPECT_EQ(book.order_count(), 0u);
}

TEST_F(BookFixture, FilledOrderCannotBeCancelledAndIdIsReusable) {
    book.add_order(1, false, 100, 10);
    book.add_order(2, true, 100, 10);
    EXPECT_FALSE(book.cancel_order(1));
    EXPECT_FALSE(book.cancel_order(2));
    EXPECT_EQ(book.add_order(1, true, 90, 1), AddResult::Accepted);
}
