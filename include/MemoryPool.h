#pragma once

#include "types.h"
#include <vector>
#include <cstdint>

namespace exchange {

    template<typename T>
    class MemoryPool {
    private:
        // The actual block of contiguous memory holding our objects
        std::vector<T> pool;
        
        // A stack of available indices we can hand out
        std::vector<uint32_t> free_indices;

    public:
        // Constructor pre-allocates everything instantly up front
        MemoryPool(size_t capacity) {
            pool.resize(capacity);
            free_indices.reserve(capacity);
            
            // Populate the free list backwards so we hand out index 0 first
            for (size_t i = capacity; i > 0; --i) {
                free_indices.push_back(static_cast<uint32_t>(i - 1));
            }
        }

        // Returns the index of a free object in O(1) time
        uint32_t allocate() {
            if (free_indices.empty()) {
                return NULL_IDX; // Out of memory failsafe
            }
            uint32_t index = free_indices.back();
            free_indices.pop_back();
            return index;
        }

        // Returns the index back to the free stack in O(1) time
        void deallocate(uint32_t index) {
            free_indices.push_back(index);
        }

        // Retrieves the actual object reference based on the index
        T& get(uint32_t index) {
            return pool[index];
        }
    };

}
