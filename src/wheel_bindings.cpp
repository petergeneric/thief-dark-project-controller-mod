#include "wheel_input_native.hpp"

#include <algorithm>
#include <limits>

namespace gamepad::native_input {

namespace {

constexpr std::uint32_t mouse_move = 6;
constexpr std::uint32_t weapon_category = 0;

template <class UpdateBinding>
void reconcile_transition(const InputEngine& native, WheelInputActivation& input, void* wheel, bool was_open,
                          UpdateBinding update_binding) noexcept {
    if (!still_active(input)) {
        return;
    }
    const auto is_open = native_wheel::is_open(wheel);
    const auto close_action = update_binding(is_open);
    if (!was_open && is_open) {
        input.wheel.note_opening(wheel, native.live_wheel());
    } else if (was_open && !is_open) {
        if (const auto object = input.wheel.close_selection(wheel, close_action)) {
            native_inventory::commit_selection(native.engine, *object);
        }
    }
}

void cycle_wheel(const InputEngine& native, WheelInputActivation& input, void* wheel, std::uint32_t category,
                 std::uint8_t held, std::int32_t direction, bool rb) noexcept {
    const auto engine = native.engine;
    const auto stock = engine.function(engine.rvas().wheel_cycle_binding);
    const auto open = native_wheel::is_open(wheel);
    if (!open) {
        input.shoulder.clear();
    }
    if (input.shoulder.owns(wheel) && !(rb && held == 0)) {
        return;
    }

    const bool owned_open = open && input.wheel.owns(wheel);
    const auto opening_pad = rb && !open ? active_gamepad_id(engine, input) : 0;
    if (rb) {
        // The RB binding shares the command with D-pad Up.
        engine.set(engine.rvas().cycle_mode, std::uint8_t{0});
    } else if (owned_open && engine.get(engine.rvas().cycle_mode)) {
        return;
    }
    stock(wheel, category, held, direction);
    reconcile_transition(native, input, wheel, open, [&](bool is_open) {
        if (!is_open) {
            input.shoulder.clear();
        } else if (rb && !open) {
            input.shoulder.start(wheel, opening_pad);
        }
        return wheel_close_action(owned_open, is_open, [held] { return held == 0; });
    });
}

void discard_rb_selection(WheelInputState& input, void* wheel) noexcept {
    // Suppress native commit even if the stock HUD drew this RB opening.
    input.set_owner(wheel);
    input.set_selection(wheel, std::nullopt);
}

}

// The stock thunk has three arguments. GCC reads its caller directly on x64.
[[gnu::noinline]] void transition_hook(void* wheel, std::uint32_t state, std::uint32_t source) noexcept {
    const auto caller = address_of(__builtin_extract_return_addr(__builtin_return_address(0)));
    const auto& native = input_engine();
    const auto stock = native.transition;
    const auto activation = current_input();
    if (!activation) {
        stock(wheel, state, source);
        return;
    }
    const auto open = native_wheel::is_open(wheel);
    const bool owned_close = state == wheel_closed && open && activation->wheel.owns(wheel);
    if (state == wheel_closed || !open) {
        activation->shoulder.clear();
    }
    stock(wheel, state, source);
    reconcile_transition(native, *activation, wheel, open, [&](bool is_open) {
        return wheel_close_action(owned_close, is_open, [&] {
            return std::ranges::any_of(native.engine.rvas().wheel_binding_return_sites,
                                       [&](Rva site) { return caller == native.engine.address(site); });
        });
    });
}

void cycle_binding_hook(void* wheel, std::uint32_t category, std::uint8_t held,
                        std::int32_t direction) noexcept {
    const auto& native = input_engine();
    const auto activation = current_input();
    if (!activation) {
        const auto stock = native.engine.function(native.engine.rvas().wheel_cycle_binding);
        stock(wheel, category, held, direction);
        return;
    }
    const auto button = legacy_button(native.engine, *activation);
    const bool rb = button && button->code == pad_right_shoulder && button->pressed == (held != 0) &&
                    category == weapon_category && direction == 1;
    if (rb && held == 0 && activation->shoulder.owns(wheel) &&
        !activation->shoulder.matches(button->device)) {
        discard_rb_selection(activation->wheel, wheel);
    }
    cycle_wheel(native, *activation, wheel, category, held, direction, rb);
}

void recover_rb_release(const InputEngine& native, WheelInputActivation& input, GamepadId pad) noexcept {
    auto* wheel = native.live_wheel();
    if (!input.shoulder.owns(wheel) || !native_wheel::is_open(wheel)) {
        input.shoulder.clear();
        return;
    }
    if (!input.shoulder.matches(pad)) {
        discard_rb_selection(input.wheel, wheel);
        cycle_wheel(native, input, wheel, weapon_category, 0, 1, true);
        return;
    }
    if (input.shoulder.released(gamepad_button_down(native.engine, active_controller, pad_right_shoulder))) {
        cycle_wheel(native, input, wheel, weapon_category, 0, 1, true);
    }
}

bool event_hook(void* wheel, const std::uint8_t* data) noexcept {
    const auto engine = input_engine().engine;
    const auto stock = engine.function(engine.rvas().wheel_event);
    const auto activation = current_input();
    if (!activation) {
        return stock(wheel, data);
    }
    const auto owned = activation->wheel.owns(wheel);
    const auto address = address_of(data);
    const auto kind = data ? read<std::uint32_t>(address) : std::numeric_limits<std::uint32_t>::max();
    if (kind == pad_release &&
        (owned || (activation->shoulder.owns(wheel) && native_wheel::is_open(wheel)))) {
        return false;
    }
    const auto handled = stock(wheel, data);
    if (still_active(*activation) && owned && kind == mouse_move) {
        // Kex has drained SDL and given the signed relative deltas to this callback.
        activation->wheel.add_motion(read<std::int32_t>(address + 8), read<std::int32_t>(address + 12));
        return true;
    }
    return handled;
}

void commit_hook(void* wheel, std::uint32_t category, std::uint32_t entry) noexcept {
    const auto activation = published_input();
    if (!activation || !activation->wheel.owns(wheel)) {
        const auto engine = input_engine().engine;
        engine.function(engine.rvas().wheel_commit)(wheel, category, entry);
    }
}

}
