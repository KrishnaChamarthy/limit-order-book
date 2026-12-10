#include "matching_engine.h"
#include <algorithm>

namespace lob {

    // Called after the best ask level empties. The bitmap's npos equals
    // MAX_PRICE_TICKS, which is also the "no asks" sentinel.
    void LimitOrderBook::advance_best_ask() noexcept {
        best_ask_ = static_cast<uint32_t>(ask_levels.next_at_or_after(best_ask_ + 1));
    }

    // Called after the best bid level empties. Price 0 is never set, so
    // reaching it (or npos) means "no bids".
    void LimitOrderBook::retreat_best_bid() noexcept {
        size_t p = bid_levels.prev_at_or_before(best_bid_ - 1);
        best_bid_ = (p == bid_levels.npos) ? 0 : static_cast<uint32_t>(p);
    }

    // Fill `qty` against `level` in time priority until one is exhausted.
    void LimitOrderBook::match(PriceLevel& level, uint64_t taker_id, bool taker_is_buy,
                               uint32_t price, uint32_t& qty) noexcept {
        Order* resting = level.head;
        while (resting && qty > 0) {
            uint32_t fill_qty = std::min(qty, resting->quantity);
            qty -= fill_qty;
            resting->quantity -= fill_qty;
            level.volume -= fill_qty;

            if (fill_handler) {
                fill_handler(Fill{resting->order_id, taker_id, price, fill_qty, taker_is_buy}, fill_ctx);
            }

            if (resting->quantity == 0) {
                Order* next_resting = resting->next;
                level.remove(resting);   // quantity is 0, so volume is unchanged
                order_map.erase(resting->order_id);
                pool.deallocate(resting);
                resting = next_resting;
            }
        }
    }

    bool LimitOrderBook::cancel_order(uint64_t id) {
        Order* order = order_map.find(id);
        if (!order) [[unlikely]] {
            return false;
        }

        uint32_t price = order->price_tick;
        if (order->is_buy) {
            bids[price].remove(order);
            if (bids[price].head == nullptr) {
                bid_levels.clear(price);
                if (price == best_bid_) retreat_best_bid();
            }
        } else {
            asks[price].remove(order);
            if (asks[price].head == nullptr) {
                ask_levels.clear(price);
                if (price == best_ask_) advance_best_ask();
            }
        }

        order_map.erase(id);
        pool.deallocate(order);
        return true;
    }

    AddResult LimitOrderBook::add_order(uint64_t id, bool is_buy, uint32_t price, uint32_t qty) {
        if (price == 0 || price >= MAX_PRICE_TICKS) [[unlikely]] return AddResult::InvalidPrice;
        if (qty == 0) [[unlikely]] return AddResult::InvalidQuantity;
        if (order_map.find(id)) [[unlikely]] return AddResult::DuplicateId;
        // Reject up front rather than after a partial fill, so a rejected order
        // never has side effects on the book.
        if (pool.empty()) [[unlikely]] return AddResult::BookFull;

        if (is_buy) {
            // best_ask_ == MAX_PRICE_TICKS when there are no asks, and price is
            // always < MAX_PRICE_TICKS, so this loop cannot run past the array.
            while (qty > 0 && price >= best_ask_) {
                PriceLevel& level = asks[best_ask_];
                match(level, id, true, best_ask_, qty);
                if (level.head == nullptr) {
                    ask_levels.clear(best_ask_);
                    advance_best_ask();
                }
            }
        } else {
            // best_bid_ == 0 when there are no bids, and price is always >= 1,
            // so this loop terminates once the bid side is exhausted.
            while (qty > 0 && price <= best_bid_) {
                PriceLevel& level = bids[best_bid_];
                match(level, id, false, best_bid_, qty);
                if (level.head == nullptr) {
                    bid_levels.clear(best_bid_);
                    retreat_best_bid();
                }
            }
        }

        if (qty > 0) {
            Order* new_order = pool.allocate();
            new_order->order_id = id;
            new_order->is_buy = is_buy;
            new_order->price_tick = price;
            new_order->quantity = qty;

            (void)order_map.insert(id, new_order);
            if (is_buy) {
                bids[price].append(new_order);
                bid_levels.set(price);
                if (price > best_bid_) best_bid_ = price;
            } else {
                asks[price].append(new_order);
                ask_levels.set(price);
                if (price < best_ask_) best_ask_ = price;
            }
        }

        return AddResult::Accepted;
    }

}
