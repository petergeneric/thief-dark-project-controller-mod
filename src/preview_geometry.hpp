#pragma once

#include "geometry.hpp"

#include <optional>

namespace gamepad::preview {

// Rectangle edges in native signed pixel coordinates.
using Rect = std::array<std::int16_t, 4>;
// The viewport rectangle followed by the clip rectangle.
using ViewRectangles = std::array<Rect, 2>;

struct Key {
    std::int32_t object;
    Size size;
    bool dimmed;
    bool operator==(const Key&) const noexcept = default;
};

std::optional<ViewRectangles> item_view(ViewRectangles original, Rect bounds, std::uint32_t scale) noexcept;

}
