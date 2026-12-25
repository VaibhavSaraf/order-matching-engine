#pragma once

#include <cstdint>

namespace exchange {

    enum class Side : uint8_t {
        Buy,
        Sell
    };

    // What the engine should do with an Order it receives
    enum class Action : uint8_t {
        Add,
        Cancel  // Only the id is used
    };

    // A constant to represent a "null pointer" in our array-based list
    constexpr uint32_t NULL_IDX = ~0; 

    struct Order {
        uint64_t id;
        uint64_t price;
        uint32_t quantity;
        Side side;
        Action action = Action::Add;
        
        // Intrusive Linked List pointers (storing the array index)
        uint32_t next = NULL_IDX;
        uint32_t prev = NULL_IDX;
    };
    static_assert(sizeof(Order) == 32, "Two orders should fit into one cache line");

    struct Execution {
        uint64_t maker_order_id;
        uint64_t taker_order_id;
        uint32_t quantity;
        uint64_t price;
    };

}
