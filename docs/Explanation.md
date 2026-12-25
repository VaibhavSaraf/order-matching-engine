# How the Order Matching Engine Works

If you want the full technical breakdown, see [Implementation.md](Implementation.md). This page is meant to explain the high-level idea without getting into the weeds.

## The basic idea

A matching engine sits at the heart of every exchange. When someone wants to buy a stock, their order goes to the exchange. The engine checks if there's already a seller at a price the buyer is willing to pay. If so, they trade. If not, the buy order sits in the book waiting for a future seller.

This project does exactly that — it maintains a book of resting orders (the "limit order book") and matches incoming orders against them. The twist is that it's built to do this as fast as possible, processing an order in about 15–20 nanoseconds.

## Walkthrough with an example

Let's say the order book starts empty.

**Alice sends: Sell 10 shares @ 50000**

There are no buy orders, so Alice's order just sits in the book:

```
Bids (buy)          |  Asks (sell)
                    |  Alice: 10 @ 50000
```

**Bob sends: Buy 4 shares @ 50000**

Bob's willing to pay 50000. Alice is selling at 50000. Match — 4 shares trade at 50000. Alice still has 6 left:

```
TRADE: 4 shares @ 50000 (Alice → Bob)

Bids (buy)          |  Asks (sell)
                    |  Alice: 6 @ 50000
```

**Charlie sends: Buy 15 shares @ 50100**

Charlie is willing to pay up to 50100. Alice's sell at 50000 is within that range, so she gets filled first (6 shares). Charlie still wants 9 more. If there are other sellers at 50001–50100, he'll sweep through them too. Whatever he can't fill rests in the book as a buy order. Here there are none, so 9 shares rest:

```
TRADE: 6 shares @ 50000 (Alice → Charlie)

Bids (buy)          |  Asks (sell)
Charlie: 9 @ 50100  |
```

This is **price-time priority** — cheapest asks get matched first, and within the same price, the order that arrived first goes first.

**Charlie sends: Cancel**

Charlie changes his mind about the last 9 shares. The cancel contains only the ID of his order. The engine finds the order by that ID and removes it, and the book is empty again. The 6 shares that already traded stay traded. If the whole order had been filled before the cancel arrived, there would be nothing left to remove.

## What makes it fast

The standard approach would be to use `std::map` to organize price levels (balanced binary tree, O(log n) lookups) and `std::deque` or `std::list` for the order queue at each level. These work fine, but they're slow for a matching engine because:

- Trees scatter nodes across the heap → bad cache locality
- Every insertion calls `new` → the heap allocator has locks and costs ~100–500 ns
- Thread communication with `std::mutex` → kernel context switch, ~100–500 ns

So instead, this engine uses:

**Flat array for price levels.** `bids` and `asks` are just arrays of size 100,000, indexed by price. Looking up a price is `array[price]` — O(1), zero pointer chasing, stays in cache.

**Bitmap for the best price.** When the best price has no orders left, the engine needs the next one, which can be thousands of prices away. A bitmap has one bit for each price that has orders. A second and a third layer say which parts of the layer below are empty. So the engine finds the next price in three steps and does not have to check every price.

**Object pool for orders.** All 1 million order slots are allocated at startup in one contiguous block. "Allocating" an order is popping an integer off a stack. "Freeing" is pushing it back. No heap involved. The list of trades uses memory from startup too.

**Intrusive linked lists for queues.** Each order stores its own `next` and `prev` indices (pointing into the pool, not heap pointers). So the queue at each price level is a linked list where all the nodes live in the same contiguous array — much better for the CPU cache.

**Hash table for order IDs.** To cancel an order, the engine has to find it by its ID. A hash table in one block of memory gives its place in the pool. The order then leaves its queue through its `next` and `prev` indices, without walking through the queue.

**Lock-free ring buffers between threads.** Instead of a mutex-protected queue, the threads pass data through SPSC ring buffers using `std::atomic` with fine-grained memory ordering. The head and tail are on separate cache lines (`alignas(64)`) to avoid false sharing. Each thread also remembers the last position it saw of the other thread, and looks again only when the buffer seems full or empty.

## The three threads

The engine runs as a pipeline:

**Thread 1 — TCP Gateway.** Opens a socket on port 8080. When a client connects, it reads the raw bytes of an Order struct off the wire and pushes it into a ring buffer. There's no JSON parsing or serialization — just `read(fd, &order, sizeof(order))`. It's meant for localhost testing, not production networking.

**Thread 2 — Matching Engine.** Pulls orders out of the ring buffer in a tight loop. For each one, calls `add_order()`, which does the matching/resting logic, or `cancel_order()`. Any resulting trades get pushed into a second ring buffer.

**Thread 3 — Market Data.** Pulls executions from the second ring buffer and prints them. In a real system this would publish to subscribers, but stdout is fine for a demo.

## Numbers

With a release build and `-O3`:

- Inserting a resting order takes ~**15 ns** (about 67M/sec)
- Executing a trade takes ~**18 ns** (about 55M/sec)
- Canceling an order and adding a new one takes ~**54 ns** together, with 1,000 open orders

For context, light travels about 4.5 meters in 15 nanoseconds. These numbers are in the right ballpark for the kind of thing that runs inside real exchanges, although production systems have a lot more complexity (multiple order types, changing an order, risk checks, etc.).
