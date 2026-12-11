#pragma once

#include "wheel_effects.hpp"

namespace gamepad {

class WheelGeometry;
struct WheelView;

void draw_wheels(HudCanvas& canvas, Effects& effects, void* native_wheel, const WheelGeometry& geometry,
                 const WheelView& view, LogSink log) noexcept;

}
