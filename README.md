# Order Matching Engine

A limit order book and matching engine written in C++20. The goal was to build something that works like the core of a real exchange - price-time priority matching, no heap allocations while it processes orders, and lock-free communication between threads.

## What it does

Three threads work together in a pipeline:

```
TCP Gateway  ──→  Matching Engine  ──→  Market Data Output
 (network I/O)     (order book)          (trade feed)
```

- The **gateway** listens on a TCP socket, reads raw bytes off the wire and turns them into `Order` structs
- The **matching engine** maintains the order book, matches incoming orders against resting ones, and produces trade executions
- The **market data** thread picks up executions and prints them

Threads pass data through lock-free SPSC ring buffers — no mutexes anywhere in the pipeline.

## How an order flows

The path of one order, from the client to a trade, a place in the book, a cancel, or a drop:

```mermaid
flowchart TD
    client([Client]) -->|"Order as raw bytes over TCP"| gateway["Gateway thread<br/>reads one Order"]
    gateway -->|"wrong size"| badSize([Dropped])
    gateway -->|"Order, through order_queue"| action{"Engine thread:<br/>which action?"}
    action -->|Cancel| cancel(["cancel_order removes the<br/>resting order, if there is one"])
    action -->|Add| price{"price below MAX_PRICE_TICKS,<br/>and ID not in the book?"}
    price -->|no| badPrice([Dropped])
    price -->|yes| match["add_order matches at the<br/>best price, oldest first"]
    match -->|"Executions, through execution_queue"| print["Market data thread<br/>prints each trade"]
    match --> left{"quantity left?"}
    left -->|no| filled([Filled])
    left -->|yes| slot{"free slot in<br/>order_pool?"}
    slot -->|yes| resting(["Rests in bids or asks<br/>until matched or canceled"])
    slot -->|no| poolFull([Remaining quantity dropped])
```

The client is never told about a drop, or whether a cancel found its order. Executions are published after `add_order` returns. If a queue is full, the thread writing to it waits. For the steps inside `add_order`, see the [matching flowchart](docs/Implementation.md#order-matching-flowchart).

## How the matching works

When an order comes in, the engine checks if it can trade against the opposite side of the book. A buy order at price 50 will match against any resting sell orders at 50 or below, starting from the cheapest (best) ask. If multiple orders sit at the same price, the oldest one gets filled first (FIFO).

Whatever quantity can't be matched gets inserted into the book as a resting order.

A resting order can be canceled by its ID. An ID can be used again only after its order was filled or canceled.

## Performance

The main data structures were chosen to avoid the typical bottlenecks:

- **Array-indexed price levels** instead of `std::map` — looking up a price level is just `bids[price]`, O(1) instead of O(log n)
- **Pre-allocated memory pool** instead of `new`/`delete` — all 1M order slots are allocated at startup, so inserting an order just pops an index off a stack
- **Flat hash table** instead of `std::unordered_map` — finds an order by its ID for a cancel, without allocating memory per order
- **Intrusive linked lists** instead of `std::deque` — the next/prev pointers live inside the Order struct itself, so the queue nodes are in the same contiguous memory block
- **Bitmap of used prices** instead of a scan — finds the next best price in three steps, even if it is 100,000 prices away
- **Trades in a buffer that is allocated at startup** — `add_order` returns a view of it, which is valid until the next call

### Benchmark results

Ran with [Google Benchmark](https://github.com/google/benchmark), release build, `-O3`:

```
Benchmark (median of 3)        Time
----------------------------------------
BM_OrderBookInsertion       15.7 ns
BM_OrderBookMatching        18.3 ns
BM_OrderBookCancelFullBook   188 ns  (random order out of 1M)
BM_OrderBookCancelAndAdd    53.8 ns  (both together, 1,000 open orders)
BM_OrderBookEmptyPriceRange 53.8 ns  (2 orders and 2 cancels at opposite prices)
BM_OrderBookSweep           7.90 us  (add 100 orders, then trade with all of them)
BM_RingBufferTwoThreads     11.1 ns  (per order)
```

- **Insertion**: ~15 ns per order (~67M orders/sec)
- **Matching**: ~18 ns per trade execution (~55M trades/sec)
- **Cancel**: ~53 ns to cancel an order and add a new one. With 1M open orders, a cancel takes ~188 ns, because the order is usually not in the CPU cache
- **Ring buffer**: 8 to 14 ns to pass an order between two threads

Test machine: 4 cores / 8 threads @ 4 GHz, 32 KiB L1d (x4), 256 KiB L2 (x4), 8 MiB L3.

## Building

You need CMake 3.15+ and a C++20 compiler (GCC 10+, Clang 12+). Google Test and Google Benchmark are pulled in automatically via `FetchContent`.

```bash
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release ..
make -j$(nproc)
```

## Running

Start the engine in one terminal:

```bash
./engine
```

Send test orders from another:

```bash
./client
```

Run benchmarks:

```bash
./engine_benchmark
```

Run tests:

```bash
./engine_test
```

## Tests

Nineteen tests covering the main edge cases:

| Test          | Checks                                                          |
| ------------- | --------------------------------------------------------------- |
| Partial fill  | Buy 4 against a resting sell of 10 → trade for 4, 6 remain      |
| FIFO priority | Two buys at same price,  first one gets matched first           |
| Zero quantity | Order with qty=0 doesn't crash anything                         |
| Price bounds  | Price above 100K is rejected (would be an out-of-bounds access) |
| Level sweep   | Big buy chews through multiple price levels correctly           |
| Buffer limits | Ring buffer reports full and empty correctly after wrapping     |
| Buffer order  | 200K items pass between two threads, none lost or reordered     |
| Server stop   | `stop()` ends the accept loop, before, during or after `listen` |
| Cancel queue  | Canceling the first, middle or last order keeps the others in order |
| Cancel misses | Unknown, filled and already canceled orders return false        |
| Cancel best   | The rest of the best order is canceled, next price trades       |
| Duplicate ID  | An ID that is in the book is ignored, and free after a cancel   |
| Full pool     | A cancel makes room for a new order                             |
| Random orders | 200K random adds and cancels give the same trades as a simple book |
| Order index   | 100K random changes match `std::unordered_map`, with colliding IDs |
| Allocations   | Adding, canceling and matching never use the heap               |
| Price limits  | Orders at the lowest and highest price trade                    |
| Full sweep    | One order trades with 1M resting orders, best price first       |
| Price bitmap  | 200K random changes match `std::set`                            |

## Project layout

```
include/
  types.h          – Order, Execution structs, Side and Action enums
  MemoryPool.h     – Object pool (template, pre-allocated)
  OrderQueue.h     – Head/tail struct for the intrusive linked list
  OrderIndex.h     – Hash table from order ID to pool index
  PriceBitmap.h    – Finds the best price that has orders
  OrderBook.h      – The order book class
  RingBuffer.h     – Lock-free SPSC ring buffer (template)
  TCPServer.h      – TCP socket server

src/
  main.cpp         – Spins up the three threads
  OrderBook.cpp    – Matching, insertion and cancel logic
  TCPServer.cpp    – Socket setup and accept loop
  client.cpp       – Simple TCP client for testing
  benchmark.cpp    – Google Benchmark harness
  test.cpp         – Google Test suite
```

## Docs

- [Implementation details](docs/Implementation.md) — how each component works, class diagram, flowcharts
- [Explanation](docs/Explanation.md) — plain-English walkthrough of the whole system
