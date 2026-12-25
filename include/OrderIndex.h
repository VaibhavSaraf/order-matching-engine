#pragma once

#include "types.h"
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace exchange {

    // Finds the memory pool index of a resting order by its ID.
    // A hash table in one block that is allocated at startup and never grows. At least half
    // of the slots stay free, which keeps searches short.
    class OrderIndex {
    private:
        struct Slot {
            uint64_t order_id = 0;
            uint32_t pool_idx = NULL_IDX;  // NULL_IDX: the slot is free
        };

        std::vector<Slot> slots;
        size_t mask;
        int shift;

        // IDs that differ only in this many low bits are next to each other in the table.
        // New orders usually have consecutive IDs, so most of them use memory that is in
        // the cache already. Spreading all IDs makes inserting an order twice as slow.
        static constexpr int BLOCK_BITS = 6;
        static constexpr size_t BLOCK_SIZE = size_t{1} << BLOCK_BITS;

        // The slot where the search for an ID starts
        size_t home(uint64_t order_id) const {
            // Multiplying by 2^64 / golden ratio spreads the blocks over the table
            const uint64_t block = ((order_id >> BLOCK_BITS) * 0x9E3779B97F4A7C15ull) >> shift;
            return static_cast<size_t>((block << BLOCK_BITS) | (order_id & (BLOCK_SIZE - 1)));
        }

        // The slot that holds the ID, or the free slot where it belongs
        size_t find_slot(uint64_t order_id) const {
            size_t slot = home(order_id);
            while (slots[slot].pool_idx != NULL_IDX && slots[slot].order_id != order_id) {
                slot = (slot + 1) & mask;
            }
            return slot;
        }

    public:
        // max_orders: the most orders that are ever in the index at the same time
        explicit OrderIndex(size_t max_orders)
            : slots(std::bit_ceil(std::max(max_orders * 2, BLOCK_SIZE * 2))),
              mask(slots.size() - 1),
              shift(64 - std::countr_zero(slots.size()) + BLOCK_BITS) {}

        // Returns NULL_IDX if there is no such order
        uint32_t find(uint64_t order_id) const {
            return slots[find_slot(order_id)].pool_idx;
        }

        // The ID must not be in the index yet
        void insert(uint64_t order_id, uint32_t pool_idx) {
            slots[find_slot(order_id)] = {order_id, pool_idx};
        }

        void erase(uint64_t order_id) {
            size_t gap = find_slot(order_id);
            if (slots[gap].pool_idx == NULL_IDX) return;

            // A search stops at a free slot. So move later entries into the gap if it lies
            // between their first slot and the slot they are in.
            for (size_t slot = (gap + 1) & mask; slots[slot].pool_idx != NULL_IDX; slot = (slot + 1) & mask) {
                size_t distance_to_home = (slot - home(slots[slot].order_id)) & mask;
                size_t distance_to_gap = (slot - gap) & mask;
                if (distance_to_home >= distance_to_gap) {
                    slots[gap] = slots[slot];
                    gap = slot;
                }
            }
            slots[gap].pool_idx = NULL_IDX;
        }
    };

}
