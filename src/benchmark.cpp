#include <benchmark/benchmark.h>
#include "types.h"
#include "OrderBook.h"
#include "RingBuffer.h"
#include <thread>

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

// Test 3: Passing orders from one thread to another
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
