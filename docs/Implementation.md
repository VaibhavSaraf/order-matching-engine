# Implementation Details

This doc goes through each component in the engine and explains how it works internally. If you're looking for a higher-level overview first, check out [Explanation.md](Explanation.md).

## Class diagram

```mermaid
classDiagram
    direction LR

    class Side {
        <<enumeration>>
        Buy
        Sell
    }

    class Action {
        <<enumeration>>
        Add
        Cancel
    }

    class Order {
        +uint64_t id
        +uint64_t price
        +uint32_t quantity
        +Side side
        +Action action
        +uint32_t next
        +uint32_t prev
    }

    class Execution {
        +uint64_t maker_order_id
        +uint64_t taker_order_id
        +uint32_t quantity
        +uint64_t price
    }

    class MemoryPool~T~ {
        -vector~T~ pool
        -vector~uint32_t~ free_indices
        +MemoryPool(size_t capacity)
        +uint32_t allocate()
        +void deallocate(uint32_t index)
        +T& get(uint32_t index)
    }

    class OrderQueue {
        +uint32_t head
        +uint32_t tail
        +bool empty()
    }

    class OrderIndex {
        -vector~Slot~ slots
        +OrderIndex(size_t max_orders)
        +uint32_t find(uint64_t order_id)
        +void insert(uint64_t order_id, uint32_t pool_idx)
        +void erase(uint64_t order_id)
    }

    class BookSide {
        +vector~OrderQueue~ queues
        +PriceBitmap used_prices
    }

    class PriceBitmap~PRICE_COUNT~ {
        -array prices
        -array groups
        -uint64_t top
        +bool empty()
        +void set(size_t price)
        +void clear(size_t price)
        +size_t lowest()
        +size_t highest()
    }

    class OrderBook {
        -MemoryPool~Order~ order_pool
        -OrderIndex order_index
        -BookSide bids
        -BookSide asks
        -vector~Execution~ executions
        -void push_back(OrderQueue&, uint32_t)
        -void unlink(OrderQueue&, uint32_t)
        -bool rest_order(BookSide&, const Order&)
        -void remove_order(BookSide&, uint32_t)
        +OrderBook()
        +span~const Execution~ add_order(Order)
        +bool cancel_order(uint64_t order_id)
        +void print_book()
    }

    class RingBuffer~T, Size~ {
        -array~T, Size~ buffer
        -atomic~size_t~ head
        -size_t cached_tail
        -atomic~size_t~ tail
        -size_t cached_head
        +bool push(const T&)
        +optional~T~ pop()
    }

    class TCPServer {
        -int server_fd
        -int port
        -RingBuffer~Order, 1024~& order_queue
        -atomic~bool~ stop_requested
        +TCPServer(int port, RingBuffer&)
        +void start()
        +void stop()
    }

    Order --> Side : uses
    Order --> Action : uses
    OrderBook --> OrderIndex : owns
    OrderBook --> MemoryPool : owns
    OrderBook --> BookSide : owns two
    BookSide --> OrderQueue : owns a vector of
    BookSide --> PriceBitmap : owns
    MemoryPool --> Order : stores
    OrderBook --> Execution : produces
    TCPServer --> RingBuffer : writes to
    OrderBook ..> RingBuffer : reads from via main
    RingBuffer --> Order : transports
    RingBuffer --> Execution : transports
```

---

## Types (`types.h`)

Two core structs and two enums.

**Order** has the usual fields — `id`, `price`, `quantity`, `side` — plus `next` and `prev`. Those last two are array indices (not heap pointers) that form the intrusive linked list. The sentinel value `NULL_IDX = ~0` (all bits set, so `4294967295`) is our "null pointer" equivalent.

`action` says whether the engine should add or cancel. A cancel uses only the `id`. The field takes a byte that was padding before, so an `Order` still has 32 bytes. The client sends the raw struct, so rebuild it together with the engine.

**Execution** is what the engine outputs when a trade happens. It records who was the maker (resting order), who was the taker (incoming order), how much traded, and at what price.

---

## Memory pool (`MemoryPool.h`)

This is a simple object pool. At startup it allocates a `std::vector` of 1M `Order` objects and builds a free-list (just a stack of indices). When the engine needs to store a new order, it pops an index off the stack — O(1). When an order gets fully filled or canceled, the index goes back on the stack — also O(1).

The point is to avoid `new`/`delete` during order processing. Heap allocation can cost hundreds of nanoseconds because of lock contention in the allocator and memory fragmentation. With the pool, "allocation" is literally just decrementing a counter.

```
At startup:
  pool:         [slot 0] [slot 1] [slot 2] ... [slot 999999]
  free_indices: [999999, 999998, ..., 1, 0]   ← 0 on top, gets handed out first
```

---

## Order queue (`OrderQueue.h`)

Each price level has an `OrderQueue` — just a `head` and `tail` index pointing into the memory pool. It's a doubly-linked list where the links (next/prev) are stored inside the Order struct itself (that's the "intrusive" part).

New orders get appended at the tail. When matching, orders get consumed from the head. This gives us FIFO ordering at each price level, which is what Price-Time Priority requires.

```
Price 50000 queue:
  head → [Order A] ↔ [Order B] ↔ [Order C] ← tail
```

---

## Order book (`OrderBook.h`, `OrderBook.cpp`)

This is the main component. It has:

- A `MemoryPool<Order>` for storing all live orders
- An `OrderIndex` that finds an order in the pool by its ID
- Two `BookSide`s, `bids` and `asks`. Each has 100,000 `OrderQueue`s, indexed directly by price tick, and a `PriceBitmap` of the prices that have orders
- A buffer for the trades of the last order

The constants are `MAX_PRICE_TICKS = 100000` and `MAX_LIVE_ORDERS = 1000000`.

### `add_order()` — the core matching logic

This is where everything happens. The method takes an incoming order and does two things:

1. **Try to match it** against the opposite side of the book
2. **Rest the remainder** if any quantity is left

For a buy order, the matching loop looks like this:

```
while order still has quantity AND asks is not empty:
    best_price = lowest price in asks.used_prices
    if best_price > order.price: stop
    grab the head of the queue at best_price
    fill_qty = min(incoming.quantity, resting.quantity)
    subtract fill_qty from both
    record the execution
    if resting order is fully filled:
        remove it from the queue and the index, return memory to pool
        if the queue is empty now: clear the price in asks.used_prices
```

For sells it's the mirror image (checking against the highest price in bids).

If there's leftover quantity, the order gets a slot from the pool and is pushed onto the appropriate queue at its price level. Its ID goes into the `OrderIndex`.

The trades go into a buffer that is allocated at startup, and `add_order` returns a `std::span` of it. The span is valid until the next call of `add_order`, so copy the trades if you need them longer. An order trades at most once with each resting order, so a buffer for 1M trades (32 MB) is always large enough.

### `cancel_order()`

1. Look up the ID in the `OrderIndex`. If it is not there, return false.
2. Take the order out of the queue of its price level. `prev` and `next` make this possible without walking through the queue.
3. If the queue is empty now, clear the price in the bitmap.
4. Remove the ID from the index and give the slot back to the pool.

`add_order` ignores an order whose ID is already in the book. Otherwise two resting orders would share an ID, and only one of them could be canceled.

### `push_back()` and `unlink()`

These are the linked list operations. `push_back` appends an order index to the tail of a queue. `unlink` takes an order out, wherever it is in the queue. Both update the next/prev indices and handle the empty-queue edge case. Filled and canceled orders both leave the book through `remove_order`.

---

## Price bitmap (`PriceBitmap.h`)

Finds the lowest or highest price that has orders. It has three layers:

| Layer | One bit says | Size |
|---|---|---|
| `prices` | this price has orders | 1,563 words |
| `groups` | this word of `prices` is not zero | 25 words |
| `top` | this word of `groups` is not zero | 1 word |

A search starts at `top` and finds one bit per layer with a single CPU instruction, so it takes three steps for any distance.

Before, the engine stored the best price and moved it one price at a time. If the next order was at the other end of the price range, that took about 150 µs. The book does not store the best price anymore. Storing it next to the bitmap was tested too: it made a match less than 1 ns faster, and it is one more value that has to stay correct.

---

## Order index (`OrderIndex.h`)

A hash table from order ID to pool index. It has 2,097,152 slots of 16 bytes (32 MB), all allocated at startup. With at most 1M orders, at least half of the slots are free.

- **Collisions:** if a slot is taken, the search continues with the next one. `erase` moves later entries back, so that no search stops too early at a free slot.
- **Neighbouring IDs stay together:** 64 consecutive IDs use 64 consecutive slots. New orders usually have consecutive IDs, so the next slot is often in the CPU cache already.

Three tables were compared inside the order book, with consecutive IDs:

| Table | Insert an order | Cancel a random order out of 1M |
|---|---|---|
| No table, before cancel existed | 15 ns | |
| `std::unordered_map` | 60 ns | 320 ns |
| `boost::unordered_flat_map` | 46 ns | 205 ns |
| `OrderIndex` | 19 ns | 198 ns |

With random IDs, `OrderIndex` loses this advantage: an insert takes 60 ns, and 44 ns with Boost.

---

## Ring buffer (`RingBuffer.h`)

A lock-free single-producer, single-consumer (SPSC) circular buffer. Used in two places:

1. Gateway → Engine (carries `Order` objects)
2. Engine → Market Data (carries `Execution` objects)

The implementation is a fixed-size `std::array` with two atomic indices — `head` (write position) and `tail` (read position).

### Why it's fast

Four things make this fast without locks:

**`alignas(64)` on head and tail.** Each sits on its own cache line. Without this, the producer writing `head` and the consumer writing `tail` would bounce the same cache line between cores (false sharing), which murders performance.

**Relaxed loads for your own index.** The producer can read `head` with `memory_order_relaxed` because it's the only thread writing to it — no synchronization needed for reading your own data.

**Acquire/release for the other thread's index.** When the producer checks `tail` (to see if the buffer is full), it uses `memory_order_acquire` to make sure it sees the consumer's latest write. When it stores the new `head`, it uses `memory_order_release` to make the data it just wrote visible to the consumer. These are cheaper than full sequential consistency.

**A cached copy of the other thread's index.** The producer keeps `cached_tail` and the consumer keeps `cached_head`. Each loads the real index only when the buffer looks full or empty according to the copy, because that load moves a cache line between two cores. With both threads on their own core, passing an `Execution` takes 9.8 ns instead of 13.7 ns. The larger `Order` gains little (12.6 ns instead of 13.4 ns).

### Push (producer side)

```
read head (relaxed)
next = (head + 1) % Size
if next == cached_tail:
    cached_tail = tail (acquire)
    if next == cached_tail → full, return false
write data to buffer[head]
store next as new head (release)
```

### Pop (consumer side)

```
read tail (relaxed)
if tail == cached_head:
    cached_head = head (acquire)
    if tail == cached_head → empty, return nullopt
read data from buffer[tail]
store (tail + 1) % Size as new tail (release)
```

---

## TCP server (`TCPServer.h`, `TCPServer.cpp`)

Straightforward POSIX socket server. Constructor creates the socket and binds to the port. `start()` calls `listen()` and enters an accept loop.

When a client connects, the server reads exactly `sizeof(Order)` bytes directly into a stack-allocated `Order` struct — no JSON, no protobuf, just raw binary I/O. The order gets pushed into the ring buffer and the connection is closed.

`stop()` can be called from another thread. It sets an atomic flag and calls `shutdown()` on the socket, which wakes up a blocked `accept()`. The destructor closes the socket.

This is obviously not production-grade networking (no connection pooling, no non-blocking I/O, one order per connection). It's meant to be a simple way to feed orders into the engine from the outside, not a real gateway.

---

## Order matching flowchart

What happens inside `add_order()`:

```mermaid
flowchart TD
    A["Incoming Order"] --> B{"price < MAX_PRICE_TICKS<br/>AND ID not in the book?"}
    B -->|No| C["Reject, return empty"]
    B -->|Yes| D{"Buy or Sell?"}

    D -->|"Buy: trade with asks"| E{"qty > 0, and lowest ask<br/><= order.price?"}
    D -->|"Sell: trade with bids"| F{"qty > 0, and highest bid<br/>>= order.price?"}
    E -->|Yes| G["Get head of the queue<br/>at the best price"]
    F -->|Yes| G
    G --> H["fill = min of both quantities"]
    H --> I["Record Execution"]
    I --> J{"Resting fully filled?"}
    J -->|Yes| K["remove_order, clears the price<br/>if its queue is empty"]
    J -->|"No, so qty is 0"| O
    K -->|"next best price"| D
    E -->|No| O{"Leftover qty > 0?"}
    F -->|No| O
    O -->|Yes| P["rest_order in the pool, the index<br/>and the queue of its price"]
    O -->|No| S["Return executions"]
    P --> S
```

## System-level flow

How the three threads connect:

```mermaid
flowchart LR
    subgraph Gateway Thread
        A1["accept()"] --> A2["read() into Order"]
        A2 --> A3["push to ring buffer"]
        A3 --> A1
    end

    subgraph Engine Thread
        B1["pop from ring buffer"] --> B2{"got order?"}
        B2 -->|Yes| B3["add_order() or<br/>cancel_order()"]
        B2 -->|No| B1
        B3 --> B4["push executions to ring buffer"]
        B4 --> B1
    end

    subgraph Market Data Thread
        C1["pop from ring buffer"] --> C2{"got execution?"}
        C2 -->|Yes| C3["print trade"]
        C2 -->|No| C1
        C3 --> C1
    end

    A3 -.->|SPSC ring buffer| B1
    B4 -.->|SPSC ring buffer| C1
```
