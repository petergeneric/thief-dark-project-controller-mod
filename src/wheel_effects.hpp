#pragma once

#include "kex_render.hpp"

#include <inplace_vector>

namespace gamepad {

class PreviewMasks {
  public:
    void add(ScreenRect rect) noexcept;
    void draw(HudCanvas& canvas, const kex::ResourceRef& texture, ScreenRect rect, UvBounds uv,
              Rgba colour) const noexcept;

  private:
    struct Mask {
        Point centre;
        Point half_size;

        Point extent(std::size_t axis) const noexcept;
        bool overlaps(RectEdges edges) const noexcept;
        float opacity(float x, float y) const noexcept;
    };

    std::inplace_vector<Mask, preview::count> masks_;
};

struct FrameEffects {
    const kex::ResourceRef* gradients;
    const kex::ResourceRef* pixel_icons;
    std::array<std::pair<std::size_t, const kex::ResourceRef*>, 2> smoke_frames;
    std::uint8_t smoke_alpha;

    void smoke(HudCanvas& canvas, std::array<std::optional<Point>, 2> centres, float base_radius,
               const PreviewMasks& previews) const noexcept;
    void glow(HudCanvas& canvas, Point centre, float radius, Rgba colour,
              const PreviewMasks& previews) const noexcept;
    void vignette(HudCanvas& canvas, float alpha) const noexcept;
};

class Effects {
  public:
    explicit Effects(KexDark engine) noexcept : engine_{engine}, loader_{engine} {}
    void retry_missing_textures() noexcept;
    void evict_textures(const char* reason, LogSink log) noexcept;
    FrameEffects frame(float elapsed, std::uint8_t opacity, bool has_pixel_art, LogSink log) noexcept;

  private:
    struct Cache {
        std::optional<kex::Renderer> renderer;
        kex::TextureSlot gradients;
        kex::TextureSlot pixel_icons;
        std::array<kex::TextureSlot, 4> smoke;
    };

    KexDark engine_;
    kex::TextureLoader loader_;
    Cache cache_;
};

}
