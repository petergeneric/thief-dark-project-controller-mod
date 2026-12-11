#pragma once

#include "inventory_tracking.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace gamepad {

using Entry = std::optional<InventoryEntry>;

class WheelContents {
  public:
    std::span<const Entry> slots(std::size_t wheel) const& noexcept { return wheels_[wheel]; }
    std::span<const Entry> slots(std::size_t) const&& = delete;
    bool weapon_placeholders() const noexcept { return weapon_placeholders_; }

  private:
    friend class InventoryLayout;

    std::array<std::vector<Entry>, 2> wheels_;
    bool weapon_placeholders_{};
};

class InventoryLayout {
  public:
    void clear() noexcept { entries_.clear(); }
    std::expected<void, const char*> refresh(std::span<const std::int32_t> ids, InventoryReadMode mode,
                                             const ReadEntries& read);
    std::expected<void, const char*> refresh_with_pending_poll(std::span<const std::int32_t> ids,
                                                               const ReadEntries& read);
    WheelContents snapshot() const;

  private:
    // The reference regroups the previously packed order when the inventory changes.
    std::vector<InventoryEntry> entries_;
};

}
