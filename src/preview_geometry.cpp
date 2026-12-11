#include "preview_geometry.hpp"

#include <algorithm>
#include <utility>

namespace gamepad::preview {

std::optional<ViewRectangles> item_view(ViewRectangles original, Rect bounds, std::uint32_t scale) noexcept {
    const auto [left, top, right, bottom] = bounds;
    auto& clip_rect = original[1];
    const auto [clip_left, clip_top, clip_right, clip_bottom] = clip_rect;
    // An inverted clip rectangle means clipping is disabled, so use the full item bounds.
    if (clip_left > clip_right || clip_top > clip_bottom) {
        clip_rect = bounds;
    } else {
        clip_rect = {std::max(clip_left, left), std::max(clip_top, top), std::min(clip_right, right),
                     std::min(clip_bottom, bottom)};
    }
    if (clip_rect[0] >= clip_rect[2] || clip_rect[1] >= clip_rect[3]) {
        return std::nullopt;
    }

    const Rect origin{left, top, left, top};
    for (auto& rect : original) {
        for (std::size_t edge = 0; edge < rect.size(); ++edge) {
            const auto value = (std::int64_t{rect[edge]} - origin[edge]) * scale;
            if (!std::in_range<std::int16_t>(value)) {
                return std::nullopt;
            }
            rect[edge] = static_cast<std::int16_t>(value);
        }
    }
    return original;
}

}
