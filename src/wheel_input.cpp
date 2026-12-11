#include "wheel_input.hpp"

#include "gamepad_gestures.hpp"
#include "kex_dark_rvas.hpp"
#include "kex_hook.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>
#include <utility>

namespace gamepad {

struct WheelInputActivation {
    explicit WheelInputActivation(SdlInput::GetGamepadId get_gamepad_id) noexcept
        : get_gamepad_id{get_gamepad_id} {}

    std::atomic<bool> accepts_input{true};
    SdlInput::GetGamepadId get_gamepad_id;
    bool legacy_filter{};
    WheelInputState wheel;
    LegacyButtonEdges legacy_edges;
    std::optional<GamepadButton> command_button;
    GamepadChords chords;
    ShoulderOpening shoulder;
    YBinding y;
    std::pair<Address, std::int32_t> holstered_weapon{};
};

namespace {

constexpr std::uint32_t mouse_move = 6;
constexpr std::uint32_t pad_release = 8;
constexpr std::uint32_t pad_press = 9;

constexpr std::size_t inventory_current_offset = 0x38;
constexpr std::int32_t weapon_group = 0;
constexpr std::int32_t already_selected = 1;

constexpr std::int32_t item_group = 1;

// The native button callback writes into the shared joystick Dark later polls.
constexpr std::size_t gameplay_button_callback_offset = 0x20;
constexpr std::size_t joystick_buttons_offset = 0x3c;
constexpr std::uint32_t legacy_joystick_event = 0x10;
constexpr std::size_t binder_variable_manager_offset = 0x20;
constexpr std::size_t binder_command_callback_offset = 0x38;
constexpr std::uint32_t active_controller = 0;
constexpr std::size_t gamepad_records_offset = 0xe8;
constexpr std::size_t gamepad_count_offset = 0xf4;
constexpr std::size_t gamepad_record_size = 0x60;
// Stock RmlUI dispatch reads the active container from the game RmlUI object.
constexpr std::size_t rml_active_container = 0x20;
constexpr std::size_t rml_menu_count = 0x44;
// The native movement gate tests the entire word. The game sets and clears bit 0.
constexpr std::uint32_t wheel_movement_block = 1u << 31;

struct InputEngine {
    KexDark engine;
    WheelAddresses::Transition* transition;
    void* live_wheel() const noexcept { return engine.get(engine.rvas().live_wheel_address); }
};

std::atomic<const InputEngine*> engine_handle;
// Kex dispatches HUD and input callbacks on the game thread. During teardown,
// input callbacks forward to the game. The commit hook still suppresses stock
// selection for a wheel owned by an in-flight HUD callback.
std::atomic<std::shared_ptr<WheelInputActivation>> active_input;

const InputEngine& input_engine() noexcept {
    // Published before the first slot swap and retained for in-flight calls.
    return *engine_handle.load(std::memory_order_acquire);
}

std::shared_ptr<WheelInputActivation> current_input() noexcept {
    auto input = active_input.load(std::memory_order_acquire);
    if (input && input->accepts_input.load(std::memory_order_acquire)) {
        return input;
    }
    return {};
}

bool still_active(const WheelInputActivation& input) noexcept {
    // Stock calls can re-enter teardown and install a new activation.
    return current_input().get() == &input;
}

class NativeInventory {
  public:
    static std::optional<NativeInventory> from_cell(KexDark engine, DataRva<void*> cell) noexcept {
        auto* receiver = engine.get(cell);
        if (!receiver ||
            read<Address>(address_of(receiver)) != engine.address(engine.rvas().inventory_vtable)) {
            return std::nullopt;
        }
        return NativeInventory{engine, receiver};
    }

    KexDark engine() const noexcept { return engine_; }
    Address address() const noexcept { return address_of(receiver_); }
    bool is_command_receiver() const noexcept {
        return engine_.get(engine_.rvas().inventory_command_cell) == receiver_;
    }
    std::int32_t current(std::int32_t group) const noexcept {
        return call(engine_.rvas().inventory_current, group);
    }
    std::int32_t select(std::int32_t object) const noexcept {
        return call(engine_.rvas().inventory_select, object);
    }
    void clear(std::int32_t group) const noexcept { call(engine_.rvas().inventory_clear, group); }
    std::int32_t classification(std::int32_t object) const noexcept {
        return call(engine_.rvas().inventory_class, object);
    }
    void set_active_group(std::int32_t group) const noexcept {
        call(engine_.rvas().inventory_set_active_group, group);
    }

  private:
    NativeInventory(KexDark engine, void* receiver) noexcept : engine_{engine}, receiver_{receiver} {}
    std::int32_t call(FunctionRva<KexDarkRvas::InventoryMethod> method,
                      std::int32_t argument) const noexcept {
        return engine_.function(method)(receiver_, argument);
    }
    KexDark engine_;
    void* receiver_;
};

const char* binding_command_hook(const char* command, const char* value, std::int32_t flags) noexcept;
bool gameplay_event_hook(void* input, const std::uint8_t* data) noexcept;
bool legacy_event_filter(const std::uint8_t* data) noexcept;
void gamepad_update_hook(void* input) noexcept;
void recover_rb_release(const InputEngine& native, WheelInputActivation& input, GamepadId pad) noexcept;
void transition_hook(void* wheel, std::uint32_t state, std::uint32_t source) noexcept;
void cycle_binding_hook(void* wheel, std::uint32_t category, std::uint8_t held,
                        std::int32_t direction) noexcept;
bool event_hook(void* wheel, const std::uint8_t* data) noexcept;
void commit_hook(void* wheel, std::uint32_t category, std::uint32_t entry) noexcept;

std::array<Slot, 5> hook_slots(KexDark engine, WheelAddresses wheel) noexcept {
    const auto& rvas = engine.rvas();
    return {{
        Slot::for_callback(engine, rvas.wheel_vtable, 0x40, rvas.wheel_commit, commit_hook),
        Slot::for_callback(engine, rvas.wheel_vtable, 0x28, rvas.wheel_event, event_hook),
        Slot::for_callback(engine, rvas.wheel_vtable, 0x18, rvas.wheel_cycle_binding, cycle_binding_hook),
        Slot::for_callback(wheel.transition_slot, wheel.stock_transition, transition_hook),
        // The dispatcher calls +0x08 after dispatching queued events.
        Slot::for_callback(engine, rvas.gameplay_input_vtable, 0x08, rvas.gamepad_update,
                           gamepad_update_hook),
    }};
}

std::optional<Slot> binding_command_slot(KexDark engine) noexcept {
    const auto& rvas = engine.rvas();
    const auto binder = engine.get(rvas.input_binder_cell);
    if (!binder || !writable_memory(binder, binder_variable_manager_offset + sizeof(Address)) ||
        read<Address>(binder) != engine.address(rvas.input_binder_vtable)) {
        return std::nullopt;
    }
    // All binding contexts share this callback for commands routed to Dark.
    const auto manager = read<Address>(binder + binder_variable_manager_offset);
    const auto callback = manager + binder_command_callback_offset;
    if (!manager || callback % alignof(Address) || !writable_memory(callback, sizeof(Address))) {
        return std::nullopt;
    }
    return Slot::for_callback(callback, engine.function(rvas.stock_binding_command), binding_command_hook);
}

std::array<Slot, 2> legacy_slots(KexDark engine) noexcept {
    const auto& rvas = engine.rvas();
    return {{
        Slot::for_callback(engine, rvas.gameplay_input_vtable, 0, rvas.gameplay_event_dispatch,
                           gameplay_event_hook),
        Slot::for_callback(engine, rvas.legacy_filter, nullptr, legacy_event_filter),
    }};
}

bool gamepad_button_down(KexDark engine, std::uint32_t controller, std::uint32_t code) noexcept {
    const auto& rvas = engine.rvas();
    const auto platform = engine.address(rvas.platform_input);
    return read<Address>(platform) == engine.address(rvas.platform_input_vtable) &&
           engine.function(rvas.platform_button_state)(reinterpret_cast<void*>(platform), controller, code);
}

void* active_gamepad(KexDark engine) noexcept {
    const auto platform = engine.address(engine.rvas().platform_input);
    if (read<Address>(platform) != engine.address(engine.rvas().platform_input_vtable) ||
        active_controller >= read<std::uint32_t>(platform + gamepad_count_offset)) {
        return nullptr;
    }
    const auto records = read<Address>(platform + gamepad_records_offset);
    return records ? read<void*>(records + active_controller * gamepad_record_size) : nullptr;
}

GamepadId active_gamepad_id(KexDark engine, const WheelInputActivation& input) noexcept {
    // SDL assigns a fresh ID to each connection, even if it reuses a handle address.
    if (auto* pad = active_gamepad(engine); pad && input.get_gamepad_id) {
        return input.get_gamepad_id(pad);
    }
    return 0;
}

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

std::optional<GamepadButton> legacy_button(KexDark engine, const WheelInputActivation& input) noexcept {
    // Attribute a command only while Dark's legacy region handler is active.
    if (input.command_button && engine.get(engine.rvas().legacy_dispatch_depth) &&
        input.command_button->device == active_gamepad_id(engine, input)) {
        return input.command_button;
    }
    return std::nullopt;
}

void toggle_weapon(KexDark engine, WheelInputActivation& input) noexcept {
    const auto inventory = NativeInventory::from_cell(engine, engine.rvas().inventory_command_cell);
    if (!inventory) {
        return;
    }
    const auto equipped = inventory->current(weapon_group);
    if (equipped > 0) {
        input.holstered_weapon = {inventory->address(), equipped};
        engine.execute(CommandEngine::Dark, "clear_weapon");
        return;
    }

    const auto [owner, holstered] = input.holstered_weapon;
    if (owner == inventory->address() && holstered > 0) {
        const auto classification = inventory->classification(holstered);
        if ((classification == 2 || classification == 3) && inventory->select(holstered) >= 0) {
            if (engine.get(engine.rvas().item_use_start) == -1) {
                inventory->set_active_group(weapon_group);
            }
            return;
        }
    }
    engine.function(engine.rvas().weapon_cycle)(1);
}

void clear_selected_item(KexDark engine) noexcept {
    const auto inventory = NativeInventory::from_cell(engine, engine.rvas().inventory_command_cell);
    if (!inventory) {
        return;
    }
    const auto item = inventory->current(item_group);
    if (!item || inventory->classification(item) != 1) {
        return;
    }
    if (engine.get(engine.rvas().item_timeout)) {
        // With a timeout, the native command expires the display. Clear the
        // selection first and let the command finish any item use.
        inventory->clear(item_group);
        if (!inventory->is_command_receiver() || inventory->current(item_group) != 0) {
            return;
        }
    }
    engine.execute(CommandEngine::Dark, "clear_item");
}

void apply_y_action(KexDark engine, WheelInputActivation& input, std::optional<YAction> action) noexcept {
    if (action == YAction::ToggleWeapon) {
        toggle_weapon(engine, input);
    } else if (action == YAction::ClearItem) {
        clear_selected_item(engine);
    }
}

Address joystick(KexDark engine) noexcept {
    const auto object = engine.get(engine.rvas().joystick_cell);
    return object && read<Address>(object) == engine.address(engine.rvas().joystick_vtable) ? object : 0;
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
        // Menus and the native wheel may consume a button before it reaches
        // Dark's joystick. Only hand off a change the stock callback made.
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

bool is_clear_weapon(const char* command) noexcept {
    constexpr char whitespace[] = " \t\n\r\f\v";
    constexpr char clear_weapon[] = "clear_weapon";
    constexpr auto length = sizeof(clear_weapon) - 1;
    command += std::strspn(command, whitespace);
    return std::strcspn(command, whitespace) == length && _strnicmp(command, clear_weapon, length) == 0;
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

void refresh_timed_out_item(const NativeInventory& inventory, std::int32_t object) noexcept {
    const auto engine = inventory.engine();
    const auto deadline = engine.get(engine.rvas().item_deadline);
    if (deadline < std::numeric_limits<std::uint32_t>::max() && engine.get(engine.rvas().item_timeout) &&
        engine.get(engine.rvas().sim_time) > deadline && inventory.is_command_receiver() &&
        inventory.current(item_group) == object) {
        // Zero direction refreshes the selection through the stock timeout path.
        engine.function(engine.rvas().item_cycle)(0);
    }
}

enum class CloseAction { Ignore, Cancel, Commit };

void finish_owned_close(KexDark engine, WheelInputState& input, void* wheel, CloseAction action) noexcept {
    if (action == CloseAction::Ignore || !input.owns(wheel)) {
        return;
    }
    const auto object = input.take_selection();
    input.set_owner(nullptr);
    if (action != CloseAction::Commit || object <= 0) {
        return;
    }
    if (const auto inventory = NativeInventory::from_cell(engine, engine.rvas().inventory_cell)) {
        const auto result = inventory->select(object);
        if (result == already_selected) {
            refresh_timed_out_item(*inventory, object);
        }
        if (result >= 0) {
            std::array<char, 80> message{};
            std::snprintf(message.data(), message.size(), "[gamepad] Wheel committed object %d.", object);
            debug_log(message.data());
        }
    }
}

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
        finish_owned_close(native.engine, input.wheel, wheel, close_action);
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
        if (!owned_close || is_open) {
            return CloseAction::Ignore;
        }
        const auto released =
            std::ranges::any_of(native.engine.rvas().wheel_binding_return_sites,
                                [&](Rva site) { return caller == native.engine.address(site); });
        return released ? CloseAction::Commit : CloseAction::Cancel;
    });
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
        if (!owned_open) {
            return CloseAction::Ignore;
        }
        return held == 0 ? CloseAction::Commit : CloseAction::Cancel;
    });
}

void discard_rb_selection(WheelInputState& input, void* wheel) noexcept {
    // Suppress native commit even if the stock HUD drew this RB opening.
    input.set_owner(wheel);
    input.set_selection(wheel, std::nullopt);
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
                    category == static_cast<std::uint32_t>(weapon_group) && direction == 1;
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
        cycle_wheel(native, input, wheel, weapon_group, 0, 1, true);
        return;
    }
    if (input.shoulder.released(gamepad_button_down(native.engine, active_controller, pad_right_shoulder))) {
        cycle_wheel(native, input, wheel, weapon_group, 0, 1, true);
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
    const auto activation = active_input.load(std::memory_order_acquire);
    if (!activation || !activation->wheel.owns(wheel)) {
        const auto engine = input_engine().engine;
        engine.function(engine.rvas().wheel_commit)(wheel, category, entry);
    }
}

}

std::unique_ptr<WheelInput> WheelInput::resolve(KexDark engine, WheelAddresses wheel) noexcept {
    // Selection calls the stock RVA directly. Respect any existing replacement of the slot.
    const auto current_slot = engine.address(engine.rvas().inventory_vtable) + inventory_current_offset;
    if (!engine.readable(current_slot, sizeof(Address)) ||
        read<Address>(current_slot) != engine.address(engine.rvas().inventory_current)) {
        debug_log("[gamepad] The stock inventory selection slot is unavailable.");
        return nullptr;
    }
    // SDL belongs to the game. Borrow the handles and its live keyboard state.
    if (const auto sdl = SdlInput::bind(GetModuleHandleW(L"SDL3.dll"))) {
        return std::unique_ptr<WheelInput>{new (std::nothrow) WheelInput{engine, wheel, *sdl}};
    }
    return nullptr;
}

WheelInput::~WheelInput() {
    if (required_slots_ && !uninstall_hooks()) {
        debug_log("[gamepad] Could not restore every input slot. Forwarding to the game.");
    }
}

bool WheelInput::install_hooks() noexcept {
    if (required_slots_) {
        return false;
    }
    const auto slots = hook_slots(engine_, wheel_);
    if (!Slot::mapped_in(engine_, slots)) {
        return false;
    }
    try {
        activation_ = std::make_shared<WheelInputActivation>(sdl_.get_gamepad_id);
    } catch (...) {
        return false;
    }
    // The executable image and its stock targets live for the process. An
    // already dispatched callback can forward after this install is torn down.
    static const InputEngine native{engine_, wheel_.stock_transition};
    engine_handle.store(&native, std::memory_order_release);
    required_slots_ = slots;
    if (!Slot::install_all(*required_slots_)) {
        return false;
    }
    const auto optional_slots = legacy_slots(engine_);
    if (sdl_.get_gamepad_id && Slot::mapped_in(engine_, optional_slots)) {
        legacy_slots_ = optional_slots;
    }
    const bool filter = legacy_slots_ && Slot::install_all(*legacy_slots_);
    activation_->legacy_filter = filter;
    if (!filter) {
        debug_log("[gamepad] Controller binding filter unavailable. Using stock RB timing.");
    }
    if (filter) {
        binding_command_slot_ = binding_command_slot(engine_);
    }
    if (!binding_command_slot_ || !binding_command_slot_->install()) {
        binding_command_slot_.reset();
        debug_log("[gamepad] Weapon toggle unavailable. Using stock holster.");
    }
    return true;
}

void WheelInput::activate_hooks() noexcept {
    active_input.store(activation_, std::memory_order_release);
}

void WheelInput::stop_accepting_input() noexcept {
    activation_->accepts_input.store(false, std::memory_order_release);
}

bool WheelInput::uninstall_hooks() noexcept {
    if (!required_slots_) {
        return true;
    }
    auto published = activation_;
    active_input.compare_exchange_strong(published, {}, std::memory_order_acq_rel);
    bool binding_restored = true;
    if (binding_command_slot_) {
        // The callback belongs to the live binder. A retired binder's storage
        // may already have been freed by the game.
        const auto live = binding_command_slot(engine_);
        if (live && live->address() == binding_command_slot_->address()) {
            binding_restored = live->restore() != Restore::Failed;
        }
        if (binding_restored) {
            binding_command_slot_.reset();
        }
    }
    const auto filter_restored = !legacy_slots_ || Slot::restore_all(*legacy_slots_);
    if (filter_restored) {
        legacy_slots_.reset();
    }
    const auto required_restored = Slot::restore_all(*required_slots_);
    if (binding_restored && filter_restored && required_restored) {
        required_slots_.reset();
        return true;
    }
    return false;
}

WheelSessionId WheelInput::session_id(const void* wheel) const noexcept {
    return activation_->wheel.session_id(wheel);
}

void WheelInput::set_owned_wheel(void* wheel) const noexcept {
    activation_->wheel.set_owner(wheel);
}

void WheelInput::set_pending_selection(void* wheel, std::optional<std::int32_t> object) const noexcept {
    activation_->wheel.set_selection(wheel, object);
}

bool WheelInput::immediate_opening(const void* wheel) const noexcept {
    return activation_->shoulder.owns(wheel) || engine_.get(engine_.rvas().cycle_mode);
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
