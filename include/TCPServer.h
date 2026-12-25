#pragma once

#include "types.h"
#include "RingBuffer.h"
#include <atomic>
#include <cstdint>

namespace exchange {

    class TCPServer {
    private:
        int server_fd;
        int port;
        RingBuffer<Order, 1024>& order_queue;
        std::atomic<bool> stop_requested{false};

    public:
        // Takes the port number and a reference to the lock-free queue
        TCPServer(int port, RingBuffer<Order, 1024>& queue);
        ~TCPServer();

        // Accepts connections until stop() is called
        void start();
        // Ends start(). May be called from another thread, also before start().
        void stop();
    };

}
