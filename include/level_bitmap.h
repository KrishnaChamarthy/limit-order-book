#pragma once
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace lob {

    // Two-level bitset over price ticks: one bit per tick saying "this level
    // has resting orders", plus a summary bit per 64-tick word saying "this
    // word is non-zero". Finding the next non-empty level above or below a
    // price touches at most two leaf words and scans N/4096 summary words
    // (25 words for 100k ticks), instead of walking every empty tick.
    template <size_t N>
    class LevelBitmap {
        static constexpr size_t LEAF_WORDS = (N + 63) / 64;
        static constexpr size_t SUMMARY_WORDS = (LEAF_WORDS + 63) / 64;

        std::array<uint64_t, LEAF_WORDS> leaf{};
        std::array<uint64_t, SUMMARY_WORDS> summary{};

    public:
        static constexpr size_t npos = N;

        inline void set(size_t i) noexcept {
            leaf[i >> 6] |= uint64_t{1} << (i & 63);
            summary[i >> 12] |= uint64_t{1} << ((i >> 6) & 63);
        }

        inline void clear(size_t i) noexcept {
            size_t w = i >> 6;
            leaf[w] &= ~(uint64_t{1} << (i & 63));
            if (leaf[w] == 0) summary[w >> 6] &= ~(uint64_t{1} << (w & 63));
        }

        // Smallest set index >= i, or npos.
        [[nodiscard]] inline size_t next_at_or_after(size_t i) const noexcept {
            if (i >= N) return npos;
            size_t w = i >> 6;
            uint64_t bits = leaf[w] & (~uint64_t{0} << (i & 63));
            if (bits) return (w << 6) + std::countr_zero(bits);

            // Search the summary for the next non-empty leaf word after w.
            size_t sw = (w + 1) >> 6;
            if (sw >= SUMMARY_WORDS) return npos;
            uint64_t s = ((w + 1) & 63) ? summary[sw] & (~uint64_t{0} << ((w + 1) & 63)) : summary[sw];
            while (!s) {
                if (++sw >= SUMMARY_WORDS) return npos;
                s = summary[sw];
            }
            size_t lw = (sw << 6) + std::countr_zero(s);
            return (lw << 6) + std::countr_zero(leaf[lw]);
        }

        // Largest set index <= i, or npos.
        [[nodiscard]] inline size_t prev_at_or_before(size_t i) const noexcept {
            if (i >= N) i = N - 1;
            size_t w = i >> 6;
            uint64_t bits = leaf[w] & (~uint64_t{0} >> (63 - (i & 63)));
            if (bits) return (w << 6) + 63 - std::countl_zero(bits);

            if (w == 0) return npos;
            size_t prev_w = w - 1;
            size_t sw = prev_w >> 6;
            uint64_t s = summary[sw] & (~uint64_t{0} >> (63 - (prev_w & 63)));
            while (!s) {
                if (sw == 0) return npos;
                s = summary[--sw];
            }
            size_t lw = (sw << 6) + 63 - std::countl_zero(s);
            return (lw << 6) + 63 - std::countl_zero(leaf[lw]);
        }
    };

}
