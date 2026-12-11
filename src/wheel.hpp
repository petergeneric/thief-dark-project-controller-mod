#pragma once

#include "geometry.hpp"
#include "input_sample.hpp"
#include "wheel_layout.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace gamepad {

using Clock = std::chrono::steady_clock;

struct WheelSlot {
    Wheel wheel;
    std::size_t slot;
};

struct PageIndices : WheelPair<std::size_t> {
    constexpr bool operator==(const PageIndices& other) const noexcept {
        return weapons == other.weapons && items == other.items;
    }
};

struct SlotCounts : WheelPair<std::size_t> {
    constexpr bool operator==(const SlotCounts& other) const noexcept {
        return weapons == other.weapons && items == other.items;
    }
};

inline constexpr std::size_t item_page_size = 16;

struct Ring {
    Point centre;
    float base_radius;
    float slot_angle;

    Point point(float slot) const noexcept;
    float icon_size() const noexcept;
};

class WheelGeometry {
  public:
    WheelGeometry(Point origin, Point size) noexcept;
    Point viewport_size() const noexcept { return size_; }
    Point cursor_position(Point cursor) const noexcept;
    std::optional<Ring> ring(Wheel wheel, std::size_t slots) const noexcept;
    std::optional<WheelSlot> mouse_slot(Point cursor, SlotCounts slots) const noexcept;
    float base_radius() const noexcept { return base_radius_; }
    Point centre(Wheel wheel) const noexcept { return centres_[wheel]; }

  private:
    Point origin_;
    Point size_;
    float base_radius_;
    WheelPair<Point> centres_;
};

struct PageStatus {
    std::size_t index;
    std::size_t count;
};

struct WheelView {
    WheelPair<std::span<const WheelEntry>> wheels;
    SlotCounts slot_counts;
    bool weapon_placeholders;
    std::optional<WheelSlot> selection;
    Wheel active_wheel;
    WheelPair<PageStatus> pages;
    std::optional<Point> cursor;
    Clock::duration elapsed;
};

class WheelSession {
  public:
    WheelSession(WheelContents contents, const InputSample& sample, PageIndices page);
    WheelSession(const WheelSession&) = delete;
    WheelSession& operator=(const WheelSession&) = delete;

    PageIndices page() const noexcept { return page_; }
    bool empty() const noexcept {
        return contents_.slots(Wheel::Weapons).empty() && contents_.slots(Wheel::Items).empty();
    }
    std::optional<std::int32_t> update(const WheelGeometry& geometry, const InputSample& sample,
                                       Clock::time_point now) noexcept;
    // The view borrows inventory from this session. Refresh it after an update.
    WheelView view(Clock::time_point now) const& noexcept;
    WheelView view(Clock::time_point) const&& = delete;

  private:
    struct StickSelection {
        std::optional<std::size_t> slot;
        std::optional<Clock::time_point> clear_at;
    };

    std::optional<WheelSlot> update_sticks(const InputSample& sample, SlotCounts counts,
                                           Clock::time_point now) noexcept;
    std::size_t page_count(Wheel wheel) const noexcept;
    SlotCounts slot_counts() const noexcept;
    std::span<const WheelEntry> page_entries(Wheel wheel) const noexcept;

    std::optional<Clock::time_point> opened_;
    WheelContents contents_;
    PageIndices page_;
    std::array<Point, 2> baseline_;
    std::array<bool, 2> handled_clicks_;
    std::array<bool, 2> page_keys_;
    bool controller_;
    WheelPair<StickSelection> stick_selections_{};
    Point cursor_{0.5f, 0.5f};
    Wheel active_wheel_{Wheel::Weapons};
    std::optional<WheelSlot> selection_;
};

}
