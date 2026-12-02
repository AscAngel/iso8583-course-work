
# TCP Gateway - Week 10 Day 2

**Author:** Luis Angel De La Cruz Ascencio

## 1. Project Description

This project is a TCP Gateway developed in C++17. It works as an intermediary between multiple clients and an ISO 8583 authorizer, forwarding data in both directions without modifying the original bytes.

The gateway supports concurrent clients, persistent connections, partial reads and writes, error handling, and resource cleanup.

## 2. Dependencies

- Linux environment
- G++ compiler with C++17 support
- POSIX Sockets
- C++ Standard Library
- Python 3.9 or higher (for testing)

The project was developed using Visual Studio Code, Docker, and WSL2.

No external C++ libraries are required.

## 3. Build Instructions

Run the following command from the tcp-proxy directory:

```bash
g++ -std=c++17 -Wall -Wextra -Wpedantic main.cpp -pthread -o gateway
```

The resulting executable is:

```text
./gateway
```

## 4. Execution

Run the gateway with two IP:port arguments:

```bash
./gateway 0.0.0.0:8500 127.0.0.1:8600
```

- Argument 1: Listening IP address and port.
- Argument 2: Authorizer IP address and port.

The gateway validates both arguments before starting.

## 5. Architecture

The gateway uses a main thread and one worker thread for each client connection.

```text
                   TCP Gateway
            +----------------------+
            |     Main Thread      |
            |   Listening Socket   |
            |       accept()       |
            +----------+-----------+
                       |
          +------------+------------+
          |                         |
    +-----v------+           +------v-----+
    |  Worker 1  |           |  Worker 2  |
    +------------+           +------------+
    | Client FD  |           | Client FD  |
    | Upstream FD|           | Upstream FD|
    +-----+------+           +------+-----+
          |                         |
          +------------+------------+
                       |
                 ISO Authorizer
```

### Connection Ownership

The main thread owns the listening socket and accepts new client connections.

Each worker owns two connected sockets: one for the client and one for the authorizer. Both sockets are closed when the session ends.

### Concurrency

Each client is handled by a separate worker thread. The threads are detached so the main thread can continue accepting new connections without waiting for previous clients to finish.

Each worker has its own authorizer connection and buffer.

### Data Forwarding

The gateway uses poll() to monitor both connected sockets.

When data is available, recv() reads the bytes and send_all() forwards them to the other socket.

The send_all() function handles partial writes by continuing to send the remaining bytes until all bytes are sent or an error occurs.

The gateway does not parse or modify ISO 8583 messages.

### Error Handling

If a connection fails or a session ends, the worker closes its connected sockets and finishes its execution.

MSG_NOSIGNAL is used to prevent a broken connection from terminating the entire gateway.

The provided thread-safe logger is used to register connections, forwarded bytes, errors, and session termination.

## 6. Main Functions

| Function | Description |
|---|---|
| parse_address() | Validates and converts an IP:port argument. |
| send_all() | Sends all bytes and handles partial writes. |
| handle_client() | Manages the client and authorizer connections. |
| main() | Creates the listening socket and accepts clients. |
| Logger::log() | Registers events and errors safely across threads. |

## 7. Questions and Answers

### 1. Why can one recv() return only part of an ISO 8583 message?

Because TCP can deliver a message in smaller parts, one recv() may not receive the complete message at once.

### 2. What is the difference between the listening socket and an accepted socket?

The listening socket waits for the new connections, and an accepted socket is used to communicate with a specific client.

### 3. Why does a successful send() not always mean that all requested bytes were sent?

Because send() may only send a part of the requested bytes. We need to check how many is the real value and keep sending the remaining bytes.

### 4. How can the gateway serve several long-lived client connections concurrently?

By creating a different worker thread for each client, allowing the main thread to continue accepting new possible connections with other clients.

### 5. When one authorizer connection fails, what should happen to the other active clients?

The other clients should continue working as if nothing happened, because only the affected session should be close.

## 8. Public Tests

The public tests provided were executed using the following command:

```bash
python3 test_gateway.py --gateway-cmd './gateway {listen} {authorizer}'
```

### Test Results

| Test | Scenario | Result |
|---|---|---|
| P1 | A request and response through the gateway | PASS |
| P2 | Multiple messages on one connection | PASS |
| P3 | Two concurrent clients | PASS |
| P4 | Disconnect and reconnect | PASS |
| P5 | Binary byte preservation | PASS |

Execution time: 1.315 seconds.

Total tests passed: 5/5.

All public tests passed successfully.
![alt text](image.png)

## 9. Project Structure

```text
tcp-proxy/
├── main.cpp
├── logger.hpp
├── test_gateway.py
├── README.md
└── .gitignore
```
