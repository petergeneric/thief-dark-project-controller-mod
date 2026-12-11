#include "wheel.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace gamepad {
namespace {

using namespace std::chrono_literals;
constexpr float ring_inner = 0.32f;
constexpr float ring_icons = 0.64f;
constexpr float ring_outer = 0.92f;
constexpr float half_pi = std::numbers::pi_v<float> / 2;
constexpr float tau = 2 * std::numbers::pi_v<float>;
constexpr float dead_zone = 0.15f;
constexpr Pages page_sizes{weapon_slots, item_page_size};
constexpr Pages minimum_slots{5, 9};

std::optional<std::size_t> direction_slot(Point direction, std::size_t slots) noexcept {
    const auto [x, y] = direction;
    if (!slots || !std::isfinite(x) || !std::isfinite(y)) {
        return std::nullopt;
    }
    auto angle = std::fmod(half_pi - std::atan2(y, x), tau);
    if (angle < 0) {
        angle += tau;
    }
    return static_cast<std::size_t>(std::round(angle / tau * static_cast<float>(slots))) % slots;
}

}

WheelGeometry::WheelGeometry(Point origin, Point size) noexcept
    : origin_{origin}, size_{size}, base_radius_{std::min(size[0], size[1]) * 0.32f} {
    const auto [x, y] = cursor_position({0.5f, 0.5f});
    const auto offset = base_radius_ * 1.125f;
    centres_ = {Point{x - offset, y}, Point{x + offset, y}};
}

Point WheelGeometry::cursor_position(Point cursor) const noexcept {
    return {origin_[0] + cursor[0] * size_[0], origin_[1] + cursor[1] * size_[1]};
}

std::optional<Ring> WheelGeometry::ring(std::size_t wheel, std::size_t slots) const noexcept {
    if (!slots) {
        return std::nullopt;
    }
    return Ring{centres_[wheel], base_radius_, tau / static_cast<float>(slots)};
}

std::optional<WheelSlot> WheelGeometry::mouse_slot(Point cursor, Pages slots) const noexcept {
    const auto [x, y] = cursor_position(cursor);
    for (std::size_t wheel = 0; wheel < centres_.size(); ++wheel) {
        const auto [cx, cy] = centres_[wheel];
        const Point offset{x - cx, y - cy};
        const float radius = std::hypot(offset[0], offset[1]);
        if (radius >= base_radius_ * ring_inner && radius <= base_radius_ * ring_outer) {
            if (const auto slot = direction_slot(offset, slots[wheel])) {
                return WheelSlot{wheel, *slot};
            }
        }
    }
    return std::nullopt;
}

Point Ring::point(float slot) const noexcept {
    const auto angle = half_pi - slot * slot_angle;
    const auto radius = base_radius * ring_icons;
    return {centre[0] + std::cos(angle) * radius, centre[1] + std::sin(angle) * radius};
}

float Ring::icon_size() const noexcept {
    const auto angular = ring_icons * std::sin(slot_angle / 2);
    const auto radial = std::min(ring_icons - ring_inner, ring_outer - ring_icons);
    return std::max(8.0f, 1.4f * base_radius * std::min(angular, radial));
}

Session::Session(WheelContents contents, const InputSample& sample, Pages page)
    : contents_{std::move(contents)}, page_{page}, baseline_{sample.sticks},
      handled_clicks_{sample.stick_clicks}, page_keys_{sample.page_keys}, controller_{sample.controller},
      active_wheel_{contents_.slots(0).empty() ? 1u : 0u} {
    for (std::size_t wheel = 0; wheel < page_.size(); ++wheel) {
        if (page_[wheel] >= page_count(wheel)) {
            page_[wheel] = 0;
        }
    }
}

std::size_t Session::page_count(std::size_t wheel) const noexcept {
    const auto size = page_sizes[wheel];
    const auto count = contents_.slots(wheel).size();
    return std::max<std::size_t>(1, count / size + (count % size != 0));
}

std::span<const Entry> Session::page_entries(std::size_t wheel) const noexcept {
    const auto start = page_[wheel] * page_sizes[wheel];
    const auto slots = contents_.slots(wheel);
    return slots.subspan(start, std::min(page_sizes[wheel], slots.size() - start));
}

Pages Session::slot_counts() const noexcept {
    Pages result{};
    for (std::size_t wheel = 0; wheel < result.size(); ++wheel) {
        if (const auto count = page_entries(wheel).size()) {
            result[wheel] = std::max(count, minimum_slots[wheel]);
        }
    }
    return result;
}

std::optional<std::int32_t> Session::update(const WheelGeometry& geometry, const InputSample& sample,
                                            Clock::time_point now) noexcept {
    if (!opened_) {
        opened_ = now;
    }
    controller_ = sample.controller;
    for (std::size_t i = 0; i < baseline_.size(); ++i) {
        const auto [x, y] = sample.sticks[i];
        if (std::hypot(x, y) < dead_zone) {
            baseline_[i] = {};
        }
    }
    const auto counts = slot_counts();
    if (sample.controller) {
        selection_ = update_sticks(sample, counts, now);
    } else {
        stick_selections_ = {};
        const auto viewport = geometry.viewport_size();
        for (std::size_t i = 0; i < cursor_.size(); ++i) {
            if (viewport[i] > 0 && std::isfinite(sample.mouse_delta[i])) {
                cursor_[i] = std::clamp(cursor_[i] + sample.mouse_delta[i] / viewport[i], 0.0f, 1.0f);
            }
        }
        const auto wheel = counts[1] && (!counts[0] || cursor_[0] > 0.5f) ? 1u : 0u;
        active_wheel_ = wheel;
        const bool left = sample.page_keys[0] && !page_keys_[0];
        const bool right = sample.page_keys[1] && !page_keys_[1];
        if (left != right) {
            const auto count = page_count(wheel);
            page_[wheel] = (page_[wheel] + (right ? 1 : count - 1)) % count;
        }
        selection_ = geometry.mouse_slot(cursor_, slot_counts());
    }

    // Track releases in both modes so a held click is not repeated when switching modes.
    for (std::size_t i = 0; i < handled_clicks_.size(); ++i) {
        handled_clicks_[i] = sample.stick_clicks[i] && (handled_clicks_[i] || sample.controller);
    }
    page_keys_ = sample.page_keys;
    if (selection_) {
        const auto [wheel, slot] = *selection_;
        const auto entries = page_entries(wheel);
        if (slot < entries.size()) {
            if (const auto& entry = entries[slot]) {
                active_wheel_ = wheel;
                return entry->object_id;
            }
        }
        selection_.reset();
    }
    return std::nullopt;
}

std::optional<WheelSlot> Session::update_sticks(const InputSample& sample, Pages counts,
                                                Clock::time_point now) noexcept {
    std::array<float, 2> magnitude{};
    for (std::size_t i = 0; i < magnitude.size(); ++i) {
        if (sample.stick_clicks[i] && !handled_clicks_[i]) {
            page_[i] = (page_[i] + 1) % page_count(i);
            baseline_[i] = {};
            stick_selections_[i] = {};
            continue;
        }
        const auto [x, y] = sample.sticks[i];
        const auto [base_x, base_y] = baseline_[i];
        magnitude[i] = std::min(std::hypot(x, y), std::hypot(x - base_x, y - base_y));
        auto& selection = stick_selections_[i];
        if (magnitude[i] > stick_threshold) {
            selection.slot = direction_slot({x, y}, counts[i]);
            selection.clear_at.reset();
        } else if (magnitude[i] <= dead_zone) {
            if (!selection.clear_at) {
                selection.clear_at = now + 500ms;
            }
            if (now >= *selection.clear_at) {
                selection.slot.reset();
            }
        } else {
            selection.clear_at.reset();
        }
    }
    if (counts[0] && magnitude[0] > stick_threshold && magnitude[0] >= magnitude[1]) {
        active_wheel_ = 0;
    } else if (counts[1] && magnitude[1] > stick_threshold) {
        active_wheel_ = 1;
    }
    if (const auto slot = stick_selections_[active_wheel_].slot) {
        return WheelSlot{active_wheel_, *slot};
    }
    return std::nullopt;
}

WheelView Session::view(Clock::time_point now) const& noexcept {
    return {{page_entries(0), page_entries(1)},
            slot_counts(),
            contents_.weapon_placeholders() && page_[0] == 0,
            selection_,
            active_wheel_,
            {PageStatus{page_[0], page_count(0)}, PageStatus{page_[1], page_count(1)}},
            controller_ ? std::nullopt : std::optional{cursor_},
            now - opened_.value_or(now)};
}

}
