#include "wheel_input.hpp"

#include "wheel_input_native.hpp"

#include <algorithm>
#include <cmath>

namespace gamepad {

namespace {

constexpr std::size_t gamepad_records_offset = 0xe8;
constexpr std::size_t gamepad_count_offset = 0xf4;
constexpr std::size_t gamepad_record_size = 0x60;

void* active_gamepad(KexDark engine) noexcept {
    using native_input::active_controller;
    const auto platform = engine.address(engine.rvas().platform_input);
    if (read<Address>(platform) != engine.address(engine.rvas().platform_input_vtable) ||
        active_controller >= read<std::uint32_t>(platform + gamepad_count_offset)) {
        return nullptr;
    }
    const auto records = read<Address>(platform + gamepad_records_offset);
    return records ? read<void*>(records + active_controller * gamepad_record_size) : nullptr;
}

}

namespace native_input {

bool gamepad_button_down(KexDark engine, std::uint32_t controller, std::uint32_t code) noexcept {
    const auto& rvas = engine.rvas();
    const auto platform = engine.address(rvas.platform_input);
    return read<Address>(platform) == engine.address(rvas.platform_input_vtable) &&
           engine.function(rvas.platform_button_state)(reinterpret_cast<void*>(platform), controller, code);
}

GamepadId active_gamepad_id(KexDark engine, const WheelInputActivation& input) noexcept {
    // SDL assigns a fresh ID to each connection, even if it reuses a handle address.
    if (auto* pad = active_gamepad(engine); pad && input.get_gamepad_id) {
        return input.get_gamepad_id(pad);
    }
    return 0;
}

}

InputSample WheelInput::sample(const void* wheel) const noexcept {
    InputSample result{};
    std::int32_t key_count{};
    const auto* keyboard = sdl_.get_keyboard_state(&key_count);
    const auto key_down = [&](std::int32_t key) { return keyboard && key < key_count && keyboard[key]; };
    result.page_keys = {key_down(80), key_down(79)};
    result.mouse_delta = activation_->wheel.take_motion();

    // Sample the same Kex controller slot used by the legacy gestures. SDL's
    // enumeration order can differ from Kex's record order after reconnecting.
    if (auto* pad = active_gamepad(engine_)) {
        for (std::int32_t i = 0; i < 2; ++i) {
            result.sticks[static_cast<std::size_t>(i)] = {
                static_cast<float>(sdl_.get_axis(pad, i * 2)) / 32768.0f,
                static_cast<float>(sdl_.get_axis(pad, i * 2 + 1)) / 32768.0f,
            };
        }
        result.stick_clicks = {sdl_.get_button(pad, 7), sdl_.get_button(pad, 8)};
        const bool native_mode = native_wheel::uses_controller(wheel);
        const bool stick_active = std::ranges::any_of(
            result.sticks, [](Point stick) { return std::hypot(stick[0], stick[1]) >= stick_threshold; });
        result.controller = result.mouse_delta == Point{} &&
                            (native_mode || stick_active || result.stick_clicks[0] || result.stick_clicks[1]);
    }
    return result;
}

}
