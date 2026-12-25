#include "TCPServer.h"
#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

namespace exchange {

    TCPServer::TCPServer(int port, RingBuffer<Order, 1024>& queue) 
        : port(port), order_queue(queue) {
        
        // 1. Request a socket file descriptor from the OS kernel (IPv4, TCP)
        server_fd = socket(AF_INET, SOCK_STREAM, 0);
        if (server_fd == 0) {
            std::cerr << "[Network] Socket creation failed." << std::endl;
            exit(EXIT_FAILURE);
        }

        // 2. Configure the network address structure
        struct sockaddr_in address;
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = INADDR_ANY; // Accept connections from any IP
        address.sin_port = htons(port);       // Host To Network Short (handles Endianness)

        // 3. Bind the socket to the port
        if (bind(server_fd, (struct sockaddr*)&address, sizeof(address)) < 0) {
            std::cerr << "[Network] Bind failed. Port might be in use." << std::endl;
            exit(EXIT_FAILURE);
        }
    }

    TCPServer::~TCPServer() {
        stop();
        close(server_fd);
    }

    void TCPServer::stop() {
        stop_requested = true;
        // Wakes up a blocked accept(), which close() does not do on Linux
        shutdown(server_fd, SHUT_RDWR);
    }

    void TCPServer::start() {
        // 4. Tell the OS to start listening on this socket
        if (listen(server_fd, 3) < 0) {
            std::cerr << "[Network] Listen failed." << std::endl;
            exit(EXIT_FAILURE);
        }

        std::cout << "[Gateway Thread] TCP Server listening on port " << port << "..." << std::endl;

        while (!stop_requested) {
            struct sockaddr_in client_address;
            socklen_t addrlen = sizeof(client_address);
            
            // 5. Accept a client connection (This blocks until someone connects)
            int client_socket = accept(server_fd, (struct sockaddr*)&client_address, &addrlen);
            if (client_socket < 0) continue;

            Order incoming_order;
            
            // 6. Read raw network bytes directly into our C++ Order struct memory space
            ssize_t bytes_read = read(client_socket, &incoming_order, sizeof(Order));
            
            if (bytes_read == sizeof(Order)) {
                // Instantly push to the lock-free queue for the matching engine
                while (!order_queue.push(incoming_order) && !stop_requested) {
                    // Spin if queue is full
                }
            }

            // Close connection after receiving the order
            close(client_socket);
        }
    }
}
