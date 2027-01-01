#pragma once
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

namespace TS::QuestInboxRules {
    using Clock = std::chrono::steady_clock;
    template<class T> struct Entry {
        std::uint64_t epoch{};
        Clock::time_point received{};
        T value;
    };
    template<class T> class Inbox {
        std::mutex lock;
        std::deque<Entry<T>> items;
    public:
        bool Push(T value, std::uint64_t epoch, Clock::time_point now) {
            std::scoped_lock guard(lock);
            if (items.size() >= 1024) return false;
            items.push_back({epoch, now, std::move(value)});
            return true;
        }
        std::vector<Entry<T>> Take(std::size_t count) {
            std::scoped_lock guard(lock);
            std::vector<Entry<T>> out;
            while (count-- && !items.empty()) {
                out.push_back(std::move(items.front()));
                items.pop_front();
            }
            return out;
        }
        void Clear() {
            std::scoped_lock guard(lock);
            items.clear();
        }
    };
    struct StableCell {
        std::uint32_t cell{};
        Clock::time_point since{};
        bool Ready(bool safe, std::uint32_t id, Clock::time_point now) {
            if (!safe || !id) { cell=0; since={}; return false; }
            if (id!=cell) { cell=id; since=now; return false; }
            return now-since >= std::chrono::milliseconds(1250);
        }
    };
}
