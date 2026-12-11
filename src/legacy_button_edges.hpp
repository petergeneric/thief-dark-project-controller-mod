#pragma once

#include "gamepad_chords.hpp"

#include <array>
#include <optional>
#include <utility>

namespace gamepad {

inline constexpr std::uint32_t pad_right_shoulder = 10;

// Dark samples a shared joystick state and loses the controller index.
// The most recent native change identifies the controller for each button.
class LegacyButtonEdges {
  public:
    static constexpr bool tracks(std::uint32_t code) noexcept {
        return code == pad_face_right || code == pad_face_up || code == pad_left_stick ||
               code == pad_right_shoulder;
    }

    void record(GamepadButton button) noexcept {
        if (tracks(button.code)) {
            edges_[button.code] = button;
        }
    }

    std::optional<GamepadButton> take(std::uint32_t code, bool pressed) noexcept {
        if (!tracks(code)) {
            return std::nullopt;
        }
        const auto edge = std::exchange(edges_[code], std::nullopt);
        return edge && edge->pressed == pressed ? edge : std::nullopt;
    }

    void clear() noexcept { edges_ = {}; }

  private:
    std::array<std::optional<GamepadButton>, pad_right_shoulder + 1> edges_{};
};

// A physical release may not change the Dark joystick state. The legacy
// binding gets a full update to handle the release before recovery.
class ReleaseFallback {
  public:
    bool ready(bool held) noexcept {
        if (held) {
            clear();
            return false;
        }
        if (state_ == State::Held) {
            state_ = State::AwaitingLegacy;
            return false;
        }
        return std::exchange(state_, State::Released) == State::AwaitingLegacy;
    }

    void clear() noexcept { state_ = State::Held; }

  private:
    enum class State { Held, AwaitingLegacy, Released };
    State state_{State::Held};
};

}
