#include <gtest/gtest.h>
#include "types.h"
#include "OrderBook.h"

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
