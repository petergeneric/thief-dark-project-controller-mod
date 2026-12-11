#pragma once

#include <functional>

namespace gamepad {

// The sink and message must remain live for the duration of the call.
using LogSink = std::function_ref<void(const char*) const noexcept>;

}
