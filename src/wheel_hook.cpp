#include "wheel_hook.hpp"

#include "inventory.hpp"
#include "kex_dark_rvas.hpp"
#include "kex_hook.hpp"
#include "kex_preview_capture.hpp"
#include "native_mutex.hpp"
#include "wheel.hpp"
#include "wheel_hook_lifetime.hpp"
#include "wheel_input.hpp"
#include "wheel_ui.hpp"

#include <atomic>
#include <cstdio>
#include <memory>
#include <mutex>

namespace gamepad {
namespace {

constexpr double hold_delay_seconds = 0.5;
WheelHookLifetime hook_lifetime;

struct OpenSession {
    OpenSession(WheelSessionId id, WheelContents contents, const InputSample& sample, Pages page)
        : id{id}, session{std::move(contents), sample, page} {}

    WheelSessionId id;
    Session session;
};

class ActiveWheel {
    void log(const char* message) const noexcept {
        if (!dark::script_log(debug_service_, message)) {
            debug_log(message);
        }
    }

    auto logger() const noexcept {
        return [this](const char* message) noexcept { log(message); };
    }

  public:
    ActiveWheel(KexDark engine, InventoryService inventory, dark::ComRef<dark::IDebugService> debug_service,
                std::unique_ptr<WheelInput> input) noexcept
        : engine_{engine}, tick_{engine.function(engine.rvas().hud_tick)}, inventory_{std::move(inventory)},
          debug_service_{std::move(debug_service)}, input_{std::move(input)}, effects_{engine} {}

    KexDark engine() const noexcept { return engine_; }
    WheelInput& input() noexcept { return *input_; }
    void poll() { inventory_.poll(); }

    bool teardown() noexcept {
        bool restored = input_->uninstall_hooks();
        finish_session();
        restored &= preview::capture::uninstall(logger());
        effects_.evict_textures("module teardown", logger());
        return restored;
    }

    void finish_session() noexcept {
        if (session_) {
            session_.reset();
            preview::capture::reset_session("wheel closed", logger());
            preview::clear_wheel_previews(engine_);
            effects_.retry_missing_textures();
        }
        input_->set_owned_wheel(nullptr);
        update_speed(false);
    }

    bool draw(void* native, void* context) {
        const auto session_id = input_->session_id(native);
        if (session_ && session_->id != session_id) {
            finish_session();
        }
        if (!hook_lifetime.active() || empty_session_id_ == session_id) {
            return false;
        }
        const auto frame = HudFrame::probe(engine_, context);
        if (!frame || !hook_lifetime.active()) {
            return false;
        }

        if (!session_) {
            auto contents = inventory_.query();
            if (!contents) {
                log(contents.error());
                return false;
            }
            if (!hook_lifetime.active()) {
                return false;
            }
            session_.emplace(session_id, std::move(*contents), input_->sample(native), page_);
            if (session_->session.empty()) {
                session_.reset();
                empty_session_id_ = session_id;
                return false;
            }
            input_->set_owned_wheel(native);
        }

        // Once the native tick starts, this frame cannot fall back through the stock tick.
        const auto log = logger();
        bool ticked = false;
        frame->draw(log, [&](HudCanvas& canvas) noexcept {
            if (!hook_lifetime.active()) {
                return;
            }
            native_wheel::enable_input(native);
            ticked = true;
            tick_(native);
            if (!hook_lifetime.active()) {
                return;
            }
            update_speed(true);
            if (!hook_lifetime.active()) {
                return;
            }
            const auto sample = input_->sample(native);
            const auto now = Clock::now();
            const auto [left, top, width, height] = canvas.viewport();
            const WheelGeometry geometry{{left, top}, {width, height}};
            auto& session = session_->session;
            input_->set_pending_selection(native, session.update(geometry, sample, now));
            page_ = session.page();
            draw_wheels(canvas, effects_, native, geometry, session.view(now), log);
        });
        return ticked;
    }

  private:
    void update_speed(bool open) noexcept {
        if (slowed_ == open) {
            return;
        }
        engine_.execute(CommandEngine::Kex, open ? "scale_sim_time 0.5" : "scale_sim_time 1.0");
        if (engine_.get(engine_.rvas().sim_time_scale) == (open ? 0.5f : 1.0f)) {
            slowed_ = open;
        }
    }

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

NativeMutex hook_mutex;
// Release these during loader teardown, before engine shutdown. A static
// destructor could run too late, during DLL process detach.
ActiveWheel* active_wheel{};
ActiveWheel* pending_wheel{};
std::size_t module_users{};
std::atomic<WheelAddresses::Hud*> stock_hud;
bool pinned{};

void finish_wheel_hook_teardown() noexcept;

class HudCall {
  public:
    HudCall() noexcept {
        const std::unique_lock lock{hook_mutex, std::try_to_lock};
        if (lock && hook_lifetime.enter_hud()) {
            active_ = active_wheel;
        }
    }

    ~HudCall() {
        if (!active_) {
            return;
        }
        {
            const std::lock_guard lock{hook_mutex};
            if (!hook_lifetime.leave_hud()) {
                return;
            }
        }
        finish_wheel_hook_teardown();
    }

    HudCall(const HudCall&) = delete;
    HudCall& operator=(const HudCall&) = delete;
    ActiveWheel* get() const noexcept { return active_; }

  private:
    ActiveWheel* active_{};
};

void wheel_hud(void* native, void* context) noexcept;

Slot hud_slot(const WheelAddresses& wheel) noexcept {
    return Slot::for_callback(wheel.hud_slot, wheel.stock_hud, wheel_hud);
}

void wheel_hud(void* native, void* context) noexcept {
    const auto stock = stock_hud.load(std::memory_order_acquire);
    if (!native || !context || !stock) {
        return;
    }

    const HudCall call;
    auto* active = call.get();
    if (!active) {
        stock(native, context);
        return;
    }
    const auto open = native_wheel::is_open(native);
    const auto engine = active->engine();
    const bool enabled = native_wheel::hud_enabled(engine);
    try {
        if (enabled) {
            active->poll();
        }
        if (hook_lifetime.active() && open && enabled &&
            (active->input().immediate_opening(native) ||
             engine.get(engine.rvas().wheel_elapsed) > hold_delay_seconds) &&
            active->draw(native, context)) {
            return;
        }
    } catch (...) {
        debug_log("[gamepad] Could not prepare the replacement wheel. Using the stock HUD.");
    }

    // Keep the commit guard until the forced close has finished.
    if (open) {
        active->input().set_pending_selection(native, std::nullopt);
    }
    stock(native, context);
    if (hook_lifetime.active()) {
        active->finish_session();
    }
}

std::unique_ptr<ActiveWheel> prepare_wheel(void* script_manager, void* allocator) {
    const auto engine = KexDark::current();
    if (!engine) {
        return {};
    }
    const auto wheel = WheelAddresses::resolve(*engine);
    auto manager = dark::ComRef<dark::IScriptMan>::query(script_manager);
    if (!manager) {
        debug_log("[gamepad] Could not acquire the native script manager.");
        return {};
    }
    auto input = WheelInput::resolve(*engine, wheel);
    if (!input) {
        debug_log("[gamepad] Could not set up wheel input.");
        return {};
    }
    auto debug_service = dark::script_service<dark::IDebugService>(manager);
    InventoryService inventory{std::move(manager),
                               dark::ComRef<dark::IMalloc>::retain(static_cast<dark::IMalloc*>(allocator))};
    return std::make_unique<ActiveWheel>(*engine, std::move(inventory), std::move(debug_service),
                                         std::move(input));
}

bool install_ready_wheel(std::unique_ptr<ActiveWheel>& active) noexcept {
    const auto engine = active->engine();
    const auto wheel = WheelAddresses::resolve(engine);
    const auto slot = hud_slot(wheel);
    if (!Slot::mapped_in(engine, {&slot, 1})) {
        debug_log("[gamepad] The wheel HUD slot is outside readable game memory!");
        return false;
    }
    if (!slot.can_install()) {
        debug_log("[gamepad] The wheel HUD slot was already modified.");
        return false;
    }

    if (!pinned) {
        HMODULE handle{};
        const auto location = reinterpret_cast<LPCWSTR>(function_address(wheel_hud));
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                                location, &handle)) {
            debug_log("[gamepad] Failed to pin our dll. Bailing.");
            return false;
        }
        pinned = true;
    }

    if (!active->input().install_hooks()) {
        debug_log("[gamepad] Could not install the wheel input hooks.");
        return false;
    }
    stock_hud.store(wheel.stock_hud, std::memory_order_release);
    if (!slot.install()) {
        if (!active->input().uninstall_hooks()) {
            debug_log("[gamepad] Could not restore all input slots after HUD installation failed.");
        }
        debug_log("[gamepad] Could not install the wheel HUD hook.");
        return false;
    }
    preview::capture::install(engine);
    active_wheel = active.release();
    active_wheel->input().activate_hooks();
    hook_lifetime.activate();
    char message[128]{};
    std::snprintf(message, sizeof message, "[gamepad] Wheel HUD hook installed for %s.", engine.build_name());
    debug_log(message);
    return true;
}

void finish_wheel_hook_teardown() noexcept {
    std::unique_ptr<ActiveWheel> retired;
    {
        const std::lock_guard lock{hook_mutex};
        if (!hook_lifetime.begin_cleanup()) {
            return;
        }
        retired.reset(std::exchange(active_wheel, nullptr));
    }

    const auto slot = hud_slot(WheelAddresses::resolve(retired->engine()));
    bool restored = retired->teardown();
    retired.reset();
    switch (slot.restore()) {
    case Restore::Restored:
        debug_log("[gamepad] Original wheel HUD slot restored.");
        break;
    case Restore::NotOwned:
        break;
    case Restore::Failed:
        debug_log("[gamepad] Could not restore the wheel HUD slot. Forwarding to the game.");
        restored = false;
        break;
    }
    debug_log(restored ? "[gamepad] Wheel script module detached."
                       : "[gamepad] Wheel script module could not restore every slot.");
    std::unique_ptr<ActiveWheel> next;
    {
        const std::lock_guard lock{hook_mutex};
        hook_lifetime.finish_cleanup();
        next.reset(std::exchange(pending_wheel, nullptr));
        if (next && !install_ready_wheel(next)) {
            debug_log("[gamepad] Could not install the queued wheel hook. Using the stock HUD.");
        }
    }
}

}

bool attach_wheel_module(void* script_manager, void* allocator) {
    std::unique_ptr<ActiveWheel> next;
    std::unique_lock lock{hook_mutex};
    if (!hook_lifetime.active() && !pending_wheel) {
        // The proxy must still be live when we prepare the wheel, which can call Dark.
        lock.unlock();
        next = prepare_wheel(script_manager, allocator);
        lock.lock();
        if (!hook_lifetime.active() && !pending_wheel) {
            if (!next) {
                return false;
            }
            if (!hook_lifetime.can_install()) {
                pending_wheel = next.release();
                debug_log("[gamepad] Wheel hook queued until the previous hook finishes teardown.");
            } else if (!install_ready_wheel(next)) {
                return false;
            }
        }
    }
    ++module_users;
    return true;
}

void detach_wheel_module() noexcept {
    std::unique_ptr<ActiveWheel> cancelled;
    {
        const std::lock_guard lock{hook_mutex};
        if (--module_users != 0) {
            return;
        }
        cancelled.reset(std::exchange(pending_wheel, nullptr));
        if (hook_lifetime.active()) {
            active_wheel->input().stop_accepting_input();
            hook_lifetime.retire();
        }
    }
    finish_wheel_hook_teardown();
}

}
