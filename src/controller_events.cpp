#include "wheel_input_native.hpp"

#include <chrono>
#include <cstring>

namespace gamepad::native_input {

namespace {

constexpr std::uint32_t pad_press = 9;

// The native button callback writes into the shared joystick Dark later polls.
constexpr std::size_t gameplay_button_callback_offset = 0x20;
constexpr std::size_t joystick_buttons_offset = 0x3c;
constexpr std::uint32_t legacy_joystick_event = 0x10;
// Stock RmlUI dispatch reads the active container from the game RmlUI object.
constexpr std::size_t rml_active_container = 0x20;
constexpr std::size_t rml_menu_count = 0x44;
// The native movement gate tests the entire word. The game sets and clears bit 0.
constexpr std::uint32_t wheel_movement_block = 1u << 31;

bool gameplay_available(const InputEngine& native) noexcept {
    const auto* wheel = native.live_wheel();
    const auto rml = native.engine.address(native.engine.rvas().rml_game);
    if (!wheel || native_wheel::is_open(wheel) ||
        read<Address>(rml) != native.engine.address(native.engine.rvas().rml_game_vtable)) {
        return false;
    }
    const auto container = read<Address>(rml + rml_active_container);
    return container && read<std::uint32_t>(container + rml_menu_count) == 0;
}

void apply_y_action(KexDark engine, WheelInputActivation& input, std::optional<YAction> action) noexcept {
    if (action == YAction::ToggleWeapon) {
        native_inventory::toggle_weapon(engine, input.holstered_weapon);
    } else if (action == YAction::ClearItem) {
        native_inventory::clear_selected_item(engine);
    }
}

Address joystick(KexDark engine) noexcept {
    const auto object = engine.get(engine.rvas().joystick_cell);
    return object && read<Address>(object) == engine.address(engine.rvas().joystick_vtable) ? object : 0;
}

bool is_clear_weapon(const char* command) noexcept {
    constexpr char whitespace[] = " \t\n\r\f\v";
    constexpr char clear_weapon[] = "clear_weapon";
    constexpr auto length = sizeof(clear_weapon) - 1;
    command += std::strspn(command, whitespace);
    return std::strcspn(command, whitespace) == length && _strnicmp(command, clear_weapon, length) == 0;
}

class MovementBlock {
  public:
    explicit MovementBlock(Address address) noexcept
        : flags_{reinterpret_cast<volatile LONG*>(address)},
          restore_{
              (static_cast<unsigned long>(InterlockedOr(flags_, static_cast<LONG>(wheel_movement_block))) &
               wheel_movement_block) == 0} {}
    ~MovementBlock() {
        if (restore_) {
            InterlockedAnd(flags_, static_cast<LONG>(~wheel_movement_block));
        }
    }
    MovementBlock(const MovementBlock&) = delete;
    MovementBlock& operator=(const MovementBlock&) = delete;

  private:
    volatile LONG* flags_;
    bool restore_;
};

}

std::optional<GamepadButton> legacy_button(KexDark engine, const WheelInputActivation& input) noexcept {
    // Attribute a command only while Dark's legacy region handler is active.
    if (input.command_button && engine.get(engine.rvas().legacy_dispatch_depth) &&
        input.command_button->device == active_gamepad_id(engine, input)) {
        return input.command_button;
    }
    return std::nullopt;
}

bool gameplay_event_hook(void* input, const std::uint8_t* data) noexcept {
    const auto engine = input_engine().engine;
    const auto stock = engine.function(engine.rvas().gameplay_event_dispatch);
    const auto activation = current_input();
    if (!activation || !activation->legacy_filter || !input || !data) {
        return stock(input, data);
    }

    const auto event = address_of(data);
    const auto kind = read<std::uint32_t>(event);
    if (kind != pad_press && kind != pad_release) {
        return stock(input, data);
    }
    GamepadButton button{read<std::uint32_t>(event + 4), read<std::uint32_t>(event + 8), kind == pad_press};
    if (!LegacyButtonEdges::tracks(button.code) ||
        read<Address>(address_of(input) + gameplay_button_callback_offset) !=
            engine.address(engine.rvas().joystick_button_dispatch)) {
        return stock(input, data);
    }
    const auto before = joystick(engine);
    if (!before ||
        (read<std::uint8_t>(before + joystick_buttons_offset + button.code) != 0) == button.pressed) {
        return stock(input, data);
    }

    if (button.controller == active_controller) {
        button.device = active_gamepad_id(engine, *activation);
    }

    const auto handled = stock(input, data);
    if (still_active(*activation)) {
        const auto after = joystick(engine);
        if (after == before &&
            (read<std::uint8_t>(after + joystick_buttons_offset + button.code) != 0) == button.pressed) {
            activation->legacy_edges.record(button);
        }
    }
    return handled;
}

bool legacy_event_filter(const std::uint8_t* data) noexcept {
    const auto activation = current_input();
    if (!activation || !activation->legacy_filter) {
        return false;
    }
    activation->command_button.reset();
    const auto address = address_of(data);
    if (!data || read<std::uint32_t>(address + 4) != legacy_joystick_event) {
        return false;
    }
    const auto edge = read<std::uint32_t>(address + 8);
    if (edge != 1 && edge != 3) {
        return false;
    }
    const auto& native = input_engine();
    const auto engine = native.engine;
    if (engine.get(engine.rvas().legacy_dispatch_depth)) {
        return false;
    }
    const auto attributed = activation->legacy_edges.take(read<std::uint8_t>(address + 0x0c), edge == 3);
    if (!attributed || attributed->controller != active_controller) {
        return false;
    }
    const auto button = *attributed;
    const auto pad = active_gamepad_id(engine, *activation);
    if (!pad || button.device != pad) {
        return false;
    }
    const bool available = gameplay_available(native);
    const auto action = activation->chords.route(button, pad, available, [&] {
        return gamepad_button_down(engine, active_controller, pad_left_stick);
    });
    if (action != BindingAction::Forward) {
        return true;
    }
    activation->command_button = button;
    if (button.code == pad_face_up && !button.pressed) {
        const auto action = activation->y.release(pad, std::chrono::steady_clock::now());
        if (available) {
            apply_y_action(engine, *activation, action);
        }
    }
    return false;
}

const char* binding_command_hook(const char* command, const char* value, std::int32_t flags) noexcept {
    const auto& native = input_engine();
    const auto stock = native.engine.function(native.engine.rvas().stock_binding_command);
    const auto activation = current_input();
    if (!activation) {
        return stock(command, value, flags);
    }
    const auto button = legacy_button(native.engine, *activation);
    if (!button || !button->pressed || button->code != pad_face_up || !command || !is_clear_weapon(command) ||
        !gameplay_available(native)) {
        return stock(command, value, flags);
    }
    activation->command_button.reset();
    activation->y.start(button->device, std::chrono::steady_clock::now());
    return nullptr;
}

void gamepad_update_hook(void* input) noexcept {
    const auto& native = input_engine();
    const auto engine = native.engine;
    const auto stock = engine.function(engine.rvas().gamepad_update);
    const auto activation = current_input();
    if (!activation) {
        stock(input);
        return;
    }
    const auto* wheel = native.live_wheel();
    if (activation->wheel.owns(wheel) && native_wheel::is_open(wheel)) {
        const MovementBlock block{engine.address(engine.rvas().gamepad_movement_flags)};
        stock(input);
    } else {
        stock(input);
    }

    if (!still_active(*activation) || !activation->legacy_filter) {
        return;
    }
    recover_rb_release(native, *activation, active_gamepad_id(engine, *activation));
    if (still_active(*activation) && activation->y.active()) {
        const auto pad = active_gamepad_id(engine, *activation);
        const auto action =
            activation->y.update(pad, gameplay_available(native), std::chrono::steady_clock::now(),
                                 [&] { return gamepad_button_down(engine, active_controller, pad_face_up); });
        apply_y_action(engine, *activation, action);
    }
    // Quickload can replace the mission. Wait for the legacy dispatcher to unwind.
    if (still_active(*activation)) {
        const auto command = activation->chords.take_pending(active_gamepad_id(engine, *activation));
        if (command && gameplay_available(native)) {
            if (*command == BindingAction::Save) {
                engine.execute(CommandEngine::Dark, "quick_save");
            } else {
                activation->y.clear();
                engine.execute(CommandEngine::Dark, "quick_load");
            }
        }
    }
}

}
