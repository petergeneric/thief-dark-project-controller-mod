#pragma once

#include "kex_preview.hpp"

#include <functional>
#include <span>
#include <variant>

namespace gamepad {

using Rgb = std::array<std::uint8_t, 3>;
using Rgba = std::array<std::uint8_t, 4>;
using CornerAlphas = std::array<std::uint8_t, 4>;

struct TexturedQuad {
    ScreenRect rect;
    UvBounds uv;

    TexturedQuad scaled(float scale) const noexcept;
    TexturedQuad centred_at(Point centre) const noexcept;
    TexturedQuad cropped(UvBounds crop) const noexcept;
    float bottom() const noexcept { return rect.bottom(); }
};

struct CapturedPreview {
    preview::Image image;
    TexturedQuad quad;
};
using WheelPreview = std::variant<preview::NativePreview, CapturedPreview>;

class HudCanvas {
  public:
    HudCanvas(const HudCanvas&) = delete;
    HudCanvas& operator=(const HudCanvas&) = delete;

    ScreenRect viewport() const noexcept { return viewport_; }
    WheelPreview wheel_preview(std::int32_t object, std::int32_t key, ScreenRect rect, bool dimmed) noexcept;
    void wheel_cursor(void* wheel, ScreenRect rect) noexcept;
    bool wheel_text(void* wheel, const char* text, Point position, bool highlighted, std::uint32_t colour,
                    float scale = 1.0f) noexcept;
    void draw_wheel_preview(const preview::Image& image, TexturedQuad quad, std::uint8_t alpha) noexcept;
    void draw_texture(const kex::ResourceRef& texture, std::span<const TexturedQuad> quads,
                      Rgba tint) noexcept;

    using AppendQuad = std::function_ref<void(TexturedQuad, CornerAlphas) const noexcept>;
    using QuadSource = std::function_ref<void(AppendQuad) const noexcept>;

    // The source emits quads and their four corner alpha values synchronously.
    void draw_texture(const kex::ResourceRef& texture, Rgb rgb, QuadSource source) noexcept;

  private:
    friend class HudFrame;

    class TextureBatch {
      public:
        TextureBatch(HudCanvas& canvas, Address texture, Rgb rgb) noexcept;
        ~TextureBatch();
        TextureBatch(const TextureBatch&) = delete;
        TextureBatch& operator=(const TextureBatch&) = delete;
        void append(TexturedQuad quad, CornerAlphas alphas) noexcept;

      private:
        HudCanvas& canvas_;
        Address texture_;
        Rgb rgb_;
        bool appended_{};
    };

    HudCanvas(KexDark engine, void* context, Address vtable, ScreenRect viewport, LogSink log) noexcept;
    void textured_quad(Address texture, TexturedQuad quad, Rgba tint) noexcept;
    void textured_quads(Address texture, Rgb rgb, QuadSource source) noexcept;

    KexDark engine_;
    void* context_;
    Address vtable_;
    ScreenRect viewport_;
    preview::Frame previews_;
    bool capture_previews_;
    bool batch_active_{};
};

class HudFrame {
  public:
    static std::optional<HudFrame> probe(KexDark engine, void* context) noexcept;
    void draw(LogSink log, std::function_ref<void(HudCanvas&) const noexcept> draw) const noexcept;

  private:
    HudFrame(KexDark engine, void* context, Address vtable, ScreenRect viewport) noexcept
        : engine_{engine}, context_{context}, vtable_{vtable}, viewport_{viewport} {}

    KexDark engine_;
    void* context_;
    Address vtable_;
    ScreenRect viewport_;
};

}
