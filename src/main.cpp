#include <cstdio>
#include "matching_engine.h"

// Small demo: rest a few orders, cross the book, print fills and the touch.
int main() {
    lob::LimitOrderBook book(1024);

    auto print_fill = [](const lob::Fill& f) {
        std::printf("fill: taker %llu %s %u @ %u from maker %llu\n",
                    (unsigned long long)f.taker_id, f.taker_is_buy ? "bought" : "sold",
                    f.quantity, f.price, (unsigned long long)f.maker_id);
    };
    book.set_fill_handler(print_fill);

    book.add_order(1, false, 101, 50);
    book.add_order(2, false, 102, 50);
    book.add_order(3, true, 99, 40);
    book.add_order(4, true, 102, 80);   // sweeps 101 fully, 30 of 102

    auto bid = book.best_bid(), ask = book.best_ask();
    std::printf("best bid %u, best ask %u, volume at 102: %llu\n",
                bid ? *bid : 0, ask ? *ask : 0, (unsigned long long)book.volume_at(102));
    return 0;
}
