#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace exchange {

    // Knows which prices have resting orders, and finds the lowest and highest of them in
    // three steps, however far apart the prices are.
    // Each bit of a layer says whether a 64-bit word of the layer below has any bit set.
    template<size_t PRICE_COUNT>
    class PriceBitmap {
    private:
        static_assert(PRICE_COUNT > 0 && PRICE_COUNT <= 64 * 64 * 64, "Three layers are not enough");

        std::array<uint64_t, (PRICE_COUNT + 63) / 64> prices{};       // One bit per price
        std::array<uint64_t, (PRICE_COUNT + 4095) / 4096> groups{};   // One bit per word of prices
        uint64_t top = 0;                                             // One bit per word of groups

        static uint64_t bit(size_t position) { return uint64_t{1} << (position % 64); }
        static size_t lowest_bit(uint64_t word) { return static_cast<size_t>(std::countr_zero(word)); }
        static size_t highest_bit(uint64_t word) { return 63 - static_cast<size_t>(std::countl_zero(word)); }

    public:
        bool empty() const { return top == 0; }

        void set(size_t price) {
            prices[price / 64] |= bit(price);
            groups[price / 4096] |= bit(price / 64);
            top |= bit(price / 4096);
        }

        void clear(size_t price) {
            prices[price / 64] &= ~bit(price);
            if (prices[price / 64] != 0) return;
            groups[price / 4096] &= ~bit(price / 64);
            if (groups[price / 4096] != 0) return;
            top &= ~bit(price / 4096);
        }

        // The bitmap must not be empty
        size_t lowest() const {
            const size_t group = lowest_bit(top);
            const size_t word = group * 64 + lowest_bit(groups[group]);
            return word * 64 + lowest_bit(prices[word]);
        }

        // The bitmap must not be empty
        size_t highest() const {
            const size_t group = highest_bit(top);
            const size_t word = group * 64 + highest_bit(groups[group]);
            return word * 64 + highest_bit(prices[word]);
        }
    };

}
