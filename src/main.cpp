#include <hiredis/hiredis.h>
#include <sys/resource.h>

#include <algorithm>
#include <atomic>
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/websocket.hpp>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <thread>

#include "hub.hpp"
#include "user.hpp"

namespace net = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
using tcp = net::ip::tcp;

namespace {
std::string env(const char* key, const char* fallback) {
    const char* v = std::getenv(key);
    return v ? v : fallback;
}

// One client connection. All socket work runs on the connection's strand.
std::atomic<bool> subscribed{false};  // false while messages would be lost

class Session : public Subscriber, public std::enable_shared_from_this<Session> {
public:
    Session(tcp::socket socket, Hub& hub) : ws_(std::move(socket)), hub_(hub) {}
    ~Session() override {
        if (!user_.empty()) hub_.remove(user_, this);
    }

    void start() {
        beast::get_lowest_layer(ws_).expires_after(std::chrono::seconds(10));
        http::async_read(ws_.next_layer(), buffer_, request_,
                         [self = shared_from_this()](beast::error_code ec, std::size_t) {
                             if (!ec) self->on_request();
                         });
    }

    void send(std::shared_ptr<const std::string> msg) override {
        net::post(ws_.get_executor(), [self = shared_from_this(), msg = std::move(msg)] {
            if (self->closed_) return;
            if (self->queue_.size() >= 100) return self->close();  // slow consumer
            self->queue_.push_back(msg);
            if (self->queue_.size() == 1) self->write();
        });
    }

private:
    void on_request() {
        if (!websocket::is_upgrade(request_)) return reply(subscribed ? http::status::ok : http::status::service_unavailable);
        auto user = parse_user({request_.target().data(), request_.target().size()});
        if (!user) return reply(http::status::bad_request);

        beast::get_lowest_layer(ws_).expires_never();
        ws_.set_option(websocket::stream_base::timeout::suggested(beast::role_type::server));
        ws_.read_message_max(4096);
        ws_.async_accept(request_, [self = shared_from_this(), id = *user](beast::error_code ec) {
            if (ec) return;
            self->user_ = id;
            self->hub_.add(id, self);
            self->read();
        });
    }

    // Plain HTTP requests report how many clients are connected.
    void reply(http::status status) {
        auto res = std::make_shared<http::response<http::string_body>>(status, request_.version());
        res->body() = "connections " + std::to_string(hub_.size()) + "\n";
        res->prepare_payload();
        http::async_write(ws_.next_layer(), *res,
                          [self = shared_from_this(), res](beast::error_code, std::size_t) {});
    }

    // Client messages are ignored; reading detects disconnects and answers pings.
    void read() {
        buffer_.consume(buffer_.size());
        ws_.async_read(buffer_, [self = shared_from_this()](beast::error_code ec, std::size_t) {
            if (ec) return self->close();
            self->read();
        });
    }

    void write() {
        ws_.async_write(net::buffer(*queue_.front()),
                        [self = shared_from_this()](beast::error_code ec, std::size_t) {
                            if (ec) return self->close();
                            self->queue_.pop_front();
                            if (!self->queue_.empty() && !self->closed_) self->write();
                        });
    }

    void close() {
        closed_ = true;
        beast::error_code ec;
        beast::get_lowest_layer(ws_).socket().close(ec);
    }

    websocket::stream<beast::tcp_stream> ws_;
    Hub& hub_;
    beast::flat_buffer buffer_;
    http::request<http::string_body> request_;
    std::deque<std::shared_ptr<const std::string>> queue_;
    std::string user_;
    bool closed_ = false;
};

void accept(tcp::acceptor& acceptor, net::io_context& io, Hub& hub) {
    acceptor.async_accept(net::make_strand(io),
                          [&](beast::error_code ec, tcp::socket socket) {
                              if (!ec) std::make_shared<Session>(std::move(socket), hub)->start();
                              else std::cerr << "accept: " << ec.message() << '\n';
                              accept(acceptor, io, hub);
                          });
}

// Forwards Redis messages on notify:<user> to that user's connections, reconnecting forever.
void subscribe(Hub& hub) {
    const std::string host = env("REDIS_HOST", "127.0.0.1");
    const int port = std::stoi(env("REDIS_PORT", "6379"));
    while (true) {
        redisContext* ctx = redisConnect(host.c_str(), port);
        void* reply = nullptr;
        if (ctx && !ctx->err) reply = redisCommand(ctx, "PSUBSCRIBE notify:*");
        while (reply) {
            auto* r = static_cast<redisReply*>(reply);
            if (r->type == REDIS_REPLY_ARRAY && r->elements == 4) {  // pmessage
                std::string channel(r->element[2]->str, r->element[2]->len);
                hub.publish(channel.substr(7), {r->element[3]->str, r->element[3]->len});
            }
            else if (r->type == REDIS_REPLY_ARRAY) subscribed = true;  // PSUBSCRIBE confirmed
            freeReplyObject(reply);
            if (redisGetReply(ctx, &reply) != REDIS_OK) reply = nullptr;
        }
        subscribed = false;
        std::cerr << "redis unavailable, retrying\n";
        if (ctx) redisFree(ctx);
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
}
}  // namespace

int main() {
    rlimit lim{};
    getrlimit(RLIMIT_NOFILE, &lim);
    lim.rlim_cur = std::min<rlim_t>(lim.rlim_max, 65536);
    if (setrlimit(RLIMIT_NOFILE, &lim) != 0) {
        lim.rlim_cur = 10240;  // macOS per-process default
        setrlimit(RLIMIT_NOFILE, &lim);
    }

    const int threads = std::max(2u, std::thread::hardware_concurrency());
    net::io_context io(threads);
    Hub hub;
    tcp::endpoint endpoint(net::ip::make_address(env("HOST", "127.0.0.1")),
                           static_cast<unsigned short>(std::stoi(env("PORT", "8081"))));
    tcp::acceptor acceptor(io, endpoint);
    accept(acceptor, io, hub);

    net::signal_set signals(io, SIGINT, SIGTERM);
    signals.async_wait([&](beast::error_code, int) { std::_Exit(0); });

    std::thread(subscribe, std::ref(hub)).detach();
    std::cout << "listening on " << endpoint << std::endl;
    std::vector<std::thread> pool;
    for (int i = 1; i < threads; i++) pool.emplace_back([&] { io.run(); });
    io.run();
}
