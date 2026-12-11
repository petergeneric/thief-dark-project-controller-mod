#include <cstdint>

extern "C" {

__declspec(dllexport) std::int16_t SDL_GetGamepadAxis(void*, std::int32_t) {
    return 0;
}

__declspec(dllexport) bool SDL_GetGamepadButton(void*, std::int32_t) {
    return false;
}

__declspec(dllexport) std::uint32_t SDL_GetGamepadID(void*) {
    return 0;
}

__declspec(dllexport) const bool* SDL_GetKeyboardState(std::int32_t* count) {
    *count = 0;
    return nullptr;
}
}
