// (noxcpp) What a host keeps of recent queries by where they came from (ServerTransport: the
// extended queries, for the connect and the join from there): an entry for each address and port,
// let go once it's older than a keep time (at the next query's sweep: the oldest first, in the
// order they came, so a sweep looks only at those it lets go), and at most `cap` of them (the
// oldest let go first: a flood of queries from many ports can't grow it without end). Each
// address's ports are listed too, so a join from an address looks only at that address's entries.
//
// The sweep goes by the order the entries were touched: it lets go of exactly the entries a walk
// of them all would (nowMs - when > keepMs, in unsigned milliseconds) as long as the times it's
// given run forward, as a clock's do.
#pragma once

#include "noxcore/net/udp_socket.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace nox::net {

struct EndpointHash {
    std::size_t operator()(const Endpoint& e) const noexcept
    {
        return std::hash<std::uint64_t>{}((static_cast<std::uint64_t>(e.address) << 16) | e.port);
    }
};

template <class T>
class RecentEndpoints {
public:
    struct Entry {
        std::uint32_t when = 0; ///< its last touch (ms)
        T value{};
        std::uint64_t serial = 0; ///< (its place in the order: which of its touches is its last)
    };

    explicit RecentEndpoints(std::size_t cap) : cap_(cap) {}

    std::size_t size() const noexcept { return map_.size(); }
    const Entry* find(const Endpoint& at) const
    {
        const auto it = map_.find(at);
        return it == map_.end() ? nullptr : &it->second;
    }
    Entry* find(const Endpoint& at)
    {
        const auto it = map_.find(at);
        return it == map_.end() ? nullptr : &it->second;
    }
    /// The entry from `at` touched at `nowMs` (now the newest): its value kept, or a new one (the
    /// oldest let go first when there are `cap` already).
    T& touch(const Endpoint& at, std::uint32_t nowMs)
    {
        auto it = map_.find(at);
        if (it == map_.end()) {
            while (map_.size() >= cap_ && !map_.empty()) {
                dropOldest();
            }
            it = map_.try_emplace(at).first;
            byAddress_[at.address].insert(at.port);
        }
        it->second.when = nowMs;
        it->second.serial = ++serial_;
        order_.emplace_back(serial_, at);
        if (order_.size() > 2 * map_.size() + 64) {
            compact();
        }
        return it->second.value;
    }
    bool erase(const Endpoint& at)
    {
        const auto it = map_.find(at);
        if (it == map_.end()) {
            return false;
        }
        map_.erase(it);
        const auto ports = byAddress_.find(at.address);
        ports->second.erase(at.port);
        if (ports->second.empty()) {
            byAddress_.erase(ports);
        }
        return true; // (its place in the order goes when the sweep comes to it)
    }
    /// Lets go of the entries older than `keepMs` at `nowMs`, the oldest first.
    void expire(std::uint32_t nowMs, std::uint32_t keepMs)
    {
        while (!order_.empty()) {
            const auto& [serial, at] = order_.front();
            const auto it = map_.find(at);
            if (it != map_.end() && it->second.serial == serial) {
                if (nowMs - it->second.when <= keepMs) {
                    break;
                }
                erase(at);
            }
            order_.pop_front();
        }
    }
    /// Whether any entry is from `address` (any port).
    bool anyAt(std::uint32_t address) const { return byAddress_.contains(address); }
    /// f(entry) for each entry from `address` (any port), in no order, till f says true; whether one did.
    template <class F>
    bool findAt(std::uint32_t address, F&& f) const
    {
        const auto ports = byAddress_.find(address);
        if (ports == byAddress_.end()) {
            return false;
        }
        for (const std::uint16_t port : ports->second) {
            if (f(map_.at(Endpoint{address, port}))) {
                return true;
            }
        }
        return false;
    }

private:
    void dropOldest()
    {
        while (!order_.empty()) {
            const auto [serial, at] = order_.front();
            order_.pop_front();
            const auto it = map_.find(at);
            if (it != map_.end() && it->second.serial == serial) {
                erase(at);
                return;
            }
        }
    }
    /// The order without the touches that aren't their entry's last (each entry's once).
    void compact()
    {
        std::erase_if(order_, [&](const std::pair<std::uint64_t, Endpoint>& o) {
            const auto it = map_.find(o.second);
            return it == map_.end() || it->second.serial != o.first;
        });
    }

    std::unordered_map<Endpoint, Entry, EndpointHash> map_;
    std::deque<std::pair<std::uint64_t, Endpoint>> order_; ///< (serial, from) as touched, oldest first
    std::unordered_map<std::uint32_t, std::unordered_set<std::uint16_t>> byAddress_;
    std::uint64_t serial_ = 0;
    std::size_t cap_;
};

} // namespace nox::net
