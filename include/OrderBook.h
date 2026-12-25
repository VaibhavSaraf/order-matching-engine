#pragma once

#include "types.h"
#include "OrderIndex.h"
#include "OrderQueue.h"
#include "MemoryPool.h"
#include <vector>

namespace exchange {

    constexpr size_t MAX_PRICE_TICKS = 100000; 
    constexpr size_t MAX_LIVE_ORDERS = 1000000;

    class OrderBook {
    private:
        // The pre-allocated memory pool taking the place of standard allocators
        MemoryPool<Order> order_pool;
        
        // Order ID -> index in the pool, for all resting orders
        OrderIndex order_index;
        
        // Arrays of lightweight heads/tails instead of heavy deques
        std::vector<OrderQueue> bids;
        std::vector<OrderQueue> asks;

        uint64_t best_bid_price = 0;
        uint64_t best_ask_price = MAX_PRICE_TICKS;

        // Private helpers to manage the intrusive linked list pointers
        void push_back(OrderQueue& queue, uint32_t order_idx);
        void unlink(OrderQueue& queue, uint32_t order_idx);
        
        // Stores an order in the pool, the index and the queue of its price level.
        // Returns false if the pool is full.
        bool rest_order(OrderQueue& queue, const Order& order);
        
        // Undoes rest_order
        void remove_order(OrderQueue& queue, uint32_t order_idx);

    public:
        // Constructor initializes the pool and the price level vectors instantly
        OrderBook() : order_pool(MAX_LIVE_ORDERS), order_index(MAX_LIVE_ORDERS), bids(MAX_PRICE_TICKS), asks(MAX_PRICE_TICKS) {}

        // Matches the order and rests what is left of it. Orders with a price that is out of
        // range, or with the ID of a resting order, are ignored.
        std::vector<Execution> add_order(Order order);
        
        // Removes a resting order. Returns false if there is none with this ID, for example
        // because it was filled before.
        bool cancel_order(uint64_t order_id);
        
        void print_book() const; 
    };

}
