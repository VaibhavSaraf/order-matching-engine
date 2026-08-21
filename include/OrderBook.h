#pragma once

#include "types.h"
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
        
        // Arrays of lightweight heads/tails instead of heavy deques
        std::vector<OrderQueue> bids;
        std::vector<OrderQueue> asks;

        uint64_t best_bid_price = 0;
        uint64_t best_ask_price = MAX_PRICE_TICKS;

        // Private helpers to manage the intrusive linked list pointers
        void push_back(OrderQueue& queue, uint32_t order_idx);
        uint32_t pop_front(OrderQueue& queue);

    public:
        // Constructor initializes the pool and the price level vectors instantly
        OrderBook() : order_pool(MAX_LIVE_ORDERS), bids(MAX_PRICE_TICKS), asks(MAX_PRICE_TICKS) {}

        std::vector<Execution> add_order(Order order);
        
        void print_book() const; 
    };

}
