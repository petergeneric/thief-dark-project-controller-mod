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
constexpr WheelPair<std::size_t> page_sizes{weapon_slots, item_page_size};
constexpr SlotCounts minimum_slots{{5, 9}};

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

std::optional<Ring> WheelGeometry::ring(Wheel wheel, std::size_t slots) const noexcept {
    if (!slots) {
        return std::nullopt;
    }
    return Ring{centres_[wheel], base_radius_, tau / static_cast<float>(slots)};
}

std::optional<WheelSlot> WheelGeometry::mouse_slot(Point cursor, SlotCounts slots) const noexcept {
    const auto [x, y] = cursor_position(cursor);
    for (const auto wheel : wheel_order) {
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

WheelSession::WheelSession(WheelContents contents, const InputSample& sample, PageIndices page)
    : contents_{std::move(contents)}, page_{page}, baseline_{sample.sticks},
      handled_clicks_{sample.stick_clicks}, page_keys_{sample.page_keys}, controller_{sample.controller},
      active_wheel_{contents_.slots(Wheel::Weapons).empty() ? Wheel::Items : Wheel::Weapons} {
    for (const auto wheel : wheel_order) {
        if (page_[wheel] >= page_count(wheel)) {
            page_[wheel] = 0;
        }
    }
}

std::size_t WheelSession::page_count(Wheel wheel) const noexcept {
    const auto size = page_sizes[wheel];
    const auto count = contents_.slots(wheel).size();
    return std::max<std::size_t>(1, count / size + (count % size != 0));
}

std::span<const WheelEntry> WheelSession::page_entries(Wheel wheel) const noexcept {
    const auto start = page_[wheel] * page_sizes[wheel];
    const auto slots = contents_.slots(wheel);
    return slots.subspan(start, std::min(page_sizes[wheel], slots.size() - start));
}

SlotCounts WheelSession::slot_counts() const noexcept {
    SlotCounts result{};
    for (const auto wheel : wheel_order) {
        if (const auto count = page_entries(wheel).size()) {
            result[wheel] = std::max(count, minimum_slots[wheel]);
        }
    }
    return result;
}

std::optional<std::int32_t> WheelSession::update(const WheelGeometry& geometry, const InputSample& sample,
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
        const bool use_item_wheel = counts.items && (!counts.weapons || cursor_[0] > 0.5f);
        const auto wheel = use_item_wheel ? Wheel::Items : Wheel::Weapons;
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

std::optional<WheelSlot> WheelSession::update_sticks(const InputSample& sample, SlotCounts counts,
                                                     Clock::time_point now) noexcept {
    WheelPair<float> magnitude;
    for (const auto wheel : wheel_order) {
        const auto stick = std::to_underlying(wheel);
        auto& selection = stick_selections_[wheel];
        if (sample.stick_clicks[stick] && !handled_clicks_[stick]) {
            page_[wheel] = (page_[wheel] + 1) % page_count(wheel);
            baseline_[stick] = {};
            selection = {};
            continue;
        }
        const auto [x, y] = sample.sticks[stick];
        const auto [base_x, base_y] = baseline_[stick];
        const auto strength = std::min(std::hypot(x, y), std::hypot(x - base_x, y - base_y));
        magnitude[wheel] = strength;
        if (strength > stick_threshold) {
            selection.slot = direction_slot({x, y}, counts[wheel]);
            selection.clear_at.reset();
        } else if (strength <= dead_zone) {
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
    if (counts.weapons && magnitude.weapons > stick_threshold && magnitude.weapons >= magnitude.items) {
        active_wheel_ = Wheel::Weapons;
    } else if (counts.items && magnitude.items > stick_threshold) {
        active_wheel_ = Wheel::Items;
    }
    if (const auto slot = stick_selections_[active_wheel_].slot) {
        return WheelSlot{active_wheel_, *slot};
    }
    return std::nullopt;
}

WheelView WheelSession::view(Clock::time_point now) const& noexcept {
    return {{page_entries(Wheel::Weapons), page_entries(Wheel::Items)},
            slot_counts(),
            contents_.weapon_placeholders() && page_.weapons == 0,
            selection_,
            active_wheel_,
            {PageStatus{page_.weapons, page_count(Wheel::Weapons)},
             PageStatus{page_.items, page_count(Wheel::Items)}},
            controller_ ? std::nullopt : std::optional{cursor_},
            now - opened_.value_or(now)};
}

}
