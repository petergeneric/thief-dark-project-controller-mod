#pragma once

#include <atomic>

namespace gamepad {

class WheelHookLifetime {
  public:
    // Phase changes are serialised by the hook lock. The HUD also checks active() outside it.
    bool active() const noexcept {
        const auto phase = phase_.load();
        return phase == Phase::Ready || phase == Phase::InHud;
    }

    bool can_install() const noexcept { return phase_ == Phase::Inactive; }
    void activate() noexcept { phase_ = Phase::Ready; }

    bool enter_hud() noexcept {
        if (phase_ != Phase::Ready) {
            return false;
        }
        phase_ = Phase::InHud;
        return true;
    }

    bool leave_hud() noexcept {
        if (phase_ == Phase::Retiring) {
            phase_ = Phase::PendingCleanup;
            return true;
        }
        phase_ = Phase::Ready;
        return false;
    }

    void retire() noexcept { phase_ = phase_ == Phase::InHud ? Phase::Retiring : Phase::PendingCleanup; }

    bool begin_cleanup() noexcept {
        if (phase_ != Phase::PendingCleanup) {
            return false;
        }
        phase_ = Phase::Cleaning;
        return true;
    }

    void finish_cleanup() noexcept { phase_ = Phase::Inactive; }

  private:
    enum class Phase { Inactive, Ready, InHud, Retiring, PendingCleanup, Cleaning };
    std::atomic<Phase> phase_{Phase::Inactive};
};

}
