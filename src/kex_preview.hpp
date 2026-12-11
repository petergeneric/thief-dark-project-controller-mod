#pragma once

#include "kex_texture.hpp"
#include "preview_geometry.hpp"

#include <memory>

namespace gamepad {

namespace preview {

inline constexpr std::size_t count = 30;

struct Preview {
    std::int32_t object;
    std::int32_t key;
    Rect bounds;
    bool dimmed;

    static std::optional<Preview> make(std::int32_t object, std::int32_t key, ScreenRect rect,
                                       bool dimmed) noexcept;
    Key cache_key() const noexcept;
    bool operator==(const Preview&) const noexcept = default;
};

struct Image {
    std::shared_ptr<const kex::ResourceRef> texture;
    Size dimensions;
};

enum class NativePreview { Unavailable, Pending, Drawable };

bool ready(KexDark engine) noexcept;
std::optional<Preview> model_on_current_canvas(KexDark engine) noexcept;
void clear_wheel_previews(KexDark engine) noexcept;

class Frame {
  public:
    explicit Frame(KexDark engine) noexcept;
    ~Frame();
    Frame(const Frame&) = delete;
    Frame& operator=(const Frame&) = delete;

    NativePreview submit(Preview preview) noexcept;

  private:
    KexDark engine_;
    std::uint32_t submitted_{};
};

}
}
