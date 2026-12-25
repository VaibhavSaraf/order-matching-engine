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

    bool OrderBook::rest_order(OrderQueue& queue, const Order& order) {
        uint32_t new_idx = order_pool.allocate();
        if (new_idx == NULL_IDX) return false;

        order_pool.get(new_idx) = order; // Copy incoming data into the pool
        push_back(queue, new_idx);
        order_index.insert(order.id, new_idx);
        return true;
    }

    void OrderBook::remove_order(OrderQueue& queue, uint32_t order_idx) {
        unlink(queue, order_idx);
        order_index.erase(order_pool.get(order_idx).id);
        order_pool.deallocate(order_idx); // Return index to the pool
    }

    bool OrderBook::cancel_order(uint64_t order_id) {
        uint32_t order_idx = order_index.find(order_id);
        if (order_idx == NULL_IDX) return false;

        // If the level is empty now, the best price is corrected by the next order that
        // tries to match, as after a fill
        const Order& order = order_pool.get(order_idx);
        remove_order(order.side == Side::Buy ? bids[order.price] : asks[order.price], order_idx);
        return true;
    }

    std::vector<Execution> OrderBook::add_order(Order incoming_order) {
        std::vector<Execution> executions;

        if (incoming_order.price >= MAX_PRICE_TICKS) return executions; 

        // A second resting order with the same ID could not be canceled anymore
        if (order_index.find(incoming_order.id) != NULL_IDX) return executions;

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
                    remove_order(ask_queue, resting_idx);
                }
            }
            
            if (incoming_order.quantity > 0 && rest_order(bids[incoming_order.price], incoming_order)) {
                best_bid_price = std::max(best_bid_price, incoming_order.price);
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
                    remove_order(bid_queue, resting_idx);
                }
            }
            
            if (incoming_order.quantity > 0 && rest_order(asks[incoming_order.price], incoming_order)) {
                best_ask_price = std::min(best_ask_price, incoming_order.price);
            }
        }

        return executions;
    }

    void OrderBook::print_book() const {
        std::cout << "\n[Zero-Allocation LOB Active]" << std::endl;
    }
}
