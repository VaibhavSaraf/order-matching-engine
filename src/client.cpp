#include <iostream>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>
#include "types.h"

void send_order(exchange::Order order) {
    int sock = 0;
    struct sockaddr_in serv_addr;

    if ((sock = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
        std::cerr << "Socket creation error" << std::endl;
        return;
    }

    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(8080);

    // Connect to localhost (your own Mac)
    if (inet_pton(AF_INET, "127.0.0.1", &serv_addr.sin_addr) <= 0) {
        std::cerr << "Invalid address" << std::endl;
        return;
    }

    if (connect(sock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
        std::cerr << "Connection Failed" << std::endl;
        return;
    }

    // Send the raw bytes of the struct over the TCP socket
    send(sock, &order, sizeof(order), 0);
    close(sock);
}

int main() {
    std::cout << "Sending Order 1 (Resting Sell)..." << std::endl;
    send_order({1, 50000, 10, exchange::Side::Sell});
    
    // Slight delay to ensure order 1 processes first
    sleep(1); 
    
    std::cout << "Sending Order 2 (Aggressive Buy)..." << std::endl;
    send_order({2, 50100, 5, exchange::Side::Buy});
    
    sleep(1);
    
    std::cout << "Sending Cancel for Order 1 (5 of 10 are left)..." << std::endl;
    send_order({1, 0, 0, exchange::Side::Sell, exchange::Action::Cancel});
    
    sleep(1);
    
    // Order 1 is gone, so this must not trade
    std::cout << "Sending Order 3 (Aggressive Buy, no trade expected)..." << std::endl;
    send_order({3, 50100, 5, exchange::Side::Buy});

    return 0;
}
