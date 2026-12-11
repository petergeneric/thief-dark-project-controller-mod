#pragma once

#include "kex_preview.hpp"

namespace gamepad::preview::capture {

void install(KexDark engine) noexcept;
bool uninstall(LogSink log) noexcept;
void reset_session(const char* reason, LogSink log) noexcept;
bool begin_hud(KexDark engine, void* context, ScreenRect viewport, LogSink log) noexcept;
std::optional<Image> lookup(Key key) noexcept;

}
