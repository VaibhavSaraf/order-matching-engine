#pragma once

#include "types.h"
#include "RingBuffer.h"
#include <cstdint>

namespace exchange {

    class TCPServer {
    private:
        int server_fd;
        int port;
        RingBuffer<Order, 1024>& order_queue;
        bool running;

    public:
        // Takes the port number and a reference to the lock-free queue
        TCPServer(int port, RingBuffer<Order, 1024>& queue);
        ~TCPServer();

        void start();
        void stop();
    };

}
