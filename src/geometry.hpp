#pragma once

#include <array>
#include <cstdint>

namespace gamepad {

using Point = std::array<float, 2>;
using Size = std::array<std::uint32_t, 2>;

struct ScreenRect {
    float x;
    float y;
    float width;
    float height;

    float bottom() const noexcept { return y + height; }
};

struct RectEdges {
    float left;
    float top;
    float right;
    float bottom;
};

struct UvBounds {
    float left;
    float top;
    float right;
    float bottom;
};

}
