#pragma once

#include "kex_dark.hpp"

namespace gamepad::native_inventory {

struct HolsteredWeapon {
    Address owner{};
    std::int32_t object{};
};

bool stock_selection_available(KexDark engine) noexcept;
void toggle_weapon(KexDark engine, HolsteredWeapon& holstered_weapon) noexcept;
void clear_selected_item(KexDark engine) noexcept;
void commit_selection(KexDark engine, std::int32_t object) noexcept;

}
