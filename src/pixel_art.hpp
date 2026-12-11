#pragma once

#include "geometry.hpp"

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace gamepad {

enum class Icon {
    Sword,
    ConstantineSword,
    Blackjack,
    Water,
    FireArrow,
    EarthArrow,
    Noise,
    Compass2,
    CameraGrenade,
    InvisiblePotion,
    Flare,
    HealingPotion,
    RopeArrow,
    Broadhead,
    FlashBomb,
    GasArrow,
    Vines
};

inline constexpr Size pixel_atlas_size{512, 256};

UvBounds icon_bounds(Icon icon) noexcept;
UvBounds icon_uv(Icon icon) noexcept;
std::optional<Icon> find_icon(std::string_view model, std::span<const std::string> names) noexcept;

}
