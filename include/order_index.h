#pragma once
#include "order.h"
#include <cstddef>
#include <cstdint>
#include <memory>

namespace lob {

    // Fixed-capacity open-addressing hash table mapping order ID -> Order*.
    //
    // All memory is allocated once in the constructor. insert/find/erase never
    // allocate. Uses linear probing with backward-shift deletion, so there are
    // no tombstones and probe sequences stay short under insert/erase churn.
    //
    // The table is sized to the next power of two >= 2 * max_entries, which
    // keeps the load factor at or below 0.5.
    class OrderIndex {
        private:
            struct Slot {
                uint64_t key;
                Order* value;   // nullptr marks an empty slot
            };

            std::unique_ptr<Slot[]> slots;
            size_t mask;
            size_t max_entries;
            size_t count = 0;

            static size_t round_up_pow2(size_t n) noexcept {
                size_t p = 1;
                while (p < n) p <<= 1;
                return p;
            }

            // splitmix64 finalizer: good avalanche for sequential IDs.
            static inline uint64_t hash(uint64_t x) noexcept {
                x ^= x >> 30;
                x *= 0xbf58476d1ce4e5b9ULL;
                x ^= x >> 27;
                x *= 0x94d049bb133111ebULL;
                x ^= x >> 31;
                return x;
            }

        public:
            explicit OrderIndex(size_t max_entries_)
                : max_entries(max_entries_) {
                size_t cap = round_up_pow2(max_entries_ * 2 < 16 ? 16 : max_entries_ * 2);
                slots = std::make_unique<Slot[]>(cap);   // value-initialised: all empty
                mask = cap - 1;
            }

            [[nodiscard]] size_t size() const noexcept { return count; }

            [[nodiscard]] inline Order* find(uint64_t key) const noexcept {
                size_t i = hash(key) & mask;
                while (slots[i].value) {
                    if (slots[i].key == key) return slots[i].value;
                    i = (i + 1) & mask;
                }
                return nullptr;
            }

            // Returns false if the key already exists or the table is full.
            [[nodiscard]] inline bool insert(uint64_t key, Order* value) noexcept {
                if (count >= max_entries) [[unlikely]] return false;
                size_t i = hash(key) & mask;
                while (slots[i].value) {
                    if (slots[i].key == key) return false;
                    i = (i + 1) & mask;
                }
                slots[i] = {key, value};
                ++count;
                return true;
            }

            // Returns false if the key was not present.
            inline bool erase(uint64_t key) noexcept {
                size_t i = hash(key) & mask;
                while (slots[i].value) {
                    if (slots[i].key == key) break;
                    i = (i + 1) & mask;
                }
                if (!slots[i].value) return false;

                // Backward-shift deletion: pull later entries of the same
                // cluster into the hole if their home slot allows it.
                size_t hole = i;
                size_t j = i;
                while (true) {
                    j = (j + 1) & mask;
                    if (!slots[j].value) break;
                    size_t home = hash(slots[j].key) & mask;
                    // Move j into hole unless home lies cyclically in (hole, j].
                    bool home_between = (hole <= j) ? (hole < home && home <= j)
                                                    : (hole < home || home <= j);
                    if (!home_between) {
                        slots[hole] = slots[j];
                        hole = j;
                    }
                }
                slots[hole].value = nullptr;
                --count;
                return true;
            }
    };

}
