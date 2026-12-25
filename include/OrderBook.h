#pragma once

#include "types.h"
#include "OrderIndex.h"
#include "OrderQueue.h"
#include "MemoryPool.h"
#include "PriceBitmap.h"
#include <span>
#include <vector>

namespace exchange {

    constexpr size_t MAX_PRICE_TICKS = 100000; 
    constexpr size_t MAX_LIVE_ORDERS = 1000000;

    class OrderBook {
    private:
        // All resting buy orders, or all resting sell orders
        struct BookSide {
            // Array of lightweight heads/tails instead of heavy deques, indexed by price
            std::vector<OrderQueue> queues = std::vector<OrderQueue>(MAX_PRICE_TICKS);
            
            // The prices whose queue is not empty
            PriceBitmap<MAX_PRICE_TICKS> used_prices;
        };
        
        // The pre-allocated memory pool taking the place of standard allocators
        MemoryPool<Order> order_pool;
        
        // Order ID -> index in the pool, for all resting orders
        OrderIndex order_index;
        
        BookSide bids;
        BookSide asks;
        
        // The trades of the last add_order. An order trades at most once with each resting
        // order, so this never grows.
        std::vector<Execution> executions;

        // Private helpers to manage the intrusive linked list pointers
        void push_back(OrderQueue& queue, uint32_t order_idx);
        void unlink(OrderQueue& queue, uint32_t order_idx);
        
        // Stores an order in the pool, the index and the queue of its price level.
        // Returns false if the pool is full.
        bool rest_order(BookSide& side, const Order& order);
        
        // Undoes rest_order
        void remove_order(BookSide& side, uint32_t order_idx);

    public:
        // Constructor allocates all memory up front
        OrderBook() : order_pool(MAX_LIVE_ORDERS), order_index(MAX_LIVE_ORDERS), executions(MAX_LIVE_ORDERS) {}

        // Matches the order and rests what is left of it. Orders with a price that is out of
        // range, or with the ID of a resting order, are ignored.
        // Returns the trades. They are valid until the next call of add_order.
        std::span<const Execution> add_order(Order order);
        
        // Removes a resting order. Returns false if there is none with this ID, for example
        // because it was filled before.
        bool cancel_order(uint64_t order_id);
        
        void print_book() const; 
    };

}
