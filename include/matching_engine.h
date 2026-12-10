#pragma once
#include "order.h"
#include "memory_pool.h"
#include "order_index.h"
#include "level_bitmap.h"
#include <array>
#include <optional>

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

    // One execution between an incoming (taker) order and a resting (maker)
    // order. Executions happen at the maker's price.
    struct Fill {
        uint64_t maker_id;
        uint64_t taker_id;
        uint32_t price;
        uint32_t quantity;
        bool taker_is_buy;
    };

    // Plain function pointer + context: no allocation, no std::function.
    using FillHandler = void (*)(const Fill&, void* ctx);

    struct PriceLevel {
        Order* head = nullptr;
        Order* tail = nullptr;
        uint64_t volume = 0;   // sum of resting quantity at this level

        inline void append(Order* order) noexcept {
            order->next = nullptr;
            order->prev = tail;

            if (tail){
                tail->next = order;
            } else {
                head = order;
            }

            tail = order;
            volume += order->quantity;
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
            volume -= order->quantity;
        }
    };

    class LimitOrderBook {
        private:
            std::array<PriceLevel, MAX_PRICE_TICKS> bids{};
            std::array<PriceLevel, MAX_PRICE_TICKS> asks{};

            // One bit per non-empty level, so best price updates do not walk
            // empty ticks.
            LevelBitmap<MAX_PRICE_TICKS> bid_levels;
            LevelBitmap<MAX_PRICE_TICKS> ask_levels;

            uint32_t best_bid_ = 0;                 // 0 == no bids
            uint32_t best_ask_ = MAX_PRICE_TICKS;   // MAX_PRICE_TICKS == no asks

            OrderIndex order_map;
            OrderPool pool;

            FillHandler fill_handler = nullptr;
            void* fill_ctx = nullptr;

            void match(PriceLevel& level, uint64_t taker_id, bool taker_is_buy,
                       uint32_t price, uint32_t& qty) noexcept;
            void advance_best_ask() noexcept;
            void retreat_best_bid() noexcept;

        public:
            explicit LimitOrderBook(size_t capacity = 1000000)
                : order_map(capacity), pool(capacity) {}

            AddResult add_order(uint64_t id, bool is_buy, uint32_t price, uint32_t qty);
            bool cancel_order(uint64_t id);   // false if the ID is not resting

            // Called synchronously for every execution, in match order.
            void set_fill_handler(FillHandler handler, void* ctx = nullptr) noexcept {
                fill_handler = handler;
                fill_ctx = ctx;
            }

            // Convenience: any callable `void(const Fill&)`. The callable is
            // stored by reference and must outlive the book (or be replaced).
            template <class F>
            void set_fill_handler(F& callable) noexcept {
                set_fill_handler([](const Fill& f, void* ctx) { (*static_cast<F*>(ctx))(f); },
                                 &callable);
            }

            [[nodiscard]] std::optional<uint32_t> best_bid() const noexcept {
                if (best_bid_ == 0) return std::nullopt;
                return best_bid_;
            }
            [[nodiscard]] std::optional<uint32_t> best_ask() const noexcept {
                if (best_ask_ == MAX_PRICE_TICKS) return std::nullopt;
                return best_ask_;
            }

            // Resting quantity on one side at a price (0 if out of range).
            [[nodiscard]] uint64_t volume_at(bool is_buy, uint32_t price) const noexcept {
                if (price >= MAX_PRICE_TICKS) return 0;
                return is_buy ? bids[price].volume : asks[price].volume;
            }
            // Resting quantity at a price on whichever side holds it. The book
            // is never crossed, so at most one side is non-zero.
            [[nodiscard]] uint64_t volume_at(uint32_t price) const noexcept {
                return volume_at(true, price) + volume_at(false, price);
            }

            [[nodiscard]] size_t order_count() const noexcept { return order_map.size(); }
            [[nodiscard]] bool contains(uint64_t id) const noexcept { return order_map.find(id) != nullptr; }
    };

}
