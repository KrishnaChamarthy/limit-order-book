// Verifies that the hot path (add / cancel / match) performs no heap
// allocation once the book is constructed. Replaces global operator new and
// counts calls inside a measured window. Kept outside GoogleTest so that the
// framework's own allocations cannot interfere with the count.
#include "matching_engine.h"
#include <cstdio>
#include <cstdlib>
#include <new>

static bool g_counting = false;
static size_t g_allocs = 0;

void* operator new(std::size_t n) {
    if (g_counting) ++g_allocs;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) { return operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

int main() {
    auto* book = new lob::LimitOrderBook(100000);
    uint64_t filled = 0;
    auto on_fill = [&](const lob::Fill& f) { filled += f.quantity; };
    book->set_fill_handler(on_fill);

    g_counting = true;
    uint64_t id = 1;
    // Rest orders on both sides, cancel some, then cross the book repeatedly.
    for (int round = 0; round < 50; ++round) {
        for (uint32_t i = 0; i < 1000; ++i) {
            book->add_order(id++, true, 1000 + (i % 50), 10 + i % 7);
            book->add_order(id++, false, 1100 + (i % 50), 10 + i % 5);
        }
        for (uint64_t c = id - 2000; c < id; c += 3) book->cancel_order(c);
        book->add_order(id++, true, 1200, 5000);    // sweeps several ask levels
        book->add_order(id++, false, 900, 5000);    // sweeps several bid levels
    }
    g_counting = false;

    delete book;
    if (g_allocs != 0) {
        std::printf("FAIL: %zu heap allocations on the hot path\n", g_allocs);
        return 1;
    }
    if (filled == 0) {
        std::printf("FAIL: workload produced no fills\n");
        return 1;
    }
    std::printf("OK: 0 heap allocations across %llu orders (%llu shares filled)\n",
                (unsigned long long)id - 1, (unsigned long long)filled);
    return 0;
}
