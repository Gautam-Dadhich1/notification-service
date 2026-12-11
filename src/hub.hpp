#pragma once
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

struct Subscriber {
    virtual ~Subscriber() = default;
    virtual void send(std::shared_ptr<const std::string> msg) = 0;  // thread-safe
};

// Connected clients by user id. One user may have several connections.
class Hub {
public:
    void add(const std::string& user, const std::shared_ptr<Subscriber>& s) {
        std::lock_guard<std::mutex> lock(mutex_);
        users_.emplace(user, Entry{s.get(), s});
    }
    void remove(const std::string& user, const Subscriber* s) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto range = users_.equal_range(user);
        for (auto it = range.first; it != range.second; ++it)
            if (it->second.key == s) { users_.erase(it); return; }
    }
    void publish(const std::string& user, std::string msg) {
        std::vector<std::shared_ptr<Subscriber>> targets;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto range = users_.equal_range(user);
            for (auto it = range.first; it != range.second; ++it)
                if (auto s = it->second.ref.lock()) targets.push_back(std::move(s));
        }
        auto shared = std::make_shared<const std::string>(std::move(msg));
        for (auto& s : targets) s->send(shared);
    }
    std::size_t size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return users_.size();
    }

private:
    struct Entry {
        const Subscriber* key;
        std::weak_ptr<Subscriber> ref;
    };
    mutable std::mutex mutex_;
    std::unordered_multimap<std::string, Entry> users_;
};
