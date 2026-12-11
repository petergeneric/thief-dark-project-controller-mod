#include "gamepad_chords.hpp"

#include <algorithm>
#include <utility>

namespace gamepad {

void GamepadChords::observe(GamepadId device) noexcept {
    if (pad_ != device) {
        pad_ = device;
        left_stick_held_ = false;
        consumed_ = 0;
        pending_.reset();
    }
}

std::optional<BindingAction> GamepadChords::take_pending(GamepadId device) noexcept {
    observe(device);
    return std::exchange(pending_, std::nullopt);
}

void YGesture::start(TimePoint now) noexcept {
    // A repeated legacy button-down keeps the original press deadline.
    if (!press_ || press_->released) {
        press_ = Press{now};
    }
}

std::optional<YAction> YGesture::release(TimePoint now) noexcept {
    const auto press = std::exchange(press_, std::nullopt);
    if (!press || press->hold_fired) {
        return std::nullopt;
    }
    const auto released = std::min(now, press->released.value_or(now));
    return released - press->started >= hold_delay ? YAction::ClearItem : YAction::ToggleWeapon;
}

}
