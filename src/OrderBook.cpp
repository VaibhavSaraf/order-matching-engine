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

    // Helper: Pops an order from the head of the intrusive list
    uint32_t OrderBook::pop_front(OrderQueue& queue) {
        if (queue.empty()) return NULL_IDX;
        
        uint32_t front_idx = queue.head;
        Order& front_order = order_pool.get(front_idx);
        
        queue.head = front_order.next;
        if (queue.head != NULL_IDX) {
            order_pool.get(queue.head).prev = NULL_IDX;
        } else {
            queue.tail = NULL_IDX; // Queue is empty
        }
        
        return front_idx;
    }

    std::vector<Execution> OrderBook::add_order(Order incoming_order) {
        std::vector<Execution> executions;

        if (incoming_order.price >= MAX_PRICE_TICKS) return executions; 

        if (incoming_order.side == Side::Buy) {
            
            while (incoming_order.quantity > 0 && best_ask_price <= incoming_order.price) {
                if (best_ask_price >= MAX_PRICE_TICKS) break;
                
                OrderQueue& ask_queue = asks[best_ask_price];
                
                if (ask_queue.empty()) {
                    best_ask_price++;
                    continue;
                }

                // Retrieve the resting order data using the pool and the head index
                uint32_t resting_idx = ask_queue.head;
                Order& resting_ask = order_pool.get(resting_idx);
                
                uint32_t fill_qty = std::min(incoming_order.quantity, resting_ask.quantity);
                
                incoming_order.quantity -= fill_qty;
                resting_ask.quantity -= fill_qty;

                executions.push_back({resting_ask.id, incoming_order.id, fill_qty, best_ask_price});

                if (resting_ask.quantity == 0) {
                    pop_front(ask_queue);
                    order_pool.deallocate(resting_idx); // Return index to the pool
                }
            }
            
            if (incoming_order.quantity > 0) {
                uint32_t new_idx = order_pool.allocate();
                if (new_idx != NULL_IDX) {
                    order_pool.get(new_idx) = incoming_order; // Copy incoming data into the pool
                    push_back(bids[incoming_order.price], new_idx);
                    if (incoming_order.price > best_bid_price) {
                        best_bid_price = incoming_order.price;
                    }
                }
            }

        } else {
            
            while (incoming_order.quantity > 0 && best_bid_price >= incoming_order.price) {
                if (best_bid_price == 0) break;
                
                OrderQueue& bid_queue = bids[best_bid_price];
                
                if (bid_queue.empty()) {
                    best_bid_price--;
                    continue;
                }

                uint32_t resting_idx = bid_queue.head;
                Order& resting_bid = order_pool.get(resting_idx);
                
                uint32_t fill_qty = std::min(incoming_order.quantity, resting_bid.quantity);
                
                incoming_order.quantity -= fill_qty;
                resting_bid.quantity -= fill_qty;

                executions.push_back({resting_bid.id, incoming_order.id, fill_qty, best_bid_price});

                if (resting_bid.quantity == 0) {
                    pop_front(bid_queue);
                    order_pool.deallocate(resting_idx);
                }
            }
            
            if (incoming_order.quantity > 0) {
                uint32_t new_idx = order_pool.allocate();
                if (new_idx != NULL_IDX) {
                    order_pool.get(new_idx) = incoming_order;
                    push_back(asks[incoming_order.price], new_idx);
                    if (incoming_order.price < best_ask_price) {
                        best_ask_price = incoming_order.price;
                    }
                }
            }
        }

        return executions;
    }

    void OrderBook::print_book() const {
        std::cout << "\n[Zero-Allocation LOB Active]" << std::endl;
    }
}
