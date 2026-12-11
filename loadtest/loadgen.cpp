// Opens N WebSocket clients, publishes through Redis and measures delivery latency.
// usage: loadgen <port> <connections> <msgs_per_sec> <seconds> [user_prefix]
#include <hiredis/hiredis.h>
#include <sys/resource.h>

#include <algorithm>
#include <atomic>
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/websocket.hpp>
#include <iostream>
#include <thread>
#include <vector>

namespace net = boost::asio;
namespace beast = boost::beast;
using tcp = net::ip::tcp;
using Clock = std::chrono::steady_clock;

static long long now_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count();
}

static std::vector<long long> latencies;  // only touched by the single io thread
static std::atomic<int> connected{0}, failed{0};

struct Client : std::enable_shared_from_this<Client> {
    beast::websocket::stream<tcp::socket> ws;
    beast::flat_buffer buffer;
    explicit Client(net::io_context& io) : ws(io) {}
    void read() {
        ws.async_read(buffer, [self = shared_from_this()](beast::error_code ec, std::size_t) {
            if (ec) return;
            latencies.push_back(now_us() - std::stoll(beast::buffers_to_string(self->buffer.data())));
            self->buffer.consume(self->buffer.size());
            self->read();
        });
    }
};

int main(int argc, char** argv) {
    if (argc < 5) { std::cerr << "usage: loadgen port connections rate seconds [prefix]\n"; return 2; }
    const auto port = static_cast<unsigned short>(std::stoi(argv[1]));
    const int total = std::stoi(argv[2]), rate = std::stoi(argv[3]), seconds = std::stoi(argv[4]);
    const std::string prefix = argc > 5 ? argv[5] : "u";

    rlimit lim{};
    getrlimit(RLIMIT_NOFILE, &lim);
    lim.rlim_cur = std::min<rlim_t>(lim.rlim_max, 10240);
    setrlimit(RLIMIT_NOFILE, &lim);

    net::io_context io;
    auto guard = net::make_work_guard(io);
    std::vector<std::shared_ptr<Client>> clients;
    int next = 0;
    std::function<void()> connect = [&] {
        if (next >= total) return;
        const int i = next++;
        auto c = std::make_shared<Client>(io);
        clients.push_back(c);
        c->ws.next_layer().async_connect(
            {net::ip::make_address("127.0.0.1"), port}, [&, c, i](beast::error_code ec) {
                if (ec) { failed++; return connect(); }
                c->ws.async_handshake("127.0.0.1", "/ws?user=" + prefix + std::to_string(i),
                                      [&, c](beast::error_code ec) {
                                          if (ec) failed++;
                                          else { connected++; c->read(); }
                                          connect();
                                      });
            });
    };
    net::post(io, [&] { for (int i = 0; i < 64; i++) connect(); });  // 64 handshakes in flight
    std::thread runner([&] { io.run(); });

    const auto deadline = Clock::now() + std::chrono::seconds(120);
    while (connected + failed < total && Clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    std::cout << "connected " << connected << "/" << total << std::endl;

    redisContext* redis = redisConnect("127.0.0.1", std::getenv("REDIS_PORT") ? std::stoi(std::getenv("REDIS_PORT")) : 6379);
    if (!redis || redis->err) { std::cerr << "redis unavailable\n"; return 1; }
    const long messages = static_cast<long>(rate) * seconds;
    const auto start = Clock::now();
    for (long m = 0; m < messages; m++) {
        std::this_thread::sleep_until(start + std::chrono::microseconds(m * 1000000 / rate));
        const std::string channel = "notify:" + prefix + std::to_string(m % total);
        const std::string stamp = std::to_string(now_us());
        freeReplyObject(redisCommand(redis, "PUBLISH %s %s", channel.c_str(), stamp.c_str()));
    }
    std::this_thread::sleep_for(std::chrono::seconds(2));
    io.stop();
    runner.join();

    std::sort(latencies.begin(), latencies.end());
    auto pct = [&](double p) { return latencies.empty() ? 0.0 : latencies[std::size_t(p * (latencies.size() - 1))] / 1000.0; };
    std::cout << "delivered " << latencies.size() << "/" << messages << "  p50 " << pct(0.5)
              << "ms  p99 " << pct(0.99) << "ms  max " << pct(1.0) << "ms" << std::endl;
    return connected == total && latencies.size() == static_cast<std::size_t>(messages) ? 0 : 1;
}
