#include "kex_render.hpp"

#include "kex_dark_rvas.hpp"
#include "kex_preview_capture.hpp"

namespace gamepad {
namespace kex {

struct FontStyle {
    Address vtable;
    Address font;
    Address control;
};
static_assert(sizeof(FontStyle) == 24);

}
namespace {

constexpr UvBounds full_uv{0, 0, 1, 1};

using Context = void*;
using GetRect = RECT* (*)(Context, RECT*);
using BindTexture = void (*)(Context, std::uint32_t, Address, std::uint32_t);
using BindShader = void (*)(Address, Context);

void set_image_blending(Context context) noexcept {
    const auto address = address_of(context);
    const auto previous = read<std::uint64_t>(address + 0x1a40);
    const auto low = ((static_cast<std::uint32_t>(previous) | 1u) & 0xfff5544f) | 0x00055440u;
    const auto high = static_cast<std::uint32_t>(previous >> 32) & 0xffe07fff;
    const auto next = std::uint64_t{low} | (std::uint64_t{high} << 32);
    if (previous != next) {
        write(address + 0x1a40, next);
        write(address + 0x1a68, std::uint8_t{1});
    }
}

}

TexturedQuad TexturedQuad::scaled(float scale) const noexcept {
    const auto [x, y, width, height] = rect;
    const auto extra = (scale - 1.0f) * 0.5f;
    return {{x - width * extra, y - height * extra, width * scale, height * scale}, uv};
}

TexturedQuad TexturedQuad::centred_at(Point centre) const noexcept {
    const auto width = rect.width;
    const auto height = rect.height;
    return {{centre[0] - width * 0.5f, centre[1] - height * 0.5f, width, height}, uv};
}

TexturedQuad TexturedQuad::cropped(UvBounds crop) const noexcept {
    const auto [left, top, right, bottom] = crop;
    const auto [x, y, width, height] = rect;
    const auto [u0, v0, u1, v1] = uv;
    const auto du = u1 - u0;
    const auto dv = v1 - v0;
    return {{x + left * width, y + top * height, (right - left) * width, (bottom - top) * height},
            {u0 + left * du, v0 + top * dv, u0 + right * du, v0 + bottom * dv}};
}

HudCanvas::HudCanvas(KexDark engine, void* context, Address vtable, ScreenRect viewport, LogSink log) noexcept
    : engine_{engine}, context_{context}, vtable_{vtable}, viewport_{viewport}, previews_{engine},
      capture_previews_{preview::capture::begin_hud(engine, context, viewport, log)} {
}

WheelPreview HudCanvas::wheel_preview(std::int32_t object, std::int32_t key, ScreenRect rect,
                                      bool dimmed) noexcept {
    if (batch_active_) {
        return preview::NativePreview::Unavailable;
    }
    const auto preview = preview::Preview::make(object, key, rect, dimmed);
    if (!preview) {
        return preview::NativePreview::Unavailable;
    }
    if (capture_previews_) {
        if (auto image = preview::capture::lookup(preview->cache_key())) {
            const auto [left, top, right, bottom] = preview->bounds;
            return CapturedPreview{std::move(*image),
                                   {{static_cast<float>(left), static_cast<float>(top),
                                     static_cast<float>(right - left), static_cast<float>(bottom - top)},
                                    full_uv}};
        }
    }
    return previews_.submit(*preview);
}

void HudCanvas::wheel_cursor(void* wheel, ScreenRect rect) noexcept {
    if (batch_active_) {
        return;
    }
    // The live wheel owns the cursor reference.
    const auto texture = read<Address>(address_of(wheel) + 0x28);
    if (const auto renderer = kex::Renderer::current(engine_); renderer && renderer->matches(texture)) {
        set_image_blending(context_);
        textured_quad(texture, {rect, full_uv}, {255, 255, 255, 255});
    }
}

bool HudCanvas::wheel_text(void* wheel, const char* text, Point position, bool highlighted,
                           std::uint32_t colour, float scale) noexcept {
    if (batch_active_) {
        return false;
    }
    const auto address = address_of(wheel) + (highlighted ? 0x108u : 0xf0u);
    const auto font = read<Address>(address);
    if (!font) {
        return false;
    }
    const auto control = read<Address>(address + 8);
    if (control) {
        // The native helper consumes this temporary shared-font reference.
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(control + 8));
    }
    const auto& rvas = engine_.rvas();
    const auto set_ortho = engine_.function(rvas.set_ortho);
    // Match the stock HUD projection, which uses the viewport extents as the opposite bounds.
    const RectEdges bounds{viewport_.x, viewport_.y, viewport_.width, viewport_.height};
    if (scale != 1.0f) {
        const auto expand = [scale](float edge, float anchor) { return anchor + (edge - anchor) / scale; };
        set_ortho(context_, expand(bounds.left, position[0]), expand(bounds.top, position[1]),
                  expand(bounds.right, position[0]), expand(bounds.bottom, position[1]));
    }
    kex::FontStyle style{engine_.address(rvas.font_style_vtable), font, control};
    engine_.function(rvas.draw_wheel_text)(wheel, &style, context_, text, &position, 0, 0, colour);
    if (scale != 1.0f) {
        // The native text helper flushes its draw before returning.
        set_ortho(context_, bounds.left, bounds.top, bounds.right, bounds.bottom);
    }
    return true;
}

void HudCanvas::draw_wheel_preview(const preview::Image& image, TexturedQuad quad,
                                   std::uint8_t alpha) noexcept {
    if (const auto renderer = kex::Renderer::current(engine_)) {
        textured_quad(image.texture->raw_for(*renderer), quad, {255, 255, 255, alpha});
    }
}

void HudCanvas::draw_texture(const kex::ResourceRef& texture, std::span<const TexturedQuad> quads,
                             Rgba tint) noexcept {
    const auto [r, g, b, a] = tint;
    draw_texture(texture, {r, g, b}, [&](AppendQuad append) noexcept {
        for (const auto quad : quads) {
            append(quad, {a, a, a, a});
        }
    });
}

void HudCanvas::draw_texture(const kex::ResourceRef& texture, Rgb rgb, QuadSource source) noexcept {
    if (const auto renderer = kex::Renderer::current(engine_)) {
        textured_quads(texture.raw_for(*renderer), rgb, source);
    }
}

void HudCanvas::textured_quad(Address texture, TexturedQuad quad, Rgba tint) noexcept {
    const auto [r, g, b, a] = tint;
    textured_quads(texture, {r, g, b}, [&](AppendQuad append) noexcept { append(quad, {a, a, a, a}); });
}

void HudCanvas::textured_quads(Address texture, Rgb rgb, QuadSource source) noexcept {
    if (!texture || batch_active_) {
        return;
    }
    TextureBatch batch{*this, texture, rgb};
    const auto append = [&](TexturedQuad quad, CornerAlphas alphas) noexcept { batch.append(quad, alphas); };
    source(append);
}

HudCanvas::TextureBatch::TextureBatch(HudCanvas& canvas, Address texture, Rgb rgb) noexcept
    : canvas_{canvas}, texture_{texture}, rgb_{rgb} {
    // Kex has one shared vertex and index buffer for the canvas.
    canvas_.batch_active_ = true;
}

void HudCanvas::TextureBatch::append(TexturedQuad quad, CornerAlphas alphas) noexcept {
    const auto [x, y, width, height] = quad.rect;
    const auto [u0, v0, u1, v1] = quad.uv;
    const Rgba rgba{rgb_[0], rgb_[1], rgb_[2], alphas[0]};
    const auto& engine = canvas_.engine_;
    const auto& rvas = engine.rvas();
    const auto before = engine.get(rvas.batch_vertex_count);
    engine.function(rvas.append_quad)(canvas_.context_, x, y, 0, width, height, u0, v0, u1, v1, rgba.data());
    appended_ = true;
    if (alphas != CornerAlphas{alphas[0], alphas[0], alphas[0], alphas[0]}) {
        // Append may reallocate the shared batch. Reload the pointer and
        // touch the four new alpha bytes only after the count advances.
        const auto count = engine.get(rvas.batch_vertex_count);
        const auto vertices = engine.get(rvas.batch_vertices);
        if (vertices && count >= 4 && count - 4 == before) {
            for (std::size_t corner = 0; corner < alphas.size(); ++corner) {
                write(vertices + (count - 4 + corner) * 24 + 23, alphas[corner]);
            }
        }
    }
}

HudCanvas::TextureBatch::~TextureBatch() {
    if (appended_) {
        const auto ctx = canvas_.context_;
        function_at<BindTexture>(read<Address>(canvas_.vtable_ + 0x60))(ctx, 0, texture_, 1);
        canvas_.engine_.function(canvas_.engine_.rvas().flush_batch)(ctx, ctx);
    }
    canvas_.batch_active_ = false;
}

std::optional<HudFrame> HudFrame::probe(KexDark engine, void* context) noexcept {
    if (!context) {
        return std::nullopt;
    }
    const auto vtable = read<Address>(address_of(context));
    const auto& rvas = engine.rvas();
    if ((vtable != engine.address(rvas.vk_context_vtable) &&
         vtable != engine.address(rvas.d3d11_context_vtable)) ||
        !engine.get(rvas.white_texture) || !engine.get(rvas.ui_shader) || !preview::ready(engine) ||
        engine.get(rvas.batch_vertex_count) != engine.get(rvas.batch_drawn_vertices) ||
        engine.get(rvas.batch_index_count) != engine.get(rvas.batch_drawn_indices)) {
        return std::nullopt;
    }
    RECT rect{};
    function_at<GetRect>(read<Address>(vtable + 0xd0))(context, &rect);
    const auto width = std::int64_t{rect.right} - rect.left;
    const auto height = std::int64_t{rect.bottom} - rect.top;
    if (width <= 0 || height <= 0) {
        return std::nullopt;
    }
    return HudFrame{engine,
                    context,
                    vtable,
                    {static_cast<float>(rect.left), static_cast<float>(rect.top), static_cast<float>(width),
                     static_cast<float>(height)}};
}

void HudFrame::draw(LogSink log, std::function_ref<void(HudCanvas&) const noexcept> draw) const noexcept {
    const auto& rvas = engine_.rvas();
    engine_.function(rvas.set_ortho)(context_, viewport_.x, viewport_.y, viewport_.width, viewport_.height);
    const auto shader = engine_.get(rvas.ui_shader);
    method<BindShader>(shader, 0x28)(shader, context_);
    // Match the Kex HUD state left by the stock wheel.
    set_image_blending(context_);
    engine_.function(rvas.reset_raster_state)(context_);
    engine_.function(rvas.reset_draw_state)(context_);
    HudCanvas canvas{engine_, context_, vtable_, viewport_, log};
    draw(canvas);
}

}
