#pragma once

namespace gamepad {

bool attach_wheel_module(void* script_manager, void* allocator);
void detach_wheel_module() noexcept;

}
