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
        alignas(64) std::atomic<size_t> head{0}; 
        alignas(64) std::atomic<size_t> tail{0}; 

    public:
        // Called ONLY by the Producer thread (e.g., Network Gateway)
        bool push(const T& item) {
            size_t current_head = head.load(std::memory_order_relaxed);
            size_t next_head = (current_head + 1) % Size;

            // Memory order acquire ensures we see the latest tail updated by the consumer
            if (next_head == tail.load(std::memory_order_acquire)) {
                return false; // Buffer is full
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

            if (current_tail == head.load(std::memory_order_acquire)) {
                return std::nullopt; // Buffer is empty
            }

            T item = buffer[current_tail];
            
            tail.store((current_tail + 1) % Size, std::memory_order_release);
            return item;
        }
    };
}
