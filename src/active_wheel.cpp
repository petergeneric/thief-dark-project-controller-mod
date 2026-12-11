#include "active_wheel.hpp"

#include "kex_preview_capture.hpp"
#include "wheel_hook_lifetime.hpp"
#include "wheel_ui.hpp"

namespace gamepad {
namespace {

constexpr double hold_delay_seconds = 0.5;

}

ActiveWheel::ActiveWheel(KexDark engine, InventoryService inventory,
                         dark::ComRef<dark::IDebugService> debug_service,
                         std::unique_ptr<WheelInput> input) noexcept
    : engine_{engine}, tick_{engine.function(engine.rvas().hud_tick)}, inventory_{std::move(inventory)},
      debug_service_{std::move(debug_service)}, input_{std::move(input)}, effects_{engine} {
}

void ActiveWheel::log(const char* message) const noexcept {
    if (!dark::script_log(debug_service_, message)) {
        debug_log(message);
    }
}

bool ActiveWheel::teardown() noexcept {
    bool restored = input_->uninstall_hooks();
    finish_session();
    restored &= preview::capture::uninstall(logger());
    effects_.evict_textures("module teardown", logger());
    return restored;
}

void ActiveWheel::finish_session() noexcept {
    if (session_) {
        session_.reset();
        preview::capture::reset_session("wheel closed", logger());
        preview::clear_wheel_previews(engine_);
        effects_.retry_missing_textures();
    }
    input_->set_owned_wheel(nullptr);
    update_speed(false);
}

HudResult ActiveWheel::handle_hud(void* native, void* context, bool open, const WheelHookLifetime& lifetime) {
    if (!lifetime.active() || !native_wheel::hud_enabled(engine_)) {
        return HudResult::UseStock;
    }
    if (!open || !(input_->immediate_opening(native) ||
                   engine_.get(engine_.rvas().wheel_elapsed) > hold_delay_seconds)) {
        inventory_.poll_changes();
        return HudResult::UseStock;
    }

    const auto session_id = input_->session_id(native);
    if (session_ && session_->id != session_id) {
        finish_session();
    }
    if (!lifetime.active()) {
        return HudResult::UseStock;
    }
    if (session_ || empty_session_id_ == session_id) {
        inventory_.poll_changes();
    }
    if (!lifetime.active() || empty_session_id_ == session_id) {
        return HudResult::UseStock;
    }

    // A ready opening refreshes both containment and metadata through the same snapshot.
    const auto frame = HudFrame::probe(engine_, context);
    if (!frame && !session_ && lifetime.active()) {
        inventory_.poll_changes();
    }
    if (!frame || !lifetime.active()) {
        return HudResult::UseStock;
    }

    if (!session_) {
        auto contents = inventory_.opening_snapshot();
        if (!contents) {
            log(contents.error());
            return HudResult::UseStock;
        }
        if (!lifetime.active()) {
            return HudResult::UseStock;
        }
        session_.emplace(session_id, std::move(*contents), input_->sample(native), page_);
        if (session_->session.empty()) {
            session_.reset();
            empty_session_id_ = session_id;
            return HudResult::UseStock;
        }
        input_->set_owned_wheel(native);
    }

    // Once the native tick starts, this frame cannot fall back through the stock tick.
    const auto log = logger();
    auto result = HudResult::UseStock;
    frame->draw(log, [&](HudCanvas& canvas) noexcept {
        if (!lifetime.active()) {
            return;
        }
        native_wheel::enable_input(native);
        result = HudResult::TickConsumed;
        tick_(native);
        if (!lifetime.active()) {
            return;
        }
        update_speed(true);
        if (!lifetime.active()) {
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
    return result;
}

void ActiveWheel::update_speed(bool open) noexcept {
    if (slowed_ == open) {
        return;
    }
    engine_.execute(CommandEngine::Kex, open ? "scale_sim_time 0.5" : "scale_sim_time 1.0");
    if (engine_.get(engine_.rvas().sim_time_scale) == (open ? 0.5f : 1.0f)) {
        slowed_ = open;
    }
}

}
