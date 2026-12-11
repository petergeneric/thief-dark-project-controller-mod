#pragma once

#include "gamepad_gestures.hpp"
#include "kex_dark_rvas.hpp"
#include "native_inventory.hpp"
#include "sdl_input.hpp"
#include "wheel_input_state.hpp"

#include <atomic>
#include <memory>

namespace gamepad {

struct WheelInputActivation {
    explicit WheelInputActivation(SdlInput::GetGamepadId get_gamepad_id) noexcept
        : get_gamepad_id{get_gamepad_id} {}

    std::atomic<bool> accepts_input{true};
    SdlInput::GetGamepadId get_gamepad_id;
    bool legacy_filter{};
    WheelInputState wheel;
    LegacyButtonEdges legacy_edges;
    std::optional<GamepadButton> command_button;
    GamepadChords chords;
    ShoulderOpening shoulder;
    YBinding y;
    native_inventory::HolsteredWeapon holstered_weapon;
};

namespace native_input {

inline constexpr std::uint32_t active_controller = 0;
inline constexpr std::uint32_t pad_release = 8;

struct InputEngine {
    KexDark engine;
    WheelAddresses::Transition* transition;
    void* live_wheel() const noexcept { return engine.get(engine.rvas().live_wheel_address); }
};

const InputEngine& input_engine() noexcept;
// An in-flight HUD can retain ownership after the activation stops accepting input.
std::shared_ptr<WheelInputActivation> published_input() noexcept;
std::shared_ptr<WheelInputActivation> current_input() noexcept;
bool still_active(const WheelInputActivation& input) noexcept;

GamepadId active_gamepad_id(KexDark engine, const WheelInputActivation& input) noexcept;
bool gamepad_button_down(KexDark engine, std::uint32_t controller, std::uint32_t code) noexcept;
std::optional<GamepadButton> legacy_button(KexDark engine, const WheelInputActivation& input) noexcept;
void recover_rb_release(const InputEngine& native, WheelInputActivation& input, GamepadId pad) noexcept;

const char* binding_command_hook(const char* command, const char* value, std::int32_t flags) noexcept;
bool gameplay_event_hook(void* input, const std::uint8_t* data) noexcept;
bool legacy_event_filter(const std::uint8_t* data) noexcept;
void gamepad_update_hook(void* input) noexcept;
void transition_hook(void* wheel, std::uint32_t state, std::uint32_t source) noexcept;
void cycle_binding_hook(void* wheel, std::uint32_t category, std::uint8_t held,
                        std::int32_t direction) noexcept;
bool event_hook(void* wheel, const std::uint8_t* data) noexcept;
void commit_hook(void* wheel, std::uint32_t category, std::uint32_t entry) noexcept;

}

}
