#pragma once

#include "geometry.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace gamepad {

struct WheelSessionId {
    std::uintptr_t receiver;
    std::size_t generation;

    bool operator==(const WheelSessionId&) const noexcept = default;
};

enum class WheelCloseAction { Ignore, Cancel, Commit };

constexpr WheelCloseAction wheel_close_action(bool closing_owned_wheel, bool is_open,
                                              auto binding_released) noexcept {
    if (!closing_owned_wheel || is_open) {
        return WheelCloseAction::Ignore;
    }
    return binding_released() ? WheelCloseAction::Commit : WheelCloseAction::Cancel;
}

// The game owns the receiver. Track its input by wheel session.
class WheelInputState {
  public:
    WheelSessionId session_id(const void* wheel) const noexcept {
        return {reinterpret_cast<std::uintptr_t>(wheel), generation_.load(std::memory_order_acquire)};
    }

    bool owns(const void* wheel) const noexcept {
        return wheel && wheel == owner_.load(std::memory_order_acquire);
    }

    void set_owner(void* wheel) noexcept {
        if (owner_.exchange(wheel, std::memory_order_acq_rel) != wheel) {
            pending_.store(0, std::memory_order_release);
            x_.store(0, std::memory_order_relaxed);
            y_.store(0, std::memory_order_relaxed);
        }
    }

    void note_opening(void* wheel, const void* live) noexcept {
        if (wheel && wheel == live) {
            set_owner(nullptr);
            generation_.fetch_add(1, std::memory_order_release);
        }
    }

    void set_selection(void* wheel, std::optional<std::int32_t> object) noexcept {
        if (owns(wheel)) {
            pending_.store(object.value_or(0), std::memory_order_release);
        }
    }

    std::int32_t take_selection() noexcept { return pending_.exchange(0, std::memory_order_acq_rel); }

    std::optional<std::int32_t> close_selection(void* wheel, WheelCloseAction action) noexcept {
        if (action == WheelCloseAction::Ignore || !owns(wheel)) {
            return std::nullopt;
        }
        const auto object = take_selection();
        set_owner(nullptr);
        if (action != WheelCloseAction::Commit || object <= 0) {
            return std::nullopt;
        }
        return object;
    }

    void add_motion(std::int32_t x, std::int32_t y) noexcept {
        x_.fetch_add(x, std::memory_order_relaxed);
        y_.fetch_add(y, std::memory_order_relaxed);
    }

    Point take_motion() noexcept {
        return {static_cast<float>(x_.exchange(0, std::memory_order_relaxed)),
                static_cast<float>(y_.exchange(0, std::memory_order_relaxed))};
    }

  private:
    std::atomic<void*> owner_{};
    std::atomic<std::size_t> generation_{};
    std::atomic<std::int32_t> pending_{};
    std::atomic<std::int32_t> x_{};
    std::atomic<std::int32_t> y_{};
};

}
