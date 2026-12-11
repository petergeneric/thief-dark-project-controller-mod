#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

namespace gamepad {

inline constexpr std::uint32_t pad_face_right = 1;
inline constexpr std::uint32_t pad_face_up = 3;
inline constexpr std::uint32_t pad_left_stick = 7;

using GamepadId = std::uint32_t;

struct GamepadButton {
    std::uint32_t controller;
    std::uint32_t code;
    bool pressed;
    GamepadId device{};
};

enum class BindingAction { Forward, Consume, Save, Load };
enum class YAction { ToggleWeapon, ClearItem };

class GamepadChords {
  public:
    template <class StickHeld>
    BindingAction route(GamepadButton button, GamepadId device, bool available, StickHeld stick_held) {
        observe(device);
        if (!device || button.device != device) {
            return BindingAction::Forward;
        }
        if (button.code == pad_left_stick) {
            left_stick_held_ = button.pressed && available;
            return BindingAction::Forward;
        }
        if (button.code != pad_face_up && button.code != pad_face_right) {
            return BindingAction::Forward;
        }
        const bool save = button.code == pad_face_up;
        const unsigned flag = save ? 1 : 2;
        if (!button.pressed) {
            const bool consumed = (consumed_ & flag) != 0;
            consumed_ &= ~flag;
            return consumed ? BindingAction::Consume : BindingAction::Forward;
        }
        if (!available || !left_stick_held_ || !stick_held()) {
            left_stick_held_ = false;
            consumed_ &= ~flag;
            return BindingAction::Forward;
        }
        consumed_ |= flag;
        pending_ = save ? BindingAction::Save : BindingAction::Load;
        return *pending_;
    }

    std::optional<BindingAction> take_pending(GamepadId device) noexcept;

  private:
    void observe(GamepadId device) noexcept;

    GamepadId pad_{};
    bool left_stick_held_{};
    unsigned consumed_{};
    std::optional<BindingAction> pending_;
};

class YGesture {
    using TimePoint = std::chrono::steady_clock::time_point;

  public:
    void start(TimePoint now) noexcept;
    std::optional<YAction> release(TimePoint now) noexcept;
    bool empty() const noexcept { return !press_; }
    void clear() noexcept { press_.reset(); }

    template <class StillHeld> bool update(TimePoint now, StillHeld still_held) noexcept {
        if (!press_ || press_->released) {
            return false;
        }
        if (!still_held()) {
            // SDL can observe release before the legacy binding dispatch.
            press_->released = now;
            return false;
        }
        if (press_->hold_fired || now - press_->started < hold_delay) {
            return false;
        }
        press_->hold_fired = true;
        return true;
    }

  private:
    static constexpr auto hold_delay = std::chrono::milliseconds{400};
    struct Press {
        TimePoint started;
        std::optional<TimePoint> released{};
        bool hold_fired{};
    };
    std::optional<Press> press_;
};

}
