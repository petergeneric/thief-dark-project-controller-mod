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
#include <utility>

namespace gamepad {

using Clock = std::chrono::steady_clock;
using WheelSlot = std::pair<std::size_t, std::size_t>;
using Pages = std::array<std::size_t, 2>;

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
    std::optional<Ring> ring(std::size_t wheel, std::size_t slots) const noexcept;
    std::optional<WheelSlot> mouse_slot(Point cursor, Pages slots) const noexcept;
    float base_radius() const noexcept { return base_radius_; }
    Point centre(std::size_t wheel) const noexcept { return centres_[wheel]; }

  private:
    Point origin_;
    Point size_;
    float base_radius_;
    std::array<Point, 2> centres_;
};

struct PageStatus {
    std::size_t index;
    std::size_t count;
};

struct WheelView {
    std::array<std::span<const Entry>, 2> wheels;
    Pages slot_counts;
    bool weapon_placeholders;
    std::optional<WheelSlot> selection;
    std::size_t active_wheel;
    std::array<PageStatus, 2> pages;
    std::optional<Point> cursor;
    Clock::duration elapsed;
};

class Session {
  public:
    Session(WheelContents contents, const InputSample& sample, Pages page);
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    Pages page() const noexcept { return page_; }
    bool empty() const noexcept { return contents_.slots(0).empty() && contents_.slots(1).empty(); }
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

    std::optional<WheelSlot> update_sticks(const InputSample& sample, Pages counts,
                                           Clock::time_point now) noexcept;
    std::size_t page_count(std::size_t wheel) const noexcept;
    Pages slot_counts() const noexcept;
    std::span<const Entry> page_entries(std::size_t wheel) const noexcept;

    std::optional<Clock::time_point> opened_;
    WheelContents contents_;
    Pages page_;
    std::array<Point, 2> baseline_;
    std::array<bool, 2> handled_clicks_;
    std::array<bool, 2> page_keys_;
    bool controller_;
    std::array<StickSelection, 2> stick_selections_{};
    Point cursor_{0.5f, 0.5f};
    std::size_t active_wheel_{};
    std::optional<WheelSlot> selection_;
};

}
