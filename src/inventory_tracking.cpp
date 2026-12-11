#include "inventory_tracking.hpp"

#include <algorithm>
#include <iterator>
#include <unordered_set>
#include <utility>

namespace gamepad {

std::expected<std::optional<std::vector<InventoryEntry>>, const char*>
refresh_inventory(std::span<const InventoryEntry> previous, std::span<const std::int32_t> ids,
                  InventoryReadMode mode, const ReadEntries& read) {
    std::unordered_set<std::int32_t> remaining{ids.begin(), ids.end()};
    const bool read_all = mode == InventoryReadMode::AllEntries;
    if (!read_all && remaining.size() == previous.size() &&
        std::ranges::all_of(previous,
                            [&](const auto& entry) { return remaining.contains(entry.object_id); })) {
        return std::nullopt;
    }

    std::vector<InventoryEntry> updated;
    if (!read_all) {
        updated.reserve(remaining.size());
    }
    std::vector<std::int32_t> read_ids;
    for (const auto& entry : previous) {
        if (!remaining.erase(entry.object_id)) {
            continue;
        }
        if (read_all) {
            read_ids.push_back(entry.object_id);
        } else {
            updated.push_back(entry);
        }
    }
    for (const auto id : ids) {
        if (remaining.erase(id)) {
            read_ids.push_back(id);
        }
    }

    if (read_ids.empty()) {
        return updated;
    }
    auto refreshed = read(read_ids);
    if (!refreshed) {
        return std::unexpected(refreshed.error());
    }
    if (read_all) {
        return std::move(*refreshed);
    }
    std::ranges::move(*refreshed, std::back_inserter(updated));
    return updated;
}

}
