#include "wheel_input_state.hpp"

#include <cassert>

namespace {

using namespace gamepad;
using enum WheelCloseAction;

void classifies_owned_closes_by_binding_release() {
    const auto release = [] { return true; };
    const auto other_close = [] { return false; };
    assert(wheel_close_action(true, false, release) == Commit);
    assert(wheel_close_action(true, false, other_close) == Cancel);
}

void ignores_unconfirmed_and_unowned_closes_before_checking_the_release() {
    const auto check_release = [] {
        assert(false);
        return true;
    };
    assert(wheel_close_action(true, true, check_release) == Ignore);
    assert(wheel_close_action(false, false, check_release) == Ignore);
}

void closing_a_stale_receiver_preserves_the_current_highlight() {
    WheelInputState state;
    int live{};
    int stale{};
    state.set_owner(&live);
    state.set_selection(&live, 21);

    assert(!state.close_selection(&stale, Commit));
    assert(!state.close_selection(&live, Ignore));
    assert(state.owns(&live));

    assert(state.close_selection(&live, Commit) == 21);
    assert(!state.owns(&live));
    assert(!state.close_selection(&live, Commit));
}

void cancelling_clears_the_highlight_and_motion() {
    WheelInputState state;
    int wheel{};
    state.set_owner(&wheel);
    state.set_selection(&wheel, 21);
    state.add_motion(5, 2);

    assert(!state.close_selection(&wheel, Cancel));
    assert(!state.owns(&wheel));
    assert(state.take_selection() == 0);
    assert(state.take_motion() == Point{});
}

void closing_without_a_valid_selection_clears_ownership() {
    WheelInputState state;
    int wheel{};
    state.set_owner(&wheel);
    assert(!state.close_selection(&wheel, Commit));
    assert(!state.owns(&wheel));

    state.set_owner(&wheel);
    state.set_selection(&wheel, -1);
    assert(!state.close_selection(&wheel, Commit));
    assert(!state.owns(&wheel));
}

}

int main() {
    classifies_owned_closes_by_binding_release();
    ignores_unconfirmed_and_unowned_closes_before_checking_the_release();
    closing_a_stale_receiver_preserves_the_current_highlight();
    cancelling_clears_the_highlight_and_motion();
    closing_without_a_valid_selection_clears_ownership();
}
