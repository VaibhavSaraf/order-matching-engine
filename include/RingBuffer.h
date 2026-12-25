#pragma once

#include <atomic>
#include <array>
#include <optional>
#include <cstddef>

namespace exchange {

    // Template allows this buffer to hold any data type (T) and be any Size
    template<typename T, size_t Size>
    class RingBuffer {
    private:
        std::array<T, Size> buffer;
        
        // alignas(64) prevents "False Sharing". It forces the head and tail 
        // to be on separate CPU cache lines (which are typically 64 bytes). 
        // std::atomic ensures reading/writing these indices is thread-safe without locks.
        //
        // Each thread also keeps a copy of the other thread's index next to its own.
        // Loading the real one moves a cache line between two cores, so that happens
        // only when the buffer looks full or empty according to the copy.
        alignas(64) std::atomic<size_t> head{0};  // Written by the producer
        size_t cached_tail = 0;                   // Used only by the producer
        alignas(64) std::atomic<size_t> tail{0};  // Written by the consumer
        size_t cached_head = 0;                   // Used only by the consumer

    public:
        // Called ONLY by the Producer thread (e.g., Network Gateway)
        bool push(const T& item) {
            size_t current_head = head.load(std::memory_order_relaxed);
            size_t next_head = (current_head + 1) % Size;

            if (next_head == cached_tail) {
                // Memory order acquire ensures the consumer is done with the slots it freed
                cached_tail = tail.load(std::memory_order_acquire);
                if (next_head == cached_tail) {
                    return false; // Buffer is full
                }
            }

            buffer[current_head] = item;
            
            // Memory order release publishes the new head to the consumer
            head.store(next_head, std::memory_order_release);
            return true;
        }

        // Called ONLY by the Consumer thread (e.g., Matching Engine)
        // std::optional safely returns either the item, or "nothing" if empty
        std::optional<T> pop() {
            size_t current_tail = tail.load(std::memory_order_relaxed);

            if (current_tail == cached_head) {
                // Memory order acquire ensures we see the items published by the producer
                cached_head = head.load(std::memory_order_acquire);
                if (current_tail == cached_head) {
                    return std::nullopt; // Buffer is empty
                }
            }

            T item = buffer[current_tail];
            
            tail.store((current_tail + 1) % Size, std::memory_order_release);
            return item;
        }
    };
}
