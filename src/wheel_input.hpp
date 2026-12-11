#pragma once

#include "input_sample.hpp"
#include "kex_hook.hpp"
#include "sdl_input.hpp"
#include "wheel_input_state.hpp"

#include <memory>

namespace gamepad {

struct WheelInputActivation;

class WheelInput {
  public:
    static std::unique_ptr<WheelInput> resolve(KexDark engine, WheelAddresses wheel) noexcept;
    ~WheelInput();

    WheelInput(const WheelInput&) = delete;
    WheelInput& operator=(const WheelInput&) = delete;

    bool install_hooks() noexcept;
    void activate_hooks() noexcept;
    void stop_accepting_input() noexcept;
    bool uninstall_hooks() noexcept;
    WheelSessionId session_id(const void* wheel) const noexcept;
    void set_owned_wheel(void* wheel) const noexcept;
    void set_pending_selection(void* wheel, std::optional<std::int32_t> object) const noexcept;
    bool immediate_opening(const void* wheel) const noexcept;
    InputSample sample(const void* wheel) const noexcept;

  private:
    WheelInput(KexDark engine, WheelAddresses wheel, SdlInput sdl) noexcept
        : engine_{engine}, wheel_{wheel}, sdl_{sdl} {}
    KexDark engine_;
    WheelAddresses wheel_;
    SdlInput sdl_;
    std::optional<std::array<Slot, 5>> required_slots_;
    std::optional<std::array<Slot, 2>> legacy_slots_;
    std::optional<Slot> binding_command_slot_;
    std::shared_ptr<WheelInputActivation> activation_;
};

}
