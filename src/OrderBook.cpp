#include "OrderBook.h"
#include <iostream>
#include <algorithm>

namespace exchange {

    // Helper: Appends an order to the tail of the intrusive list
    void OrderBook::push_back(OrderQueue& queue, uint32_t order_idx) {
        Order& new_order = order_pool.get(order_idx);
        new_order.next = NULL_IDX;
        new_order.prev = queue.tail;

        if (queue.empty()) {
            queue.head = order_idx;
        } else {
            order_pool.get(queue.tail).next = order_idx;
        }
        queue.tail = order_idx;
    }

    // Helper: Takes an order out of the intrusive list, wherever it is
    void OrderBook::unlink(OrderQueue& queue, uint32_t order_idx) {
        const Order& order = order_pool.get(order_idx);

        if (order.prev != NULL_IDX) {
            order_pool.get(order.prev).next = order.next;
        } else {
            queue.head = order.next;
        }

        if (order.next != NULL_IDX) {
            order_pool.get(order.next).prev = order.prev;
        } else {
            queue.tail = order.prev;
        }
    }

    bool OrderBook::rest_order(BookSide& side, const Order& order) {
        uint32_t new_idx = order_pool.allocate();
        if (new_idx == NULL_IDX) return false;

        OrderQueue& queue = side.queues[order.price];
        if (queue.empty()) side.used_prices.set(order.price);

        order_pool.get(new_idx) = order; // Copy incoming data into the pool
        push_back(queue, new_idx);
        order_index.insert(order.id, new_idx);
        return true;
    }

    void OrderBook::remove_order(BookSide& side, uint32_t order_idx) {
        const Order& order = order_pool.get(order_idx);
        OrderQueue& queue = side.queues[order.price];

        unlink(queue, order_idx);
        if (queue.empty()) side.used_prices.clear(order.price);

        order_index.erase(order.id);
        order_pool.deallocate(order_idx); // Return index to the pool
    }

    bool OrderBook::cancel_order(uint64_t order_id) {
        uint32_t order_idx = order_index.find(order_id);
        if (order_idx == NULL_IDX) return false;

        remove_order(order_pool.get(order_idx).side == Side::Buy ? bids : asks, order_idx);
        return true;
    }

    std::span<const Execution> OrderBook::add_order(Order incoming_order) {
        executions.clear();

        if (incoming_order.price >= MAX_PRICE_TICKS) return executions;

        // A second resting order with the same ID could not be canceled anymore
        if (order_index.find(incoming_order.id) != NULL_IDX) return executions;

        const bool is_buy = incoming_order.side == Side::Buy;
        BookSide& own_side = is_buy ? bids : asks;
        BookSide& other_side = is_buy ? asks : bids;

        while (incoming_order.quantity > 0 && !other_side.used_prices.empty()) {
            const uint64_t best_price = is_buy ? other_side.used_prices.lowest() : other_side.used_prices.highest();
            if (is_buy ? best_price > incoming_order.price : best_price < incoming_order.price) break;

            // Retrieve the oldest resting order at this price using the pool and the head index
            uint32_t resting_idx = other_side.queues[best_price].head;
            Order& resting_order = order_pool.get(resting_idx);

            uint32_t fill_qty = std::min(incoming_order.quantity, resting_order.quantity);

            incoming_order.quantity -= fill_qty;
            resting_order.quantity -= fill_qty;

            executions.push_back({resting_order.id, incoming_order.id, fill_qty, best_price});

            if (resting_order.quantity == 0) {
                remove_order(other_side, resting_idx);
            }
        }

        // If the pool is full, the rest of the order is dropped
        if (incoming_order.quantity > 0) {
            rest_order(own_side, incoming_order);
        }

        return executions;
    }

    void OrderBook::print_book() const {
        std::cout << "\n[Zero-Allocation LOB Active]" << std::endl;
    }
}
