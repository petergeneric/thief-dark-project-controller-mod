#pragma once

#include "geometry.hpp"

#include <array>

namespace gamepad {

struct InputSample {
    std::array<Point, 2> sticks{};
    std::array<bool, 2> stick_clicks{};
    std::array<bool, 2> page_keys{};
    Point mouse_delta{};
    bool controller{};
};

inline constexpr float stick_threshold = 0.30f;

}
