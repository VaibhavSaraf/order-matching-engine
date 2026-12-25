#include <gtest/gtest.h>
#include "types.h"
#include "OrderBook.h"
#include "OrderIndex.h"
#include "PriceBitmap.h"
#include "RingBuffer.h"
#include "TCPServer.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <future>
#include <iostream>
#include <map>
#include <new>
#include <random>
#include <set>
#include <thread>
#include <unordered_map>
#include <vector>

// Counts the heap allocations of this thread, for the tests that forbid them.
// All forms of new and delete that are used must be replaced together, so that they fit
// each other. If GCC inlined only one of them, it would warn that they do not.
static thread_local size_t allocation_count = 0;

[[gnu::noinline]] void* operator new(size_t size, const std::nothrow_t&) noexcept {
    ++allocation_count;
    return std::malloc(size);
}
[[gnu::noinline]] void* operator new(size_t size) {
    if (void* memory = operator new(size, std::nothrow)) return memory;
    throw std::bad_alloc();
}
[[gnu::noinline]] void operator delete(void* memory) noexcept { std::free(memory); }
[[gnu::noinline]] void operator delete(void* memory, size_t) noexcept { std::free(memory); }
[[gnu::noinline]] void operator delete(void* memory, const std::nothrow_t&) noexcept { std::free(memory); }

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

// Test 9: Cancel Keeps the Order of the Others
// Cancels the first, a middle and the last order of a price level.
TEST(OrderBookTest, CancelKeepsQueueOrder) {
    exchange::OrderBook book;
    for (uint64_t id = 1; id <= 5; ++id) {
        book.add_order({id, 50000, 10, exchange::Side::Sell});
    }
    EXPECT_TRUE(book.cancel_order(1));
    EXPECT_TRUE(book.cancel_order(3));
    EXPECT_TRUE(book.cancel_order(5));
    book.add_order({6, 50000, 10, exchange::Side::Sell});

    auto trades = book.add_order({7, 50000, 100, exchange::Side::Buy});

    ASSERT_EQ(trades.size(), 3);
    EXPECT_EQ(trades[0].maker_order_id, 2);
    EXPECT_EQ(trades[1].maker_order_id, 4);
    EXPECT_EQ(trades[2].maker_order_id, 6);
}

// Test 10: Orders That Cannot Be Canceled
TEST(OrderBookTest, CancelOnlyRestingOrders) {
    exchange::OrderBook book;
    EXPECT_FALSE(book.cancel_order(1)); // Never existed

    book.add_order({1, 50000, 10, exchange::Side::Buy});
    EXPECT_TRUE(book.cancel_order(1));
    EXPECT_FALSE(book.cancel_order(1)); // Canceled before

    book.add_order({2, 50000, 10, exchange::Side::Buy});
    book.add_order({3, 50000, 4, exchange::Side::Sell});
    EXPECT_FALSE(book.cancel_order(3)); // Filled at once
    book.add_order({4, 50000, 6, exchange::Side::Sell});
    EXPECT_FALSE(book.cancel_order(2)); // Filled in two parts
}

// Test 11: Cancel a Partially Filled Order, and the Best Price Afterwards
TEST(OrderBookTest, CancelRestOfBestOrder) {
    exchange::OrderBook book;
    book.add_order({1, 50000, 10, exchange::Side::Sell});
    book.add_order({2, 50100, 10, exchange::Side::Sell});
    book.add_order({3, 50000, 4, exchange::Side::Buy});
    EXPECT_TRUE(book.cancel_order(1)); // 6 of 10 were left

    auto trades = book.add_order({4, 50100, 10, exchange::Side::Buy});

    ASSERT_EQ(trades.size(), 1);
    EXPECT_EQ(trades[0].maker_order_id, 2);
    EXPECT_EQ(trades[0].price, 50100);
}

// Test 12: Order IDs Are Unique While the Order Rests
TEST(OrderBookTest, DuplicateId) {
    exchange::OrderBook book;
    book.add_order({1, 50000, 10, exchange::Side::Buy});
    book.add_order({1, 49000, 10, exchange::Side::Buy});              // Ignored
    EXPECT_TRUE(book.add_order({1, 50000, 5, exchange::Side::Sell}).empty()); // Ignored
    EXPECT_TRUE(book.cancel_order(1));
    EXPECT_FALSE(book.cancel_order(1));

    // The ID is free again
    book.add_order({1, 49000, 10, exchange::Side::Buy});
    EXPECT_EQ(book.add_order({2, 49000, 10, exchange::Side::Sell}).size(), 1);
}

// Test 13: Cancel Frees the Memory Pool Slot
TEST(OrderBookTest, CancelMakesRoomInFullPool) {
    exchange::OrderBook book;
    for (uint64_t id = 1; id <= exchange::MAX_LIVE_ORDERS; ++id) {
        book.add_order({id, 50000, 1, exchange::Side::Buy});
    }
    const uint64_t new_id = exchange::MAX_LIVE_ORDERS + 1;
    book.add_order({new_id, 50000, 1, exchange::Side::Buy}); // Dropped, the pool is full
    EXPECT_FALSE(book.cancel_order(new_id));

    EXPECT_TRUE(book.cancel_order(500));
    book.add_order({new_id, 50000, 1, exchange::Side::Buy});
    EXPECT_TRUE(book.cancel_order(new_id));
}

// Test 14: Random Orders Against a Simple Book
// The simple book uses only standard containers and searches through them.
TEST(OrderBookTest, RandomOrdersMatchSimpleBook) {
    struct SimpleOrder { uint64_t id; uint32_t quantity; };
    using Levels = std::map<uint64_t, std::deque<SimpleOrder>>;
    Levels bids, asks;
    
    exchange::OrderBook book;
    std::mt19937_64 gen(42);
    
    for (int step = 0; step < 200000; ++step) {
        // Few IDs, so that duplicates and cancels of missing orders are common
        const uint64_t id = gen() % 500 * 64;
        auto find_order = [&](Levels& levels, bool erase) {
            for (auto level = levels.begin(); level != levels.end(); ++level) {
                auto& queue = level->second;
                for (auto order = queue.begin(); order != queue.end(); ++order) {
                    if (order->id != id) continue;
                    if (erase) queue.erase(order);
                    if (queue.empty()) levels.erase(level);
                    return true;
                }
            }
            return false;
        };
        
        if (gen() % 2 == 0) {
            const bool expected = find_order(bids, true) || find_order(asks, true);
            ASSERT_EQ(book.cancel_order(id), expected) << "step " << step;
            continue;
        }
        
        const bool is_buy = gen() % 2 == 0;
        const uint64_t price = 50000 + gen() % 40 - (is_buy ? 25 : 15);
        uint32_t quantity = static_cast<uint32_t>(1 + gen() % 20);
        const auto trades = book.add_order({id, price, quantity,
                                            is_buy ? exchange::Side::Buy : exchange::Side::Sell});
        
        std::vector<exchange::Execution> expected;
        if (!find_order(bids, false) && !find_order(asks, false)) {
            Levels& other_side = is_buy ? asks : bids;
            while (quantity > 0 && !other_side.empty()) {
                auto level = is_buy ? other_side.begin() : std::prev(other_side.end());
                if (is_buy ? level->first > price : level->first < price) break;
                
                SimpleOrder& maker = level->second.front();
                const uint32_t fill = std::min(quantity, maker.quantity);
                expected.push_back({maker.id, id, fill, level->first});
                quantity -= fill;
                maker.quantity -= fill;
                if (maker.quantity == 0) level->second.pop_front();
                if (level->second.empty()) other_side.erase(level);
            }
            if (quantity > 0) (is_buy ? bids : asks)[price].push_back({id, quantity});
        }
        
        ASSERT_EQ(trades.size(), expected.size()) << "step " << step;
        for (size_t i = 0; i < trades.size(); ++i) {
            ASSERT_EQ(trades[i].maker_order_id, expected[i].maker_order_id) << "step " << step;
            ASSERT_EQ(trades[i].taker_order_id, expected[i].taker_order_id) << "step " << step;
            ASSERT_EQ(trades[i].quantity, expected[i].quantity) << "step " << step;
            ASSERT_EQ(trades[i].price, expected[i].price) << "step " << step;
        }
    }
}

// Test 15: Order Index Under Collisions
// A small table that is half full, with ID patterns that share slots.
TEST(OrderIndexTest, MatchesUnorderedMap) {
    for (uint64_t id_step : {uint64_t{1}, uint64_t{64}, uint64_t{1} << 40}) {
        constexpr size_t MAX_ORDERS = 256;
        exchange::OrderIndex index(MAX_ORDERS);
        std::unordered_map<uint64_t, uint32_t> expected;
        std::mt19937_64 gen(42);
        
        for (uint32_t step = 0; step < 100000; ++step) {
            const uint64_t id = gen() % 400 * id_step;
            const auto entry = expected.find(id);
            ASSERT_EQ(index.find(id), entry == expected.end() ? exchange::NULL_IDX : entry->second);
            
            if (entry != expected.end()) {
                index.erase(id);
                expected.erase(entry);
            } else if (expected.size() < MAX_ORDERS) {
                index.insert(id, step);
                expected[id] = step;
            }
        }
        for (const auto& [id, pool_idx] : expected) {
            EXPECT_EQ(index.find(id), pool_idx);
        }
    }
}

// Test 16: No Heap Allocations After Startup
TEST(OrderBookTest, NoHeapAllocations) {
    exchange::OrderBook book;
    const size_t count_before = allocation_count;
    
    for (uint64_t id = 1; id <= 1000; ++id) {
        book.add_order({id, 50000 + id, 10, exchange::Side::Sell});
    }
    const bool canceled = book.cancel_order(500);
    const size_t trade_count = book.add_order({1001, 60000, 20000, exchange::Side::Buy}).size();
    
    EXPECT_EQ(allocation_count, count_before);
    EXPECT_TRUE(canceled);
    EXPECT_EQ(trade_count, 999);
}

// Test 17: Lowest and Highest Price
TEST(OrderBookTest, PricesAtBothEnds) {
    exchange::OrderBook book;
    const uint64_t max_price = exchange::MAX_PRICE_TICKS - 1;
    
    book.add_order({1, 0, 10, exchange::Side::Buy});
    auto trades = book.add_order({2, 0, 10, exchange::Side::Sell});
    ASSERT_EQ(trades.size(), 1);
    EXPECT_EQ(trades[0].price, 0);
    
    book.add_order({3, max_price, 10, exchange::Side::Sell});
    trades = book.add_order({4, max_price, 10, exchange::Side::Buy});
    ASSERT_EQ(trades.size(), 1);
    EXPECT_EQ(trades[0].price, max_price);
}

// Test 18: One Order Trades With a Full Book
// This is the most trades that one order can cause.
TEST(OrderBookTest, SweepFullBook) {
    exchange::OrderBook book;
    for (uint64_t id = 1; id <= exchange::MAX_LIVE_ORDERS; ++id) {
        book.add_order({id, id % exchange::MAX_PRICE_TICKS, 1, exchange::Side::Sell});
    }
    const size_t count_before = allocation_count;
    const auto trades = book.add_order({exchange::MAX_LIVE_ORDERS + 1, exchange::MAX_PRICE_TICKS - 1,
                                        exchange::MAX_LIVE_ORDERS, exchange::Side::Buy});
    
    EXPECT_EQ(allocation_count, count_before);
    ASSERT_EQ(trades.size(), exchange::MAX_LIVE_ORDERS);
    EXPECT_TRUE(std::is_sorted(trades.begin(), trades.end(),
        [](const auto& a, const auto& b) { return a.price < b.price; }));
}

// Test 19: Price Bitmap Against std::set
TEST(PriceBitmapTest, MatchesSet) {
    constexpr size_t PRICE_COUNT = 100000;
    exchange::PriceBitmap<PRICE_COUNT> bitmap;
    std::set<size_t> expected;
    std::mt19937_64 gen(42);
    
    for (int step = 0; step < 200000; ++step) {
        // Between 0 and about 50 prices are in use, spread over the whole range or close together
        const size_t price = step % 2000 < 1000 ? gen() % 100 * 1010 : 65500 + gen() % 100;
        if (expected.count(price) != 0) {
            bitmap.clear(price);
            expected.erase(price);
        } else {
            bitmap.set(price);
            expected.insert(price);
        }
        
        // Empty the bitmap from time to time
        while (step % 1000 == 999 && !expected.empty()) {
            ASSERT_EQ(bitmap.lowest(), *expected.begin());
            bitmap.clear(*expected.begin());
            expected.erase(expected.begin());
        }
        
        ASSERT_EQ(bitmap.empty(), expected.empty());
        if (!expected.empty()) {
            ASSERT_EQ(bitmap.lowest(), *expected.begin());
            ASSERT_EQ(bitmap.highest(), *expected.rbegin());
        }
    }
}
