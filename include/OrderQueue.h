#pragma once

#include <cstdint>
#include "types.h"

namespace exchange {

    struct OrderQueue {
        uint32_t head = NULL_IDX;
        uint32_t tail = NULL_IDX;

        // Helper to check if this price level has any resting orders
        bool empty() const {
            return head == NULL_IDX;
        }
    };

}
