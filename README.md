# Order Matching Engine

A limit order book and matching engine written in C++20. The goal was to build something that works like the core of a real exchange - price-time priority matching, zero heap allocations during order processing, and lock-free communication between threads.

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

The path of one order, from the client to a trade, a place in the book, or a drop:

```mermaid
flowchart TD
    client([Client]) -->|"Order as raw bytes over TCP"| gateway["Gateway thread<br/>reads one Order"]
    gateway -->|"wrong size"| badSize([Dropped])
    gateway -->|"Order, through order_queue"| price{"Engine thread:<br/>price below<br/>MAX_PRICE_TICKS?"}
    price -->|no| badPrice([Dropped])
    price -->|yes| match["add_order matches at the<br/>best price, oldest first"]
    match -->|"Executions, through execution_queue"| print["Market data thread<br/>prints each trade"]
    match --> left{"quantity left?"}
    left -->|no| filled([Filled])
    left -->|yes| slot{"free slot in<br/>order_pool?"}
    slot -->|yes| resting(["Rests in bids or asks<br/>until a later order matches"])
    slot -->|no| poolFull([Remaining quantity dropped])
```

The client is never told about a drop. Executions are published after `add_order` returns. If a queue is full, the thread writing to it waits. For the steps inside `add_order`, see the [matching flowchart](docs/Implementation.md#order-matching-flowchart).

## How the matching works

When an order comes in, the engine checks if it can trade against the opposite side of the book. A buy order at price 50 will match against any resting sell orders at 50 or below, starting from the cheapest (best) ask. If multiple orders sit at the same price, the oldest one gets filled first (FIFO).

Whatever quantity can't be matched gets inserted into the book as a resting order.

## Performance

The main data structures were chosen to avoid the typical bottlenecks:

- **Array-indexed price levels** instead of `std::map` — looking up a price level is just `bids[price]`, O(1) instead of O(log n)
- **Pre-allocated memory pool** instead of `new`/`delete` — all 1M order slots are allocated at startup, so inserting an order just pops an index off a stack
- **Intrusive linked lists** instead of `std::deque` — the next/prev pointers live inside the Order struct itself, so the queue nodes are in the same contiguous memory block

### Benchmark results

Ran with [Google Benchmark](https://github.com/google/benchmark), release build, `-O3`:

```
----------------------------------------------------------------
Benchmark                      Time             CPU   Iterations
----------------------------------------------------------------
BM_OrderBookInsertion       8.92 ns         8.92 ns     74485613
BM_OrderBookMatching        28.0 ns         28.0 ns     26292592
```

- **Insertion**: ~8.9 ns per order (~112M orders/sec)
- **Matching**: ~28 ns per trade execution (~35.7M trades/sec)

Test machine: 8 cores @ 4 GHz, 32 KiB L1d (x4), 256 KiB L2 (x4), 8 MiB L3.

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

Eight tests covering the main edge cases:

| Test          | Checks                                                          |
| ------------- | --------------------------------------------------------------- |
| Partial fill  | Buy 4 against a resting sell of 10 → trade for 4, 6 remain      |
| FIFO priority | Two sells at same price, first one gets matched first           |
| Zero quantity | Order with qty=0 doesn't crash anything                         |
| Price bounds  | Price above 100K is rejected (would be an out-of-bounds access) |
| Level sweep   | Big buy chews through multiple price levels correctly           |
| Buffer limits | Ring buffer reports full and empty correctly after wrapping     |
| Buffer order  | 200K items pass between two threads, none lost or reordered     |
| Server stop   | `stop()` ends the accept loop, before, during or after `listen` |

## Project layout

```
include/
  types.h          – Order, Execution structs, Side enum
  MemoryPool.h     – Object pool (template, pre-allocated)
  OrderQueue.h     – Head/tail struct for the intrusive linked list
  OrderBook.h      – The order book class
  RingBuffer.h     – Lock-free SPSC ring buffer (template)
  TCPServer.h      – TCP socket server

src/
  main.cpp         – Spins up the three threads
  OrderBook.cpp    – Matching + insertion logic
  TCPServer.cpp    – Socket setup and accept loop
  client.cpp       – Simple TCP client for testing
  benchmark.cpp    – Google Benchmark harness
  test.cpp         – Google Test suite
```

## Docs

- [Implementation details](docs/Implementation.md) — how each component works, class diagram, flowcharts
- [Explanation](docs/Explanation.md) — plain-English walkthrough of the whole system
