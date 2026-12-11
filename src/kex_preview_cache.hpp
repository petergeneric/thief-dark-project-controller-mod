#pragma once

#include "preview_geometry.hpp"

#include <functional>
#include <iterator>
#include <list>
#include <unordered_map>
#include <utility>

namespace gamepad::preview {

template <class Value> class Cache {
  public:
    static constexpr std::size_t capacity = 64;
    using Entry = std::pair<Key, Value>;

    Cache() = default;
    Cache(const Cache&) = delete;
    Cache& operator=(const Cache&) = delete;

    const Value* get(Key key) noexcept {
        const auto indexed = index_.find(key);
        if (indexed == index_.end()) {
            return nullptr;
        }
        const auto entry = indexed->second;
        entries_.splice(entries_.end(), entries_, entry);
        return &entry->second;
    }

    std::optional<Entry> insert(Key key, Value value) {
        const auto [indexed, inserted] = index_.try_emplace(key, entries_.end());
        try {
            entries_.emplace_back(key, std::move(value));
        } catch (...) {
            if (inserted) {
                index_.erase(indexed);
            }
            throw;
        }

        auto evicted = indexed->second;
        indexed->second = std::prev(entries_.end());
        if (inserted && entries_.size() > capacity) {
            evicted = entries_.begin();
            index_.erase(evicted->first);
        }
        if (evicted == entries_.end()) {
            return std::nullopt;
        }

        std::list<Entry> removed;
        removed.splice(removed.end(), entries_, evicted);
        return std::move(removed.front());
    }

    std::list<Entry> drain() noexcept {
        index_.clear();
        std::list<Entry> drained;
        drained.splice(drained.end(), entries_);
        return drained;
    }

  private:
    struct KeyHash {
        std::size_t operator()(const Key& key) const noexcept {
            auto hash = std::hash<std::int32_t>{}(key.object);
            for (const auto edge : key.size) {
                hash ^= std::hash<std::uint32_t>{}(edge) + 0x9e3779b9u + (hash << 6) + (hash >> 2);
            }
            return (hash << 1) | static_cast<std::size_t>(key.dimmed);
        }
    };

    using Entries = std::list<Entry>;
    Entries entries_;
    std::unordered_map<Key, typename Entries::iterator, KeyHash> index_;
};

}
