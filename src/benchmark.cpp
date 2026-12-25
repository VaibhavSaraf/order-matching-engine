#include <benchmark/benchmark.h>
#include "types.h"
#include "OrderBook.h"
#include "RingBuffer.h"
#include <algorithm>
#include <numeric>
#include <random>
#include <thread>
#include <vector>

// Test 1: Simple resting order insertion
static void BM_OrderBookInsertion(benchmark::State& state) {
    exchange::OrderBook book;
    uint64_t id = 1;
    
    for (auto _ : state) {
        book.add_order({id++, 50000, 10, exchange::Side::Buy});
    }
}
// One iteration per slot of the memory pool. With more, the pool would be full and the
// benchmark would measure how fast orders are dropped.
BENCHMARK(BM_OrderBookInsertion)->Iterations(exchange::MAX_LIVE_ORDERS);

// Test 2: Aggressive orders triggering trade executions
static void BM_OrderBookMatching(benchmark::State& state) {
    exchange::OrderBook book;
    
    // Setup: Pre-fill the book with one massive resting Sell order 
    // to ensure the benchmark never runs out of liquidity to match against.
    book.add_order({1, 50100, 4000000000, exchange::Side::Sell});

    uint64_t taker_id = 2;
    
    // Benchmark the exact moment an aggressive Buy order crosses the spread
    for (auto _ : state) {
        // This triggers the execution logic and generates an Execution object
        book.add_order({taker_id++, 50100, 10, exchange::Side::Buy});
    }
}
BENCHMARK(BM_OrderBookMatching);

// Test 3: Canceling orders in random order, starting with a full book
static void BM_OrderBookCancelFullBook(benchmark::State& state) {
    exchange::OrderBook book;
    std::mt19937_64 gen(42);
    std::vector<uint64_t> ids(exchange::MAX_LIVE_ORDERS);
    std::iota(ids.begin(), ids.end(), 1);
    for (uint64_t id : ids) {
        book.add_order({id, 49000 + gen() % 1000, 10, exchange::Side::Buy});
    }
    std::shuffle(ids.begin(), ids.end(), gen);
    
    size_t next = 0;
    for (auto _ : state) {
        benchmark::DoNotOptimize(book.cancel_order(ids[next++]));
    }
}
BENCHMARK(BM_OrderBookCancelFullBook)->Iterations(exchange::MAX_LIVE_ORDERS);

// Test 4: Canceling a random order and adding a new one, with 1,000 open orders
static void BM_OrderBookCancelAndAdd(benchmark::State& state) {
    constexpr size_t OPEN_ORDERS = 1000;
    exchange::OrderBook book;
    std::mt19937_64 gen(42);
    std::vector<uint64_t> open_ids(OPEN_ORDERS);
    uint64_t next_id = 1;
    for (uint64_t& id : open_ids) {
        id = next_id++;
        book.add_order({id, 49990 + gen() % 10, 10, exchange::Side::Buy});
    }
    
    for (auto _ : state) {
        const uint64_t random = gen();
        uint64_t& id = open_ids[random % OPEN_ORDERS];
        benchmark::DoNotOptimize(book.cancel_order(id));
        id = next_id++;
        book.add_order({id, 49990 + (random >> 32) % 10, 10, exchange::Side::Buy});
    }
}
BENCHMARK(BM_OrderBookCancelAndAdd);

// Test 5: The best order goes away and the next price is far away
// One iteration is two orders and two cancels at opposite ends of the price range.
static void BM_OrderBookEmptyPriceRange(benchmark::State& state) {
    exchange::OrderBook book;
    uint64_t id = 1;
    
    for (auto _ : state) {
        book.add_order({id, 1, 10, exchange::Side::Sell});
        book.cancel_order(id++);
        book.add_order({id, exchange::MAX_PRICE_TICKS - 1, 10, exchange::Side::Buy});
        book.cancel_order(id++);
    }
}
BENCHMARK(BM_OrderBookEmptyPriceRange);

// Test 6: One order that trades with 100 orders at 100 prices
static void BM_OrderBookSweep(benchmark::State& state) {
    constexpr uint64_t ORDER_COUNT = 100;
    exchange::OrderBook book;
    uint64_t id = 1;
    
    // Includes adding the 100 orders
    for (auto _ : state) {
        for (uint64_t i = 0; i < ORDER_COUNT; ++i) {
            book.add_order({id++, 50000 + i, 10, exchange::Side::Sell});
        }
        auto trades = book.add_order({id++, 50000 + ORDER_COUNT, 10 * ORDER_COUNT, exchange::Side::Buy});
        benchmark::DoNotOptimize(trades.data());
    }
}
BENCHMARK(BM_OrderBookSweep);

// Test 7: Passing orders from one thread to another
static void BM_RingBufferTwoThreads(benchmark::State& state) {
    constexpr uint64_t ORDER_COUNT = 1000000;
    
    for (auto _ : state) {
        exchange::RingBuffer<exchange::Order, 1024> queue;
        std::thread producer([&queue]() {
            for (uint64_t id = 0; id < ORDER_COUNT; ++id) {
                while (!queue.push({id, 50000, 10, exchange::Side::Buy}));
            }
        });
        for (uint64_t received = 0; received < ORDER_COUNT;) {
            if (auto order = queue.pop()) {
                benchmark::DoNotOptimize(*order);
                ++received;
            }
        }
        producer.join();
    }
    // Shown as time per order
    state.counters["per_order"] = benchmark::Counter(static_cast<double>(ORDER_COUNT),
        benchmark::Counter::kIsIterationInvariantRate | benchmark::Counter::kInvert);
}
BENCHMARK(BM_RingBufferTwoThreads)->UseRealTime()->Unit(benchmark::kMillisecond);

BENCHMARK_MAIN();
