#pragma once

#include "inventory_entry.hpp"

#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace gamepad {

enum class InventoryReadMode { NewEntriesOnly, AllEntries };

using ReadEntries =
    std::function<std::expected<std::vector<InventoryEntry>, const char*>(std::span<const std::int32_t>)>;

// Keeps existing objects in order and appends new arrivals.
// The reader returns entries in the requested order. An empty optional means no update was needed.
std::expected<std::optional<std::vector<InventoryEntry>>, const char*>
refresh_inventory(std::span<const InventoryEntry> previous, std::span<const std::int32_t> ids,
                  InventoryReadMode mode, const ReadEntries& read);

}
