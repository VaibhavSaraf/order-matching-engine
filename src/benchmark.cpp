#include <benchmark/benchmark.h>
#include "types.h"
#include "OrderBook.h"

// Test 1: Simple resting order insertion
static void BM_OrderBookInsertion(benchmark::State& state) {
    exchange::OrderBook book;
    uint64_t id = 1;
    
    for (auto _ : state) {
        book.add_order({id++, 50000, 10, exchange::Side::Buy});
    }
}
BENCHMARK(BM_OrderBookInsertion);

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

BENCHMARK_MAIN();
