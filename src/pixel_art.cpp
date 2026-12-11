#include "pixel_art.hpp"

#include "ascii.hpp"

#include <algorithm>
#include <utility>

namespace gamepad {
namespace {

struct AtlasTile {
    unsigned index;
    RectEdges clip;
};

// (Generated) texture atlas positions
constexpr AtlasTile tile(Icon icon) noexcept {
    switch (icon) {
    case Icon::Sword:
        return {0, {1, 1, 63, 63}};
    case Icon::ConstantineSword:
        return {1, {1, 1, 63, 63}};
    case Icon::Blackjack:
        return {2, {6, 5, 48, 61}};
    case Icon::Water:
        return {3, {4, 4, 60, 60}};
    case Icon::FireArrow:
        return {4, {4, 1, 63, 60}};
    case Icon::EarthArrow:
        return {5, {5, 5, 59, 59}};
    case Icon::Noise:
        return {6, {5, 6, 58, 59}};
    case Icon::Compass2:
        return {7, {7, 17, 57, 49}};
    case Icon::CameraGrenade:
        return {8, {7, 8, 55, 56}};
    case Icon::InvisiblePotion:
        return {9, {8, 11, 57, 57}};
    case Icon::Flare:
        return {10, {4, 3, 61, 60}};
    case Icon::HealingPotion:
        return {11, {4, 5, 61, 62}};
    case Icon::RopeArrow:
        return {12, {5, 6, 58, 59}};
    case Icon::Broadhead:
        return {13, {5, 6, 58, 59}};
    case Icon::FlashBomb:
        return {14, {9, 9, 53, 53}};
    case Icon::GasArrow:
        return {15, {4, 1, 63, 60}};
    case Icon::Vines:
        return {16, {5, 4, 60, 59}};
    }
    std::unreachable();
}

struct IconRule {
    std::string_view model;
    std::string_view archetype;
    Icon icon;
};

// Keep rules for the same model (sorted by model name)
constexpr auto icon_rules = std::to_array<IconRule>({
    {"arrow", "RopeArrow", Icon::RopeArrow},
    {"arrow", "broadhead", Icon::Broadhead},
    {"arrowfir", {}, Icon::FireArrow},
    {"arrowgas", {}, Icon::GasArrow},
    {"arrowhw", {}, Icon::Water},
    {"arrowvin", {}, Icon::Vines},
    {"arrowwat", {}, Icon::Water},
    {"blacjack", {}, Icon::Blackjack},
    {"compass2", {}, Icon::Compass2},
    {"ertharo", {}, Icon::EarthArrow},
    {"flare01", {}, Icon::Flare},
    {"flashbom", {}, Icon::FlashBomb},
    {"invsvial", {}, Icon::InvisiblePotion},
    {"noisearr", {}, Icon::Noise},
    {"remotcam", {}, Icon::CameraGrenade},
    {"sword_train", {}, Icon::Sword},
    {"swordcon", {}, Icon::ConstantineSword},
    {"swords", {}, Icon::Sword},
    {"vile1", "HealingPotion", Icon::HealingPotion},
});
static_assert(std::ranges::is_sorted(icon_rules, ascii_case_insensitive_less, &IconRule::model));

}

UvBounds icon_bounds(Icon icon) noexcept {
    const auto [left, top, right, bottom] = tile(icon).clip;
    return {left / 64.0f, top / 64.0f, right / 64.0f, bottom / 64.0f};
}

UvBounds icon_uv(Icon icon) noexcept {
    const auto index = tile(icon).index;
    const auto column = index % 7;
    const auto row = index / 7;
    const float x = static_cast<float>(column * 72 + 4);
    const float y = static_cast<float>(row * 72 + 4);
    return {x / pixel_atlas_size[0], y / pixel_atlas_size[1], (x + 64) / pixel_atlas_size[0],
            (y + 64) / pixel_atlas_size[1]};
}

std::optional<Icon> find_icon(std::string_view model, std::span<const std::string> names) noexcept {
    const auto first =
        std::ranges::lower_bound(icon_rules, model, ascii_case_insensitive_less, &IconRule::model);
    for (auto rule = first; rule != icon_rules.end() && ascii_case_insensitive_equals(model, rule->model);
         ++rule) {
        if (rule->archetype.empty() || std::ranges::any_of(names, [&](const auto& name) {
                return ascii_case_insensitive_equals(name, rule->archetype);
            })) {
            return rule->icon;
        }
    }
    return std::nullopt;
}

}
