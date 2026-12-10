#pragma once
#include "order.h"
#include "memory_pool.h"
#include "order_index.h"
#include <array>

namespace lob {

    // Valid prices are 1 .. MAX_PRICE_TICKS - 1. Price 0 is reserved as the
    // "no bids" sentinel and MAX_PRICE_TICKS as the "no asks" sentinel.
    constexpr uint32_t MAX_PRICE_TICKS = 100000;

    enum class AddResult : uint8_t {
        Accepted,         // order matched and/or rested
        InvalidPrice,     // price == 0 || price >= MAX_PRICE_TICKS
        InvalidQuantity,  // qty == 0
        DuplicateId,      // an order with this ID is already resting
        BookFull,         // no free order slots; rejected before matching
    };

    struct PriceLevel {
        Order* head = nullptr;
        Order* tail = nullptr;

        inline void append(Order* order) noexcept {
            order->next = nullptr;
            order->prev = tail;

            if (tail){
                tail->next = order;
            } else {
                head = order;
            }

            tail = order;
        }

        inline void remove(Order* order) noexcept {
            if (order->prev){
                order->prev->next = order->next;
            } else {
                head = order->next;
            }
            if (order->next){
                order->next->prev = order->prev;
            } else {
                tail = order->prev;
            }
        }
    };

    class LimitOrderBook {
        private:
            std::array<PriceLevel, MAX_PRICE_TICKS> bids{};
            std::array<PriceLevel, MAX_PRICE_TICKS> asks{};
            
            uint32_t best_bid = 0;                 // 0 == no bids
            uint32_t best_ask = MAX_PRICE_TICKS;   // MAX_PRICE_TICKS == no asks

            OrderIndex order_map;

            OrderPool pool;

        public:
            explicit LimitOrderBook(size_t capacity = 1000000) : pool(capacity), order_map(capacity) {}

            AddResult add_order(uint64_t id, bool is_buy, uint32_t price, uint32_t qty);
            bool cancel_order(uint64_t id);   // false if the ID is not resting
    };

}