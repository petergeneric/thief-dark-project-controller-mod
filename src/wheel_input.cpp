#include "wheel_input.hpp"

#include "wheel_input_native.hpp"

#include <new>

namespace gamepad {

namespace {

constexpr std::size_t binder_variable_manager_offset = 0x20;
constexpr std::size_t binder_command_callback_offset = 0x38;

std::atomic<const native_input::InputEngine*> engine_handle;
// Kex dispatches HUD and input callbacks on the game thread. During teardown,
// input callbacks forward to the game. The commit hook still suppresses stock
// selection for a wheel owned by an in-flight HUD callback.
std::atomic<std::shared_ptr<WheelInputActivation>> active_input;

std::array<Slot, 5> hook_slots(KexDark engine, WheelAddresses wheel) noexcept {
    const auto& rvas = engine.rvas();
    return {{
        Slot::for_callback(engine, rvas.wheel_vtable, 0x40, rvas.wheel_commit, native_input::commit_hook),
        Slot::for_callback(engine, rvas.wheel_vtable, 0x28, rvas.wheel_event, native_input::event_hook),
        Slot::for_callback(engine, rvas.wheel_vtable, 0x18, rvas.wheel_cycle_binding,
                           native_input::cycle_binding_hook),
        Slot::for_callback(wheel.transition_slot, wheel.stock_transition, native_input::transition_hook),
        // The dispatcher calls +0x08 after dispatching queued events.
        Slot::for_callback(engine, rvas.gameplay_input_vtable, 0x08, rvas.gamepad_update,
                           native_input::gamepad_update_hook),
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
    return Slot::for_callback(callback, engine.function(rvas.stock_binding_command),
                              native_input::binding_command_hook);
}

std::array<Slot, 2> legacy_slots(KexDark engine) noexcept {
    const auto& rvas = engine.rvas();
    return {{
        Slot::for_callback(engine, rvas.gameplay_input_vtable, 0, rvas.gameplay_event_dispatch,
                           native_input::gameplay_event_hook),
        Slot::for_callback(engine, rvas.legacy_filter, nullptr, native_input::legacy_event_filter),
    }};
}

}

namespace native_input {

const InputEngine& input_engine() noexcept {
    // Published before the first slot swap and retained for in-flight calls.
    return *engine_handle.load(std::memory_order_acquire);
}

std::shared_ptr<WheelInputActivation> published_input() noexcept {
    return active_input.load(std::memory_order_acquire);
}

std::shared_ptr<WheelInputActivation> current_input() noexcept {
    auto input = published_input();
    if (input && input->accepts_input.load(std::memory_order_acquire)) {
        return input;
    }
    return {};
}

bool still_active(const WheelInputActivation& input) noexcept {
    // Stock calls can re-enter teardown and install a new activation.
    return current_input().get() == &input;
}

}

std::unique_ptr<WheelInput> WheelInput::resolve(KexDark engine, WheelAddresses wheel) noexcept {
    if (!native_inventory::stock_selection_available(engine)) {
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
    static const native_input::InputEngine native{engine_, wheel_.stock_transition};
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

}
