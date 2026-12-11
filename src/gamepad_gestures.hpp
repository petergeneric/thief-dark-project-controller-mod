#pragma once

#include "legacy_button_edges.hpp"

namespace gamepad {

class ShoulderOpening {
  public:
    bool owns(const void* wheel) const noexcept { return wheel && wheel_ == wheel; }
    bool matches(GamepadId pad) const noexcept { return pad && pad_ == pad; }

    void start(const void* wheel, GamepadId pad) noexcept {
        wheel_ = wheel;
        pad_ = pad;
        release_.clear();
    }

    void clear() noexcept { start(nullptr, 0); }
    bool released(bool held) noexcept { return release_.ready(held); }

  private:
    const void* wheel_{};
    GamepadId pad_{};
    ReleaseFallback release_;
};

class YBinding {
    using TimePoint = std::chrono::steady_clock::time_point;

  public:
    bool active() const noexcept { return !gesture_.empty(); }

    void start(GamepadId pad, TimePoint now) noexcept {
        if (pad_ != pad) {
            clear();
            pad_ = pad;
        }
        gesture_.start(now);
    }

    void clear() noexcept {
        pad_ = 0;
        gesture_.clear();
        release_.clear();
    }

    std::optional<YAction> release(GamepadId pad, TimePoint now) noexcept {
        if (!pad || pad != pad_) {
            clear();
            return std::nullopt;
        }
        pad_ = 0;
        release_.clear();
        return gesture_.release(now);
    }

    template <class Held>
    std::optional<YAction> update(GamepadId pad, bool available, TimePoint now, Held held) noexcept {
        if (!active()) {
            return std::nullopt;
        }
        if (!pad || pad != pad_ || !available) {
            clear();
            return std::nullopt;
        }
        const bool button_down = held();
        if (release_.ready(button_down)) {
            return release(pad, now);
        }
        if (gesture_.update(now, [button_down] { return button_down; })) {
            return YAction::ClearItem;
        }
        return std::nullopt;
    }

  private:
    GamepadId pad_{};
    ReleaseFallback release_;
    YGesture gesture_;
};

}
