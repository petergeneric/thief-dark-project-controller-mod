#pragma once

#include "kex_dark.hpp"

namespace gamepad {

struct SdlInput {
    using GetAxis = std::int16_t (*)(void*, std::int32_t);
    using GetButton = bool (*)(void*, std::int32_t);
    using GetGamepadId = std::uint32_t (*)(void*);
    using GetKeyboardState = const bool* (*)(std::int32_t*);

    GetAxis get_axis;
    GetButton get_button;
    GetGamepadId get_gamepad_id;
    GetKeyboardState get_keyboard_state;

    static std::optional<SdlInput> bind(HMODULE module) noexcept {
        if (!module) {
            return std::nullopt;
        }
        const SdlInput input{
            function_at<GetAxis>(function_address(GetProcAddress(module, "SDL_GetGamepadAxis"))),
            function_at<GetButton>(function_address(GetProcAddress(module, "SDL_GetGamepadButton"))),
            function_at<GetGamepadId>(function_address(GetProcAddress(module, "SDL_GetGamepadID"))),
            function_at<GetKeyboardState>(function_address(GetProcAddress(module, "SDL_GetKeyboardState"))),
        };
        if (!input.get_axis || !input.get_button || !input.get_keyboard_state) {
            return std::nullopt;
        }
        return input;
    }
};

}
