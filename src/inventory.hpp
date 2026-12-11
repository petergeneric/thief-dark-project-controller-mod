#pragma once

#include "osm.hpp"
#include "wheel_layout.hpp"

#include <chrono>
#include <expected>
#include <optional>
#include <utility>

namespace gamepad {

class InventoryService {
  public:
    InventoryService(dark::ComRef<dark::IScriptMan> manager, dark::ComRef<dark::IMalloc> allocator) noexcept
        : manager_{std::move(manager)}, allocator_{std::move(allocator)} {}

    void poll_changes();
    std::expected<WheelContents, const char*> opening_snapshot();

  private:
    bool poll_due(std::chrono::steady_clock::time_point now) const noexcept;
    std::expected<void, const char*> refresh(InventoryReadMode mode);
    std::expected<std::vector<InventoryEntry>, const char*>
    read_entries(const dark::ComRef<dark::IContainSys>& contain,
                 const dark::ComRef<dark::IObjectService>& object, std::span<const std::int32_t> ids);

    dark::ComRef<dark::IScriptMan> manager_;
    dark::ComRef<dark::IMalloc> allocator_;
    std::optional<std::int32_t> player_;
    InventoryLayout layout_;
    std::optional<std::chrono::steady_clock::time_point> last_poll_;
};

}
