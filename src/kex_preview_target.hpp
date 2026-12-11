#pragma once

#include "kex_preview.hpp"

#include <functional>

namespace gamepad::preview {

enum class CaptureOutcome { Skipped, Captured, RestoreFailed };

class Target {
  public:
    static std::optional<Target> create(KexDark engine, Address context, kex::Renderer renderer,
                                        Size viewport, Size size) noexcept;

    Size dimensions() const noexcept { return dimensions_; }
    std::uint32_t scale() const noexcept { return scale_; }
    Image into_image() &&;
    CaptureOutcome capture(Address context, bool clear,
                           std::function_ref<void() const noexcept> draw) const noexcept;

  private:
    Target(KexDark engine, kex::Renderer renderer, Size viewport, kex::ResourceRef framebuffer,
           kex::ResourceRef texture, Address colour, Address depth, Size dimensions,
           std::uint32_t scale) noexcept;

    KexDark engine_;
    kex::Renderer renderer_;
    Size viewport_;
    kex::ResourceRef framebuffer_;
    kex::ResourceRef texture_;
    Address colour_view_;
    Address depth_view_;
    Size dimensions_;
    std::uint32_t scale_;
};

}
