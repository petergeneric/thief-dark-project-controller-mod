#include "native_inventory.hpp"

#include "kex_dark_rvas.hpp"

#include <array>
#include <cstdio>
#include <limits>

namespace gamepad::native_inventory {

namespace {

constexpr std::size_t inventory_current_offset = 0x38;
constexpr std::int32_t weapon_group = 0;
constexpr std::int32_t item_group = 1;
constexpr std::int32_t already_selected = 1;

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

}

bool stock_selection_available(KexDark engine) noexcept {
    // Selection calls the stock RVA directly. Respect any existing replacement of the slot.
    const auto current_slot = engine.address(engine.rvas().inventory_vtable) + inventory_current_offset;
    if (!engine.readable(current_slot, sizeof(Address)) ||
        read<Address>(current_slot) != engine.address(engine.rvas().inventory_current)) {
        debug_log("[gamepad] The stock inventory selection slot is unavailable.");
        return false;
    }
    return true;
}

void toggle_weapon(KexDark engine, HolsteredWeapon& holstered_weapon) noexcept {
    const auto inventory = NativeInventory::from_cell(engine, engine.rvas().inventory_command_cell);
    if (!inventory) {
        return;
    }
    const auto equipped = inventory->current(weapon_group);
    if (equipped > 0) {
        holstered_weapon = {inventory->address(), equipped};
        engine.execute(CommandEngine::Dark, "clear_weapon");
        return;
    }

    const auto [owner, holstered] = holstered_weapon;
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

void commit_selection(KexDark engine, std::int32_t object) noexcept {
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

}
