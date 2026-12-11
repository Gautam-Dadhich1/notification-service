# Real-Time Notification Service

C++17 WebSocket server (Boost.Beast, async I/O) fed by Redis Pub/Sub.

- Clients connect to `ws://host:8081/ws?user=<id>`
- Plain `GET /` returns 503 until subscribed to Redis, then 200 with the connection count
- Publish with `PUBLISH notify:<id> "message"`
- Run several instances: each receives every message and delivers to its own clients
- A client with 100 unsent messages is disconnected
- Delivery is **at-most-once**: Pub/Sub keeps nothing for offline users
- **No authentication**: keep it on a trusted network

## Run
    docker compose up --build

## Build locally (macOS)
    brew install cmake boost hiredis redis googletest
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
    ctest --test-dir build

Settings: `HOST`, `PORT`, `REDIS_HOST`, `REDIS_PORT`.

## Load test
    build/loadgen <port> <connections> <msgs_per_sec> <seconds> [user_prefix]

Measured on one Mac (two instances, 20,000 connections, 1,000 msg/s for 60s):
60,000/60,000 delivered, p99 about 8 ms. Load generator and servers shared the machine.
