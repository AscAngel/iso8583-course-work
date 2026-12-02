
#include "logger.hpp"
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>

#include <netinet/in.h> 
#include <arpa/inet.h>  

#include <thread>
#include <poll.h>
#include <system_error>

#include <string>
#include <charconv>

#include <chrono>
#include <cstdint>

// This function is for parsing an address string in the format "IP:port" and filling a sockaddr_in structure with the parsed values. It returns true if the parsing was successful, and false otherwise.
bool parse_address(const std::string& address, sockaddr_in& addr) {

    size_t separator = address.find(':');

    if (separator == std::string::npos) {
        return false;
    }

    std::string ip = address.substr(0, separator);
    std::string port_string = address.substr(separator + 1);

    int port = 0;

    const char* begin = port_string.data();
    const char* end = begin + port_string.size();

    auto result = std::from_chars(begin, end, port);

    if (result.ec != std::errc{} || result.ptr != end) {
        return false;
    }

    if (port < 1 || port > 65535) {
        return false;
    }

    addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));

    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
        return false;
    }

    return true;
}



// This function is for sending all the data to the socket. It will keep sending until all data is sent or an error occurs.
// Example: a message is 80 bytes long, but the send() function may only send 50 bytes in one call. This function will keep calling send() until all 80 bytes are sent.
bool send_all(int fd, const char* data, size_t length) {
    size_t total_sent = 0;
    while (total_sent < length) { // While there is still data to send
        ssize_t sent = send(fd, data + total_sent, length - total_sent, MSG_NOSIGNAL); // MSG_NOSIGNAL prevents the sending of SIGPIPE signal on errors, which would otherwise terminate the program.
        if (sent == -1) { // Error occurred
            if(errno == EINTR) {
                continue; // Interrupted by signal, retry
            }
            Logger::log("ERROR", "Failed to send data: " + std::string(std::strerror(errno)));
            return false;
        }
        if (sent == 0) { // No bytes sent, which indicates the connection is closed
            Logger::log("ERROR", "No bytes sent");
            return false;
        }
        total_sent += static_cast<size_t>(sent); // Update the total bytes sent
    }
    return true;
}



void handle_client(int client_fd, sockaddr_in auth_addr){
    Logger::log("INFO", "Worker started for client FD: " + std::to_string(client_fd));

    int upstream_fd = socket(AF_INET, SOCK_STREAM, 0); // Create a new socket for the authorization server connection
    if(upstream_fd == -1) {
        Logger::log("ERROR", "Failed to create authorization socket: " + std::string(std::strerror(errno)));
        close(client_fd);
        return;
    }   

    

    // This is for connecting to the authorization server. If the connection fails, we log the error and close both sockets.
    if(connect(upstream_fd, reinterpret_cast<sockaddr*>(&auth_addr), sizeof(auth_addr)) == -1) {
        Logger::log("ERROR", "Failed to connect to authorization server: " + std::string(std::strerror(errno)));
        close(upstream_fd);
        close(client_fd);
        return;
    }
    Logger::log("INFO", "Connected to authorization server. Upstream FD: " + std::to_string(upstream_fd));


    // This is for setting up the pollfd structures for polling both the client and upstream sockets. We want to know when either socket has data to read.
    pollfd fds[2] = {
        {client_fd, POLLIN, 0},
        {upstream_fd, POLLIN, 0}
    };

    char buffer[4096];
    // This is for polling the sockets in a loop. We will keep polling until an error occurs or the connection is closed.
    while (true) {
        int ready = poll(fds, 2, -1);
        if (ready == -1) {
            if (errno == EINTR) {
                continue;
            }
            Logger::log("ERROR", "Poll failed: "
                        + std::string(std::strerror(errno)));
            break;
        }

        // This is for checking if the client socket has data to read. If it does, we read the data and send it to the upstream socket.
        if (fds[0].revents & (POLLIN | POLLHUP)) {
            Logger::log("INFO", "Client socket ready to read");
            ssize_t received = recv(client_fd, buffer, sizeof buffer, 0);
            if (received > 0) {
                Logger::log("INFO", "Received " + std::to_string(received) + " bytes from client");
                if (!send_all(upstream_fd, buffer, static_cast<size_t>(received))) {
                    Logger::log("ERROR", "Failed to send data to authorization server");
                    break;
                }
                Logger::log("INFO", "Sent " + std::to_string(received) + " bytes from client to authorization server");
            } else if (received == 0) {
                Logger::log("INFO", "Client closed the connection");
                break;
            } else {
                if (errno == EINTR) {
                    continue;
                }
                Logger::log("ERROR", "Failed to receive data from client: "
                            + std::string(std::strerror(errno)));
                break;
            }
        }

        // This is for checking if the upstream socket has data to read. If it does, we read the data and send it back to the client.
        if (fds[1].revents & (POLLIN | POLLHUP)) {
            Logger::log("INFO", "Authorizer socket ready to read");
            ssize_t received = recv(upstream_fd, buffer, sizeof buffer, 0);

            if (received > 0) {
                Logger::log("INFO", "Received " + std::to_string(received) + " bytes from authorizer");

                if (!send_all(client_fd, buffer, static_cast<size_t>(received))) {
                    Logger::log("ERROR", "Failed to send data to client");
                    break;
                }
                Logger::log("INFO", "Forwarded " + std::to_string(received) + " bytes from authorizer to client");

            } else if (received == 0) {
                Logger::log("INFO", "Authorizer closed the connection");
                break;

            } else {
                if (errno == EINTR) {
                    continue;
                }
                Logger::log("ERROR", "Failed to receive data from authorizer: "
                            + std::string(std::strerror(errno)));
                break;
            }
        }

        // This is for checking if there are any errors on the sockets. If there are, we log the error and break the loop.
        // Client socket
        if (fds[0].revents & (POLLERR | POLLNVAL)) {
            Logger::log("ERROR", "Client socket error");
            break;
        }
        // Upstream socket
        if (fds[1].revents & (POLLERR | POLLNVAL)) {
            Logger::log("ERROR", "Authorizer socket error");
            break;
        }
    }


    close(upstream_fd); // Close the upstream socket after handling the connection
    close (client_fd); // Close the client socket after handling the connection
    Logger::log("INFO", "Worker finished");
}


int main(int argc, char* argv[]) 
{
    // This is for checking the number of command line arguments. We expect exactly 3 arguments: the program name, the listen address, and the authorizer address.
    if (argc != 3) {
        Logger::log("ERROR", "Invalid number of arguments");
        Logger::log("INFO", "Usage: ./gateway <listen_ip:port> <authorizer_ip:port>");
        return 1;
    }

    sockaddr_in addr{};
    sockaddr_in auth_addr{};

    if (!parse_address(argv[1], addr)) {
        Logger::log("ERROR", "Invalid listening address");
        return 1;
    }

    if (!parse_address(argv[2], auth_addr)) {
        Logger::log("ERROR", "Invalid authorizer address");
        return 1;
    }


    Logger::log("INFO", "Starting the application");

    // TCP Socket creation. This socket is for the main proxy server that will listen for incoming client connections.
    int listener = socket(AF_INET, SOCK_STREAM, 0); //listener stores the FD (file descriptor which identifies the socket)

    // If there is an error, listener will be -1, and errno will be set to indicate the error.
    if (listener == -1) {
        Logger::log("ERROR", "Failed to create socket: " + std::string(std::strerror(errno)));
        return 1;
    }
    // Log the successful creation of the socket
    Logger::log("INFO", "Socket created successfully. FD: " + std::to_string(listener));


    // This is for setting up the address structure for binding the socket. We are using IPv4 and port 8500. 
    // sockaddr_in addr{};
    // addr.sin_family = AF_INET; // IPv4
    // addr.sin_port = htons(8500); // Port

    // inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    // The socket is not associated with any address yet. That is why bind() is used.


    //This is for reusing the address and port, so that we can quickly restart the server without waiting for the OS to free up the port.
    int yes = 1;
    if(setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) == -1) {
        Logger::log("ERROR", "Failed to set socket options: " + std::string(std::strerror(errno)));
        close(listener);
        return 1;
    }

    // This is for binding the socket to the specified address and port. 
    if(bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == -1) {
        Logger::log("ERROR", "Failed to bind socket: " + std::string(std::strerror(errno)));
        close(listener);
        return 1;
    }   
    Logger::log("INFO", "Socket bound successfully to " + std::string(argv[1]) + ". FD: " + std::to_string(listener));


    // This is for listening for incoming connections. The second argument specifies the maximum length of the queue of pending connections. 
    if(listen(listener, 64) == -1) { //64 is the backlog
        Logger::log("ERROR", "Failed to listen on socket: " + std::string(std::strerror(errno)));
        close(listener);
        return 1;
    }
    Logger::log("INFO", "Proxy listening on " + std::string(argv[1]));
    Logger::log("INFO", "Authorizer configured at " + std::string(argv[2]));



    Logger::log("INFO", "Waiting for incoming connections...");
    // This is for accepting an incoming connection. This will block until a connection is made. 
    // int client_fd = accept(listener, nullptr, nullptr); // First nullptr is for the address, second is for the length of the address. Don't needed here.
    // if (client_fd == -1) {
    //     Logger::log("ERROR", "Failed to accept connection: " + std::string(std::strerror(errno)));
    //     close(listener);
    //     return 1;
    // }
    // Logger::log("INFO", "Client connected. FD: " + std::to_string(client_fd));
    // close(client_fd); // Close the client socket after handling the connection

    // This is for accepting incoming connections in a loop. This will block until a connection is made.
    // Commented part was for accepting a single connection. 
    while(true) {
        int client_fd = accept(listener, nullptr, nullptr);

        if (client_fd == -1) {
            int error = errno;
            if (error == EINTR) {
                continue;
            }
            Logger::log("ERROR", "Failed to accept connection: " + std::string(std::strerror(error)));

            if (error == EBADF || error == EINVAL || error == ENOTSOCK) {
                break;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }
        Logger::log("INFO", "Client connected. FD: " + std::to_string(client_fd));

        
        try {
            std::thread worker(handle_client, client_fd, auth_addr); // Create a new thread to handle the client connection
            worker.detach(); // Detach the thread so the main thread can continue to accept new connections even if the client handling thread is still running.
        } catch (const std::system_error& e) {
            Logger::log("ERROR", "Failed to create worker: "
                        + std::string(e.what()));

            close(client_fd);
        }
    }




    
    // Close the socket before exiting
    close(listener); 
    Logger::log("INFO", "Socket closed successfully. FD: " + std::to_string(listener));





    return 0;
}
