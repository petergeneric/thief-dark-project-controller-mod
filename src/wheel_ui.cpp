#include "wheel_ui.hpp"

#include "pixel_art.hpp"
#include "wheel.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace gamepad {
namespace {

constexpr float captured_preview_scale = 1.5f;
constexpr float loot_text_scale = 0.85f;
constexpr float intro_duration = 0.10f;
constexpr auto overlay_capacity = weapon_slots + item_page_size + 2;
Icon placeholder_icon(WeaponSlot slot) noexcept {
    switch (slot) {
    case WeaponSlot::Blackjack:
        return Icon::Blackjack;
    case WeaponSlot::Sword:
        return Icon::Sword;
    case WeaponSlot::EarthArrow:
        return Icon::EarthArrow;
    case WeaponSlot::WaterArrow:
        return Icon::Water;
    case WeaponSlot::Broadhead:
        return Icon::Broadhead;
    case WeaponSlot::FireArrow:
        return Icon::FireArrow;
    case WeaponSlot::Noisemaker:
        return Icon::Noise;
    case WeaponSlot::RopeArrow:
        return Icon::RopeArrow;
    case WeaponSlot::GasArrow:
        return Icon::GasArrow;
    case WeaponSlot::Count:
        break;
    }
    std::unreachable();
}

struct OverlayIcon {
    TexturedQuad quad;
    std::optional<preview::Image> captured;
    bool dimmed;
};

struct FallbackName {
    const InventoryEntry* entry;
    Point point;
    bool active;
};

constexpr float label_scale(InventoryKind kind) noexcept {
    return kind == InventoryKind::Loot ? loot_text_scale : 1.0f;
}

ScreenRect preview_square(Point point, float size) noexcept {
    const auto [x, y] = point;
    const auto half = size / 2;
    const auto left = std::round(x - half);
    const auto top = std::round(y - half);
    return {left, top, std::round(x + half) - left, std::round(y + half) - top};
}

std::uint8_t alpha(std::uint8_t opacity, float fade) noexcept {
    return static_cast<std::uint8_t>(opacity * fade);
}

std::uint32_t colour(Rgb rgb, float fade) noexcept {
    return std::uint32_t{rgb[0]} | (std::uint32_t{rgb[1]} << 8) | (std::uint32_t{rgb[2]} << 16) |
           (std::uint32_t{alpha(255, fade)} << 24);
}

const InventoryEntry* entry_at(const WheelView& view, WheelSlot position) noexcept {
    const auto [wheel, slot] = position;
    const auto entries = view.wheels[wheel];
    if (slot < entries.size()) {
        const auto& entry = entries[slot];
        return entry ? &*entry : nullptr;
    }
    return nullptr;
}

bool has_pixel_art(const WheelView& view) noexcept {
    return view.weapon_placeholders || std::ranges::any_of(wheel_order, [&](Wheel wheel) {
               return std::ranges::any_of(view.wheels[wheel],
                                          [](const WheelEntry& entry) { return entry && entry->pixel_art; });
           });
}

void draw_page_labels(HudCanvas& canvas, void* native, const WheelGeometry& geometry, const WheelView& view,
                      float line_gap, float intro) noexcept {
    for (const auto wheel : wheel_order) {
        const auto [page, total] = view.pages[wheel];
        if (total <= 1) {
            continue;
        }
        const auto [cx, cy] = geometry.centre(wheel);
        const auto fade = wheel == view.active_wheel ? intro : intro * 0.55f;
        const auto hint = view.cursor ? "Right Arrow" : (wheel == Wheel::Weapons ? "LS" : "RS");
        std::array<char, 96> text{};
        std::snprintf(text.data(), text.size(), "%zu/%zu. (%s) for next", page + 1, total, hint);
        canvas.wheel_text(native, text.data(), {cx, cy - geometry.base_radius() - line_gap - 4}, false,
                          colour({0xe0, 0xe0, 0xe0}, fade));
    }
}

void draw_selected(HudCanvas& canvas, void* native, Point centre, const InventoryEntry& entry,
                   const std::optional<OverlayIcon>& hub, float base_radius, float line_gap,
                   float intro) noexcept {
    const auto [cx, cy] = centre;
    const auto count = entry.stack_count.value_or(0);
    auto text_y = cy + base_radius * 0.26f - line_gap / 2;
    if (count > 1) {
        text_y -= line_gap / 2;
    }
    if (hub) {
        text_y = std::max(text_y, hub->quad.bottom() + 2);
    }
    const auto scale = label_scale(entry.kind);
    canvas.wheel_text(native, entry.name.c_str(), {cx, text_y}, true, colour({0xff, 0xcc, 0x00}, intro),
                      scale);
    if (count > 1) {
        std::array<char, 20> text{};
        std::snprintf(text.data(), text.size(), "(%d)", count);
        canvas.wheel_text(native, text.data(), {cx, text_y + line_gap}, false,
                          colour({0xb0, 0xb0, 0xb0}, intro), scale);
    }
}

}

void draw_wheels(HudCanvas& canvas, Effects& effects, void* native, const WheelGeometry& geometry,
                 const WheelView& view, LogSink log) noexcept {
    const auto elapsed = std::chrono::duration<float>(view.elapsed).count();
    const auto intro = std::clamp(elapsed / intro_duration, 0.0f, 1.0f);
    if (view.slot_counts == SlotCounts{}) {
        return;
    }
    const auto base_radius = geometry.base_radius();
    const auto line_gap = std::max(base_radius * 0.10f, 10.0f);
    const auto icon_opacity = alpha(255, intro);
    const WheelPair rings{geometry.ring(Wheel::Weapons, view.slot_counts.weapons),
                          geometry.ring(Wheel::Items, view.slot_counts.items)};
    const auto* selected = view.selection ? entry_at(view, *view.selection) : nullptr;

    // The native pass draws early. Captured models and pixel art go over the effects.
    PreviewMasks masks;
    const auto frame = effects.frame(elapsed, icon_opacity, has_pixel_art(view), log);
    const auto* atlas = frame.pixel_icons;
    std::inplace_vector<OverlayIcon, overlay_capacity> icons;
    std::inplace_vector<TexturedQuad, weapon_slots> placeholder_quads;
    std::inplace_vector<FallbackName, weapon_slots + item_page_size> fallback_names;
    std::optional<OverlayIcon> hub;
    std::optional<OverlayIcon> selected_icon;
    std::int32_t key = 1;
    for (const auto wheel : wheel_order) {
        if (!rings[wheel]) {
            continue;
        }
        const auto& ring = *rings[wheel];
        const auto size = ring.icon_size();
        const bool active = wheel == view.active_wheel;
        for (std::size_t slot = 0; slot < view.slot_counts[wheel]; ++slot) {
            const auto point = ring.point(static_cast<float>(slot));
            const auto rect = preview_square(point, size);
            const auto* entry = entry_at(view, {wheel, slot});
            if (!entry) {
                if (wheel == Wheel::Weapons && view.weapon_placeholders && atlas && slot < weapon_slots) {
                    placeholder_quads.try_push_back(
                        {rect, icon_uv(placeholder_icon(static_cast<WeaponSlot>(slot)))});
                }
                continue;
            }

            const auto entry_key = key++;
            const auto art = atlas ? entry->pixel_art : std::nullopt;
            OverlayIcon icon{{rect, {}}, std::nullopt, !active};
            if (art) {
                icon.quad.uv = icon_uv(*art);
            } else {
                auto visual = canvas.wheel_preview(entry->object_id, entry_key, rect, !active);
                if (auto* captured = std::get_if<CapturedPreview>(&visual)) {
                    icon.quad = captured->quad.scaled(captured_preview_scale);
                    icon.captured = std::move(captured->image);
                } else if (std::get<preview::NativePreview>(visual) == preview::NativePreview::Drawable) {
                    masks.add(rect);
                    continue;
                } else {
                    fallback_names.try_push_back({entry, point, active});
                    continue;
                }
            }
            if (entry == selected) {
                auto centre = geometry.centre(wheel);
                hub = icon;
                if (art) {
                    hub->quad = icon.quad.cropped(icon_bounds(*art)).centred_at(centre);
                } else {
                    centre[1] -= base_radius * 0.10f;
                    hub->quad = icon.quad.centred_at(centre);
                }
                selected_icon = std::move(icon);
            } else {
                icons.try_push_back(std::move(icon));
            }
        }
    }

    frame.vignette(canvas, intro);
    std::array<std::optional<Point>, 2> smoke_centres;
    for (const auto wheel : wheel_order) {
        if (rings[wheel]) {
            smoke_centres[std::to_underlying(wheel)] = geometry.centre(wheel);
        }
    }
    frame.smoke(canvas, smoke_centres, base_radius, masks);

    for (const auto wheel : wheel_order) {
        if (!rings[wheel]) {
            continue;
        }
        const auto& ring = *rings[wheel];
        const auto slots = view.slot_counts[wheel];
        const auto glow = ring.icon_size() * 1.1f;
        if (wheel == view.active_wheel) {
            for (std::size_t slot = 0; slot < slots; ++slot) {
                const auto position = static_cast<float>(slot);
                frame.glow(canvas, ring.point(position), glow, {0x80, 0x80, 0x60, alpha(0x30, intro)}, masks);
                if (slots >= 2 && slots < 12) {
                    frame.glow(canvas, ring.point(position + 0.5f), glow,
                               {0x80, 0x80, 0x60, alpha(0x18, intro)}, masks);
                }
            }
        }
        if (selected && view.selection->wheel == wheel) {
            const auto point = ring.point(static_cast<float>(view.selection->slot));
            frame.glow(canvas, point, glow * 0.85f, {0x40, 0x90, 0xc0, alpha(0xa0, intro)}, masks);
        }
    }

    if (selected_icon) {
        icons.try_push_back(std::move(*selected_icon));
    }
    if (hub) {
        icons.try_push_back(*hub);
    }
    for (const auto& icon : icons) {
        if (icon.captured) {
            canvas.draw_wheel_preview(*icon.captured, icon.quad, icon_opacity);
        }
    }
    if (atlas) {
        canvas.draw_texture(*atlas, placeholder_quads, {255, 255, 255, alpha(13, intro)});
        for (const bool dimmed : {true, false}) {
            const auto brightness = static_cast<std::uint8_t>(dimmed ? 140 : 255);
            canvas.draw_texture(
                *atlas, {brightness, brightness, brightness}, [&](HudCanvas::AppendQuad append) noexcept {
                    for (const auto& icon : icons) {
                        if (!icon.captured && icon.dimmed == dimmed) {
                            append(icon.quad, {icon_opacity, icon_opacity, icon_opacity, icon_opacity});
                        }
                    }
                });
        }
    }
    for (const auto& [entry, point, active] : fallback_names) {
        const auto fade = active ? intro : intro * 0.55f;
        canvas.wheel_text(native, entry->name.c_str(), {point[0], point[1] - line_gap / 2}, false,
                          colour({0xe0, 0xe0, 0xe0}, fade), label_scale(entry->kind));
    }
    draw_page_labels(canvas, native, geometry, view, line_gap, intro);
    if (selected) {
        draw_selected(canvas, native, geometry.centre(view.selection->wheel), *selected, hub, base_radius,
                      line_gap, intro);
    }

    if (view.cursor) {
        const auto [x, y] = geometry.cursor_position(*view.cursor);
        const auto size = std::max(16.0f * geometry.viewport_size()[1] / 1080.0f, 10.0f);
        canvas.wheel_cursor(native, {x, y, size, size});
    }
}

}
