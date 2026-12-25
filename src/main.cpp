#include <iostream>
#include <thread>
#include "types.h"
#include "OrderBook.h"
#include "RingBuffer.h"
#include "TCPServer.h"

int main() {
    exchange::RingBuffer<exchange::Order, 1024> order_queue;
    exchange::RingBuffer<exchange::Execution, 1024> execution_queue; 
    exchange::OrderBook book;

    // 1. Gateway Thread: Spin up the live TCP Server on port 8080
    exchange::TCPServer gateway(8080, order_queue);
    std::thread gateway_thread([&gateway]() {
        gateway.start();
    });

    // 2. Market Data Thread: Prints executions
    std::thread market_data_thread([&execution_queue]() {
        while (true) { 
            auto optional_exec = execution_queue.pop();
            if (optional_exec.has_value()) {
                auto exec = optional_exec.value();
                std::cout << "[MARKET DATA] Trade! Maker ID: " << exec.maker_order_id 
                          << " | Taker ID: " << exec.taker_order_id 
                          << " | Qty: " << exec.quantity 
                          << " @ Price: " << exec.price << std::endl;
            }
        }
    });

    // 3. Engine Thread: Infinite loop matching orders
    std::cout << "[Engine Thread] Starting matching loop..." << std::endl;
    while (true) { 
        auto optional_order = order_queue.pop();
        
        if (optional_order.has_value()) {
            // The action comes from the network, so it can have any value
            if (optional_order->action == exchange::Action::Cancel) {
                book.cancel_order(optional_order->id);
                continue;
            }
            if (optional_order->action != exchange::Action::Add) continue;
            
            std::vector<exchange::Execution> trades = book.add_order(optional_order.value());
            
            for (const auto& trade : trades) {
                while(!execution_queue.push(trade));
            }
        }
    }

    gateway_thread.join();
    market_data_thread.join();

    return 0;
}
