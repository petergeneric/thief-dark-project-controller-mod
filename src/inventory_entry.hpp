#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace gamepad {

enum class Icon;

enum class WeaponSlot {
    Blackjack,
    Sword,
    EarthArrow,
    WaterArrow,
    Broadhead,
    FireArrow,
    Noisemaker,
    RopeArrow,
    GasArrow,
    Count
};

inline constexpr auto weapon_slots = static_cast<std::size_t>(WeaponSlot::Count);

struct WeaponClass {
    std::optional<WeaponSlot> slot;
    bool preferred{};

    bool operator==(const WeaponClass&) const = default;
};

enum class InventoryKind { Weapon, Item, Loot, Carried };

struct InventoryEntry {
    std::int32_t object_id{};
    std::string name;
    std::optional<std::int32_t> stack_count;
    std::optional<Icon> pixel_art;
    InventoryKind kind{InventoryKind::Carried};
    WeaponClass weapon;
    bool compass{};
};

}
