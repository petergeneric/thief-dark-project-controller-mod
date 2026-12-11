#include "wheel_effects.hpp"

#include "pixel_art.hpp"

#include <algorithm>
#include <cmath>
#include <ranges>

namespace gamepad {
namespace {

constexpr std::size_t frame_count = 59;
constexpr auto frames_per_second = 20.0f;
constexpr std::uint32_t frame_size = 512;
constexpr std::uint32_t tile_size = frame_size + 2;
constexpr std::uint32_t columns = 4;
constexpr std::uint32_t frames_per_atlas = 16;
constexpr auto gradient_atlas = "mods/gamepad/gfx/gamepad/effects.png";
constexpr auto pixel_icon_atlas = "mods/gamepad/gfx/gamepad/pixel_art.png";
constexpr std::array smoke_atlases{
    "mods/gamepad/gfx/gamepad/smoke/atlas_0.png",
    "mods/gamepad/gfx/gamepad/smoke/atlas_1.png",
    "mods/gamepad/gfx/gamepad/smoke/atlas_2.png",
    "mods/gamepad/gfx/gamepad/smoke/atlas_3.png",
};

constexpr auto mask_core = 0.70f;
constexpr auto mask_edge = 1.25f;
constexpr auto mask_centre_opacity = 0.08f;
constexpr std::array mask_samples{-mask_edge, -1.06f, -0.88f, -mask_core, 0.0f,
                                  mask_core,  0.88f,  1.06f,  mask_edge};

Size smoke_atlas_size(std::size_t page) noexcept {
    const auto frames =
        std::min(static_cast<std::uint32_t>(frame_count - page * frames_per_atlas), frames_per_atlas);
    return {columns * tile_size, ((frames + columns - 1) / columns) * tile_size};
}

ScreenRect square(Point centre, float radius) noexcept {
    return {centre[0] - radius, centre[1] - radius, radius * 2, radius * 2};
}

TexturedQuad tile_quad(RectEdges edges, RectEdges full, UvBounds uv) noexcept {
    const auto [left, top, right, bottom] = edges;
    const auto [u0, v0, u1, v1] = uv;
    const auto du = (u1 - u0) / (full.right - full.left);
    const auto dv = (v1 - v0) / (full.bottom - full.top);
    return {{left, top, right - left, bottom - top},
            {u0 + (left - full.left) * du, v0 + (top - full.top) * dv, u0 + (right - full.left) * du,
             v0 + (bottom - full.top) * dv}};
}

auto sample_edges(auto&& masks, std::size_t axis, float low, float high) noexcept {
    std::inplace_vector<float, preview::count * mask_samples.size() + 2> samples{low, high};
    for (const auto& mask : masks) {
        for (const auto offset : mask_samples) {
            const auto edge = mask.centre[axis] + offset * mask.half_size[axis];
            if (low < edge && edge < high) {
                samples.try_push_back(edge);
            }
        }
    }
    std::ranges::sort(samples);
    return samples;
}

}

void PreviewMasks::add(ScreenRect rect) noexcept {
    const auto [x, y, width, height] = rect;
    if (width > 0 && height > 0) {
        const Point half{width / 2, height / 2};
        masks_.try_push_back({{x + half[0], y + half[1]}, half});
    }
}

Point PreviewMasks::Mask::extent(std::size_t axis) const noexcept {
    const auto radius = half_size[axis] * mask_edge;
    return {centre[axis] - radius, centre[axis] + radius};
}

bool PreviewMasks::Mask::overlaps(RectEdges edges) const noexcept {
    const auto [left, right] = extent(0);
    const auto [top, bottom] = extent(1);
    return left < edges.right && right > edges.left && top < edges.bottom && bottom > edges.top;
}

float PreviewMasks::Mask::opacity(float x, float y) const noexcept {
    const auto dx = (x - centre[0]) / half_size[0];
    const auto dy = (y - centre[1]) / half_size[1];
    const auto squared = dx * dx + dy * dy;
    if (squared >= mask_edge * mask_edge) {
        return 1;
    }
    // Keep a little smoke over the model so the scene blends into the wheel.
    const auto t = std::max(0.0f, (std::sqrt(squared) - mask_core) / (mask_edge - mask_core));
    return mask_centre_opacity + (1 - mask_centre_opacity) * t * t * (3 - 2 * t);
}

void PreviewMasks::draw(HudCanvas& canvas, const kex::ResourceRef& texture, ScreenRect rect, UvBounds uv,
                        Rgba colour) const noexcept {
    const auto [x, y, width, height] = rect;
    const RectEdges bounds{x, y, x + width, y + height};
    std::inplace_vector<Mask, preview::count> overlapping;
    for (const auto& mask : masks_) {
        if (mask.overlaps(bounds)) {
            overlapping.try_push_back(mask);
        }
    }
    if (overlapping.empty()) {
        const std::array quads{TexturedQuad{rect, uv}};
        canvas.draw_texture(texture, quads, colour);
        return;
    }
    const auto [r, g, b, opacity] = colour;
    const auto alpha_at = [&](float px, float py) {
        auto weight = 1.0f;
        for (const auto& mask : overlapping) {
            weight = std::min(weight, mask.opacity(px, py));
        }
        return static_cast<std::uint8_t>(std::round(static_cast<float>(opacity) * weight));
    };

    // Native previews draw early. Split the smoke at their mask edges so
    // the batch can fade over the preview without dimming the rest.
    canvas.draw_texture(texture, {r, g, b}, [&](HudCanvas::AppendQuad append) noexcept {
        const auto bands = sample_edges(overlapping, 1, bounds.top, bounds.bottom);
        for (std::size_t row = 1; row < bands.size(); ++row) {
            const auto top = bands[row - 1];
            const auto bottom = bands[row];
            if (top >= bottom) {
                continue;
            }
            auto active = overlapping | std::views::filter([&](const Mask& mask) {
                              const auto [low, high] = mask.extent(1);
                              return low < bottom && high > top;
                          });
            const auto edges = sample_edges(active, 0, bounds.left, bounds.right);
            for (std::size_t column = 1; column < edges.size(); ++column) {
                const auto left = edges[column - 1];
                const auto right = edges[column];
                if (left < right) {
                    append(tile_quad({left, top, right, bottom}, bounds, uv),
                           {alpha_at(left, top), alpha_at(right, top), alpha_at(left, bottom),
                            alpha_at(right, bottom)});
                }
            }
        }
    });
}

void Effects::retry_missing_textures() noexcept {
    cache_.gradients.retry_on_next_opening();
    cache_.pixel_icons.retry_on_next_opening();
    for (auto& slot : cache_.smoke) {
        slot.retry_on_next_opening();
    }
}

void Effects::evict_textures(const char* reason, LogSink log) noexcept {
    cache_.gradients.evict(gradient_atlas, reason, log);
    for (std::size_t page = 0; page < cache_.smoke.size(); ++page) {
        cache_.smoke[page].evict(smoke_atlases[page], reason, log);
    }
    cache_.pixel_icons.evict(pixel_icon_atlas, reason, log);
}

FrameEffects Effects::frame(float elapsed, std::uint8_t opacity, bool has_pixel_art, LogSink log) noexcept {
    const auto renderer = kex::Renderer::current(engine_);
    if (renderer != cache_.renderer) {
        evict_textures(renderer ? "renderer changed" : "renderer unavailable", log);
        cache_ = {};
        cache_.renderer = renderer;
    }

    const auto first =
        static_cast<std::size_t>(std::fmod(static_cast<double>(elapsed) * frames_per_second, frame_count));
    const std::array frames{first, (first + frame_count / 2) % frame_count};
    if (renderer) {
        cache_.gradients.load(loader_, *renderer, gradient_atlas, {512, 768}, log);
        for (const auto frame : frames) {
            const auto page = frame / frames_per_atlas;
            cache_.smoke[page].load(loader_, *renderer, smoke_atlases[page], smoke_atlas_size(page), log);
        }
        if (has_pixel_art) {
            cache_.pixel_icons.load(loader_, *renderer, pixel_icon_atlas, pixel_atlas_size, log);
        }
    }
    return {cache_.gradients.get(),
            cache_.pixel_icons.get(),
            {std::pair{frames[0], cache_.smoke[frames[0] / frames_per_atlas].get()},
             std::pair{frames[1], cache_.smoke[frames[1] / frames_per_atlas].get()}},
            opacity};
}

void FrameEffects::smoke(HudCanvas& canvas, std::array<std::optional<Point>, 2> centres, float base_radius,
                         const PreviewMasks& previews) const noexcept {
    for (std::size_t wheel = 0; wheel < smoke_frames.size(); ++wheel) {
        const auto [frame, texture] = smoke_frames[wheel];
        const auto& centre = centres[wheel];
        if (!centre || !texture) {
            continue;
        }
        const auto page = frame / frames_per_atlas;
        const auto tile = frame % frames_per_atlas;
        const auto column = tile % columns;
        const auto row = tile / columns;
        // Each tile has a one-texel copy of its own edges for linear sampling.
        const auto x = static_cast<float>(column * tile_size + 1);
        const auto y = static_cast<float>(row * tile_size + 1);
        const auto [width, height] = smoke_atlas_size(page);
        const auto atlas_width = static_cast<float>(width);
        const auto atlas_height = static_cast<float>(height);
        previews.draw(canvas, *texture, square(*centre, base_radius * 1.25f),
                      {x / atlas_width, y / atlas_height, (x + frame_size) / atlas_width,
                       (y + frame_size) / atlas_height},
                      {255, 255, 255, smoke_alpha});
    }
}

void FrameEffects::glow(HudCanvas& canvas, Point centre, float radius, Rgba colour,
                        const PreviewMasks& previews) const noexcept {
    if (gradients) {
        previews.draw(canvas, *gradients, square(centre, radius),
                      {0.25f, 0.5f / 768.0f, 0.75f, 255.5f / 768.0f}, colour);
    }
}

void FrameEffects::vignette(HudCanvas& canvas, float alpha) const noexcept {
    if (gradients) {
        const auto [left, top, width, height] = canvas.viewport();
        const std::array quads{TexturedQuad{{left, top, width, height}, {0, 256.5f / 768.0f, 1, 1}}};
        canvas.draw_texture(*gradients, quads, {255, 255, 255, static_cast<std::uint8_t>(alpha * 200.0f)});
    }
}

}
