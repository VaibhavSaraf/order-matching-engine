#include <gtest/gtest.h>
#include "types.h"
#include "OrderBook.h"
#include "RingBuffer.h"
#include "TCPServer.h"
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <thread>

// Test 1: Verify a partial fill works correctly
TEST(OrderBookTest, PartialFillExecution) {
    exchange::OrderBook book;
    book.add_order({1, 50000, 10, exchange::Side::Sell}); 
    auto trades = book.add_order({2, 50000, 4, exchange::Side::Buy}); 

    ASSERT_EQ(trades.size(), 1); 
    EXPECT_EQ(trades[0].maker_order_id, 1);
    EXPECT_EQ(trades[0].taker_order_id, 2);
    EXPECT_EQ(trades[0].quantity, 4);
    EXPECT_EQ(trades[0].price, 50000);
}

// Test 2: Verify Price-Time Priority (FIFO)
TEST(OrderBookTest, QueuePriority) {
    exchange::OrderBook book;
    book.add_order({1, 49900, 10, exchange::Side::Buy}); 
    book.add_order({2, 49900, 10, exchange::Side::Buy}); 
    
    auto trades = book.add_order({3, 49900, 10, exchange::Side::Sell});

    ASSERT_EQ(trades.size(), 1);
    EXPECT_EQ(trades[0].maker_order_id, 1); 
    EXPECT_EQ(trades[0].quantity, 10);
}

// Test 3: Zero-Quantity Edge Case
// A malformed order from the network should be safely ignored, not crash the engine.
TEST(OrderBookTest, ZeroQuantityOrder) {
    exchange::OrderBook book;
    auto trades = book.add_order({1, 50000, 0, exchange::Side::Buy});
    
    EXPECT_EQ(trades.size(), 0); 
}

// Test 4: Memory Bounds Check
// MAX_PRICE_TICKS is 100,000. An order priced at 150,000 should be rejected 
// immediately to prevent a segmentation fault in our array.
TEST(OrderBookTest, PriceBoundsCheck) {
    exchange::OrderBook book;
    auto trades = book.add_order({1, 150000, 10, exchange::Side::Buy});
    
    EXPECT_EQ(trades.size(), 0);
}

// Test 5: Price-Level Exhaustion (Sweeping the LOB)
// A massive taker order should chew through multiple price levels and adjust the spread trackers.
TEST(OrderBookTest, PriceLevelExhaustion) {
    exchange::OrderBook book;
    
    // Setup two resting sellers at different prices
    book.add_order({1, 50000, 10, exchange::Side::Sell}); 
    book.add_order({2, 50100, 10, exchange::Side::Sell}); 

    // Taker buys 15 contracts, sweeping through 50000 and eating half of 50100
    auto trades = book.add_order({3, 50100, 15, exchange::Side::Buy});

    ASSERT_EQ(trades.size(), 2);
    
    // First trade must be the better price
    EXPECT_EQ(trades[0].price, 50000);
    EXPECT_EQ(trades[0].quantity, 10);
    
    // Second trade exhausts the remainder at the worse price
    EXPECT_EQ(trades[1].price, 50100);
    EXPECT_EQ(trades[1].quantity, 5);
}

// Test 6: Ring Buffer Limits
// One slot always stays free, so a buffer of size 4 holds 3 items.
TEST(RingBufferTest, FullAndEmpty) {
    exchange::RingBuffer<int, 4> queue;

    // Several rounds, so that the indices wrap around
    for (int round = 0; round < 5; ++round) {
        EXPECT_FALSE(queue.pop().has_value());
        EXPECT_TRUE(queue.push(1));
        EXPECT_TRUE(queue.push(2));
        EXPECT_TRUE(queue.push(3));
        EXPECT_FALSE(queue.push(4));
        EXPECT_EQ(queue.pop(), 1);
        EXPECT_TRUE(queue.push(4));
        EXPECT_EQ(queue.pop(), 2);
        EXPECT_EQ(queue.pop(), 3);
        EXPECT_EQ(queue.pop(), 4);
    }
}

// Test 7: Ring Buffer Between Two Threads
// The small buffer is often full and often empty. No item may be lost or reordered.
TEST(RingBufferTest, KeepsOrderBetweenThreads) {
    constexpr uint64_t COUNT = 200000;
    exchange::RingBuffer<uint64_t, 16> queue;

    std::thread producer([&queue]() {
        for (uint64_t i = 0; i < COUNT; ++i) {
            while (!queue.push(i)) std::this_thread::yield();
        }
    });

    uint64_t wrong_count = 0;
    for (uint64_t i = 0; i < COUNT; ++i) {
        auto item = queue.pop();
        while (!item) {
            std::this_thread::yield();
            item = queue.pop();
        }
        if (*item != i) ++wrong_count;
    }
    producer.join();

    EXPECT_EQ(wrong_count, 0);
}

// Test 8: Stopping the Server
// stop() must end start(), whether it is called before, during or after listen().
TEST(TCPServerTest, StopEndsStart) {
    for (int delay_ms : {0, 0, 0, 100}) {
        exchange::RingBuffer<exchange::Order, 1024> queue;
        exchange::TCPServer server(0, queue); // Port 0: the OS picks a free one
        std::promise<void> ended;
        std::thread gateway([&]() {
            server.start();
            ended.set_value();
        });

        std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        server.stop();
        if (ended.get_future().wait_for(std::chrono::seconds(10)) != std::future_status::ready) {
            std::cerr << "start() still runs after stop()" << std::endl;
            std::abort(); // The blocked thread cannot be joined
        }
        gateway.join();
    }
}
