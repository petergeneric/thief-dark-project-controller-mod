#pragma once

#include "inventory.hpp"
#include "kex_dark_rvas.hpp"
#include "wheel.hpp"
#include "wheel_effects.hpp"
#include "wheel_input.hpp"

namespace gamepad {

class WheelHookLifetime;

enum class HudResult { UseStock, TickConsumed };

class ActiveWheel {
  public:
    ActiveWheel(KexDark engine, InventoryService inventory, dark::ComRef<dark::IDebugService> debug_service,
                std::unique_ptr<WheelInput> input) noexcept;

    KexDark engine() const noexcept { return engine_; }
    WheelInput& input() noexcept { return *input_; }
    void poll() { inventory_.poll(); }
    bool teardown() noexcept;
    void finish_session() noexcept;
    HudResult draw(void* native, void* context, const WheelHookLifetime& lifetime);

  private:
    struct OpenSession {
        OpenSession(WheelSessionId id, WheelContents contents, const InputSample& sample, Pages page)
            : id{id}, session{std::move(contents), sample, page} {}

        WheelSessionId id;
        Session session;
    };

    void log(const char* message) const noexcept;
    auto logger() const noexcept {
        return [this](const char* message) noexcept { log(message); };
    }
    void update_speed(bool open) noexcept;

    KexDark engine_;
    KexDarkRvas::HudTick* tick_;
    InventoryService inventory_;
    dark::ComRef<dark::IDebugService> debug_service_;
    std::unique_ptr<WheelInput> input_;
    Effects effects_;
    std::optional<OpenSession> session_;
    std::optional<WheelSessionId> empty_session_id_;
    Pages page_{};
    bool slowed_{};
};

}
