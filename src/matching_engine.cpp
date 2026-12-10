#include "matching_engine.h"
#include <algorithm>

namespace lob {

    bool LimitOrderBook::cancel_order(uint64_t id) {
        Order* order = order_map.find(id);
        if (!order) [[unlikely]] {
            return false;
        }

        if (order->is_buy){
            bids[order->price_tick].remove(order);
        } else {
            asks[order->price_tick].remove(order);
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
            // best_ask == MAX_PRICE_TICKS when there are no asks, and price is
            // always < MAX_PRICE_TICKS, so this loop cannot run past the array.
            while(qty > 0 && price >= best_ask){
                PriceLevel& level = asks[best_ask];
                Order* resting = level.head;

                while(resting && qty > 0){
                    uint32_t fill_qty = std::min(qty, resting->quantity);
                    qty -= fill_qty;
                    resting->quantity -= fill_qty;

                    if (resting->quantity == 0){
                        Order* next_resting = resting->next;
                        level.remove(resting);
                        order_map.erase(resting->order_id);
                        pool.deallocate(resting);
                        resting = next_resting;
                    }
                }

                if (level.head == nullptr){
                    do {
                        best_ask++;
                    } while(best_ask < MAX_PRICE_TICKS && asks[best_ask].head == nullptr);
                }
            }

            if (qty > 0){
                Order* new_order = pool.allocate();
                new_order->order_id = id;
                new_order->is_buy = true;
                new_order->price_tick = price;
                new_order->quantity = qty;

                bids[price].append(new_order);
                (void)order_map.insert(id, new_order);

                if (price > best_bid){
                    best_bid = price;
                }
            }
        } else {
            // best_bid == 0 when there are no bids, and price is always >= 1,
            // so this loop terminates once the bid side is exhausted.
            while(qty > 0 && price <= best_bid){
                PriceLevel& level = bids[best_bid];
                Order* resting = level.head;

                while(resting && qty > 0){
                    uint32_t fill_qty = std::min(qty, resting->quantity);
                    qty -= fill_qty;
                    resting->quantity -= fill_qty;

                    if (resting->quantity == 0){
                        Order* next_resting = resting->next;
                        level.remove(resting);
                        order_map.erase(resting->order_id);
                        pool.deallocate(resting);
                        resting = next_resting;
                    }
                }

                if (level.head == nullptr){
                    do {
                        best_bid--;
                    } while (best_bid > 0 && bids[best_bid].head == nullptr);
                }
            }

            if (qty > 0){
                Order* new_order = pool.allocate();
                new_order->order_id = id;
                new_order->is_buy = false;
                new_order->price_tick = price;
                new_order->quantity = qty;

                asks[price].append(new_order);
                (void)order_map.insert(id, new_order);

                if (price < best_ask){
                    best_ask = price;
                }
            }
        }

        return AddResult::Accepted;
    }

}
