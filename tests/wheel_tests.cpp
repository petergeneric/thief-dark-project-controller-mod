#include "gamepad_chords.hpp"
#include "legacy_button_edges.hpp"
#include "wheel.hpp"
#include "wheel_hook_lifetime.hpp"
#include "wheel_input_state.hpp"
#include "wheel_layout.hpp"

#include <algorithm>
#include <cassert>
#include <iterator>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using namespace gamepad;
using namespace std::chrono_literals;
using enum InventoryKind;

constexpr Clock::time_point frame_time{};

template <class T>
concept CanView = requires(T&& session) { std::forward<T>(session).view(frame_time); };

template <class T, class Index = Wheel>
concept CanReadSlots = requires(T&& contents, Index index) { std::forward<T>(contents).slots(index); };

static_assert(CanView<WheelSession&> && CanView<const WheelSession&>);
static_assert(!CanView<WheelSession> && !CanView<const WheelSession>);
static_assert(!std::is_move_constructible_v<WheelSession> && !std::is_move_assignable_v<WheelSession>);
static_assert(!std::is_constructible_v<WheelSession, std::vector<InventoryEntry>, InputSample, PageIndices>);
static_assert(CanReadSlots<WheelContents&> && CanReadSlots<const WheelContents&>);
static_assert(!CanReadSlots<WheelContents> && !CanReadSlots<const WheelContents>);
static_assert(!CanReadSlots<const WheelContents&, std::size_t>);
static_assert(!std::is_constructible_v<WheelSession, WheelContents, InputSample, SlotCounts>);

InventoryEntry entry(int id, InventoryKind kind, WeaponClass weapon = {}, bool compass = false) {
    return {id, "test", {}, {}, kind, weapon, compass};
}

auto read_inventory(std::span<const InventoryEntry> source) {
    return [source](std::span<const std::int32_t> ids) {
        std::vector<InventoryEntry> entries;
        for (const auto id : ids) {
            const auto current = std::ranges::find(source, id, &InventoryEntry::object_id);
            assert(current != source.end());
            entries.push_back(*current);
        }
        return entries;
    };
}

WheelContents wheel_contents(std::span<const InventoryEntry> source) {
    std::vector<std::int32_t> ids;
    std::ranges::transform(source, std::back_inserter(ids), &InventoryEntry::object_id);
    InventoryLayout layout;
    assert(layout.refresh(ids, InventoryReadMode::AllEntries, read_inventory(source)));
    return layout.snapshot();
}

std::vector<std::optional<int>> object_ids(const WheelSession& session, Wheel wheel) {
    std::vector<std::optional<int>> ids;
    for (const auto& slot : session.view(frame_time).wheels[wheel]) {
        ids.push_back(slot ? std::optional{slot->object_id} : std::nullopt);
    }
    return ids;
}

std::vector<InventoryEntry> unknown_weapons(int count) {
    std::vector<InventoryEntry> weapons;
    for (int id = 1; id <= count; ++id) {
        weapons.push_back(entry(id, Weapon));
    }
    return weapons;
}

void promotes_compasses_and_preserves_pickup_order_within_each_group() {
    const std::array entries{entry(1, Carried),       entry(9, Loot),           entry(8, Item),
                             entry(4, Item),          entry(6, Item, {}, true), entry(7, Loot),
                             entry(3, Item, {}, true)};
    const WheelSession session{wheel_contents(entries), {}, {}};
    assert((object_ids(session, Wheel::Items) == std::vector<std::optional<int>>{6, 3, 8, 4, 9, 7}));
    assert((session.view(frame_time).slot_counts == SlotCounts{0, 9}));
    assert(session.view(frame_time).active_wheel == Wheel::Items);
}

void sequential_weapons_use_five_sectors_and_empty_wheels_use_zero() {
    const WheelSession empty{wheel_contents(std::array{entry(1, Carried)}), {}, {1, 2}};
    assert(empty.empty());
    assert(empty.view(frame_time).slot_counts == SlotCounts{});
    assert(empty.page() == PageIndices{});
    const WheelSession one{wheel_contents(std::array{entry(1, Weapon)}), {}, {}};
    assert(!one.empty());
    assert((one.view(frame_time).slot_counts == SlotCounts{5, 0}));
    assert(!one.view(frame_time).weapon_placeholders);
}

void preferred_variants_reserve_slots_and_demoted_weapons_fill_gaps() {
    const std::array classes{
        WeaponClass{WeaponSlot::Sword, false},     WeaponClass{},
        WeaponClass{WeaponSlot::Sword, true},      WeaponClass{WeaponSlot::Sword, true},
        WeaponClass{WeaponSlot::RopeArrow, false}, WeaponClass{},
        WeaponClass{WeaponSlot::RopeArrow, true},  WeaponClass{WeaponSlot::RopeArrow, true},
    };
    std::vector<InventoryEntry> weapons;
    int id = 1;
    for (const auto classification : classes) {
        weapons.push_back(entry(id++, Weapon, classification));
    }
    const WheelSession session{wheel_contents(weapons), {}, {}};
    assert((object_ids(session, Wheel::Weapons) ==
            std::vector<std::optional<int>>{4, 3, 8, 2, 1, 6, 5, 7, std::nullopt}));
    assert(session.view(frame_time).weapon_placeholders);
}

void reserved_weapons_join_the_first_page_before_overflow() {
    auto weapons = unknown_weapons(10);
    weapons.push_back(entry(11, Weapon, {WeaponSlot::GasArrow}));
    auto contents = wheel_contents(weapons);
    const WheelSession first{contents, {}, {}};
    const WheelSession next{std::move(contents), {}, {1, 0}};
    const auto page = first.view(frame_time).pages[Wheel::Weapons];
    assert(page.index == 0 && page.count == 2);
    assert(
        (object_ids(first, Wheel::Weapons) == std::vector<std::optional<int>>{1, 2, 3, 4, 5, 6, 7, 8, 11}));
    assert((object_ids(next, Wheel::Weapons) == std::vector<std::optional<int>>{9, 10}));
    assert((next.view(frame_time).slot_counts == SlotCounts{5, 0}));
}

void reopening_keeps_the_tracked_page_order_for_preferred_duplicates() {
    const WeaponClass preferred_sword{WeaponSlot::Sword, true};
    const std::array source{entry(1, Weapon, preferred_sword), entry(2, Weapon),
                            entry(3, Weapon, preferred_sword), entry(4, Item)};
    const auto read = read_inventory(source);
    const std::array first_ids{1, 2, 3};
    InventoryLayout layout;
    assert(layout.refresh(first_ids, InventoryReadMode::AllEntries, read));
    const WheelSession first{layout.snapshot(), {}, {}};
    const std::array same_ids{3, 2, 1};
    assert(layout.refresh(same_ids, InventoryReadMode::AllEntries, read));
    const WheelSession reopened{layout.snapshot(), {}, {}};
    const auto first_slots = object_ids(first, Wheel::Weapons);
    assert(first_slots[0] == 3 && first_slots[1] == 1 && first_slots[2] == 2);
    assert(object_ids(reopened, Wheel::Weapons) == first_slots);

    // Containment may change on the opening frame. Regroup the retained list once.
    const std::array after_ids{4, 3, 2, 1};
    assert(layout.refresh_with_pending_poll(after_ids, read));
    const WheelSession after_pickup{layout.snapshot(), {}, {}};
    const auto next_slots = object_ids(after_pickup, Wheel::Weapons);
    assert(next_slots[0] == 1 && next_slots[1] == 3 && next_slots[2] == 2);
}

void reopening_applies_membership_then_metadata_changes() {
    const WeaponClass preferred_sword{WeaponSlot::Sword, true};
    std::array source{entry(1, Weapon, preferred_sword), entry(2, Weapon, preferred_sword), entry(3, Loot),
                      entry(4, Item)};
    const auto read = read_inventory(source);
    const std::array first_ids{1, 2, 3};
    InventoryLayout layout;
    assert(layout.refresh(first_ids, InventoryReadMode::AllEntries, read));
    const WheelSession first{layout.snapshot(), {}, {}};
    assert(object_ids(first, Wheel::Weapons)[1] == 1);

    source[2].name = "New loot breakdown";
    const std::array ids{4, 3, 2, 1, 4};
    const std::array arrivals{4};
    const std::array expected_order{1, 2, 3, 4};
    int reads{};
    assert(layout.refresh_with_pending_poll(ids, [&](std::span<const std::int32_t> requested) {
        if (++reads == 1) {
            assert(std::ranges::equal(requested, arrivals));
        } else {
            assert(std::ranges::equal(requested, expected_order));
        }
        return read(requested);
    }));
    assert(reads == 2);

    const WheelSession reopened{layout.snapshot(), {}, {}};
    assert(object_ids(reopened, Wheel::Weapons) == object_ids(first, Wheel::Weapons));
    assert((object_ids(reopened, Wheel::Items) == std::vector<std::optional<int>>{4, 3}));
    assert(reopened.view(frame_time).wheels[Wheel::Items].back()->name == source[2].name);
}

void reopening_refreshes_classification_and_lantern_names() {
    std::array source{entry(1, Item), entry(2, Carried), entry(3, Item),
                      entry(4, Weapon, {WeaponSlot::Sword}), entry(5, Weapon, {WeaponSlot::Sword})};
    source[0].name = "Lantern (Off)";
    const auto read = read_inventory(source);
    const std::array ids{1, 2, 3, 4, 5};
    InventoryLayout layout;
    assert(layout.refresh(ids, InventoryReadMode::NewEntriesOnly, read));
    const WheelSession first{layout.snapshot(), {}, {}};
    assert((object_ids(first, Wheel::Items) == std::vector<std::optional<int>>{1, 3}));
    assert(first.view(frame_time).wheels[Wheel::Items].front()->name == "Lantern (Off)");
    assert(object_ids(first, Wheel::Weapons)[1] == 4);

    source[1].kind = Item;
    source[2].compass = true;
    source[4].weapon.preferred = true;
    assert(layout.refresh(ids, InventoryReadMode::AllEntries, read));
    const WheelSession reclassified{layout.snapshot(), {}, {}};
    assert((object_ids(reclassified, Wheel::Items) == std::vector<std::optional<int>>{3, 1, 2}));
    assert(object_ids(reclassified, Wheel::Weapons)[1] == 5);

    source[0].name = "Lantern (On)";
    assert(layout.refresh(ids, InventoryReadMode::AllEntries, read));
    const WheelSession renamed{layout.snapshot(), {}, {}};
    assert(renamed.view(frame_time).wheels[Wheel::Items][1]->name == "Lantern (On)");
}

void reopening_refreshes_generated_loot_and_regroups_weapons() {
    const WeaponClass preferred_sword{WeaponSlot::Sword, true};
    std::array source{entry(1, Weapon, preferred_sword), entry(2, Weapon, preferred_sword), entry(3, Loot)};
    source[2].name = "Or : 25\nGemmes : 0\nBiens : 0\nTotal : 25";
    const auto read = read_inventory(source);
    const std::array ids{1, 2, 3};
    InventoryLayout layout;
    assert(layout.refresh(ids, InventoryReadMode::AllEntries, read));
    const WheelSession first{layout.snapshot(), {}, {}};
    assert(object_ids(first, Wheel::Weapons)[1] == 1);
    assert(first.view(frame_time).wheels[Wheel::Items].front()->name ==
           "Or : 25\nGemmes : 0\nBiens : 0\nTotal : 25");

    source[0].stack_count = 2;
    assert(layout.refresh(ids, InventoryReadMode::AllEntries, read));
    const WheelSession recounted{layout.snapshot(), {}, {}};
    assert(object_ids(recounted, Wheel::Weapons)[1] == 1);
    assert(recounted.view(frame_time).wheels[Wheel::Weapons][1]->stack_count == 2);
    assert(!first.view(frame_time).wheels[Wheel::Weapons][1]->stack_count);

    source[2].name = "Or : 25\nGemmes : 50\nBiens : 0\nTotal : 75";
    assert(layout.refresh(ids, InventoryReadMode::AllEntries, read));
    const WheelSession renamed{layout.snapshot(), {}, {}};
    assert(object_ids(renamed, Wheel::Weapons)[1] == 2);
    assert(renamed.view(frame_time).wheels[Wheel::Items].front()->name ==
           "Or : 25\nGemmes : 50\nBiens : 0\nTotal : 75");
}

void stick_click_released_during_mouse_motion_can_turn_the_page_again() {
    WheelSession session{wheel_contents(unknown_weapons(10)), {}, {}};
    const WheelGeometry geometry{{}, {1920, 1080}};
    const InputSample click{.stick_clicks = {true, false}, .controller = true};
    const InputSample mouse{.mouse_delta = {10, 0}};
    auto click_with_mouse = mouse;
    click_with_mouse.stick_clicks = click.stick_clicks;
    session.update(geometry, click, frame_time);
    assert((session.page() == PageIndices{1, 0}));
    session.update(geometry, mouse, frame_time);
    session.update(geometry, click_with_mouse, frame_time);
    assert((session.page() == PageIndices{1, 0}));
    session.update(geometry, click, frame_time);
    assert(session.page() == PageIndices{});
}

void controller_aim_is_cleared_when_mouse_takes_over() {
    WheelSession session{wheel_contents(unknown_weapons(1)), InputSample{.controller = true}, {}};
    const WheelGeometry geometry{{}, {1920, 1080}};
    const InputSample aim{.sticks = {Point{0, 1}, Point{}}, .controller = true};
    const InputSample mouse{.mouse_delta = {10, 0}};
    assert(!session.view(frame_time).cursor);
    assert(session.update(geometry, aim, frame_time) == 1);
    assert(!session.view(frame_time).cursor);
    assert(!session.update(geometry, mouse, frame_time));
    assert(session.view(frame_time).cursor);
    assert(!session.update(geometry, InputSample{.controller = true}, frame_time));
    assert(!session.view(frame_time).cursor);
}

void neutral_stick_clears_the_highlight_at_the_frame_deadline() {
    const InputSample neutral{.controller = true};
    WheelSession session{wheel_contents(unknown_weapons(1)), neutral, {}};
    const WheelGeometry geometry{{}, {1920, 1080}};
    const InputSample aim{.sticks = {Point{0, 1}, Point{}}, .controller = true};
    const auto released = frame_time + 50ms;

    const auto first_sample = frame_time + 10ms;
    assert(session.view(first_sample).elapsed == 0ms);
    assert(session.update(geometry, aim, first_sample) == 1);
    assert(session.view(first_sample).elapsed == 0ms);
    assert(session.update(geometry, neutral, released) == 1);
    assert(session.update(geometry, neutral, released + 499ms) == 1);
    assert(session.view(released + 499ms).selection);
    const auto deadline = released + 500ms;
    assert(!session.update(geometry, neutral, deadline));
    const auto view = session.view(deadline);
    assert(!view.selection);
    assert(view.elapsed == deadline - first_sample);
}

void retiring_in_a_hud_callback_defers_cleanup_until_it_leaves() {
    WheelHookLifetime lifetime;
    assert(lifetime.can_install());
    lifetime.activate();
    assert(lifetime.enter_hud());
    assert(!lifetime.enter_hud());
    assert(!lifetime.leave_hud());
    assert(lifetime.enter_hud());

    lifetime.retire();
    assert(!lifetime.active());
    assert(!lifetime.enter_hud());
    assert(!lifetime.begin_cleanup());
    assert(!lifetime.can_install());

    assert(lifetime.leave_hud());
    assert(lifetime.begin_cleanup());
    assert(!lifetime.begin_cleanup());
    assert(!lifetime.can_install());
    lifetime.finish_cleanup();
    assert(lifetime.can_install());

    lifetime.activate();
    lifetime.retire();
    assert(lifetime.begin_cleanup());
    lifetime.finish_cleanup();
    assert(lifetime.can_install());
}

void reopening_a_receiver_invalidates_its_previous_input() {
    WheelInputState state;
    int receiver{};
    auto* wheel = &receiver;
    const auto previous = state.session_id(wheel);
    state.set_owner(wheel);
    state.set_selection(wheel, 21);
    state.add_motion(14, 0);

    state.note_opening(wheel, nullptr);
    assert(state.session_id(wheel) == previous);
    assert(state.owns(wheel));

    state.note_opening(wheel, wheel);
    assert(state.session_id(wheel) != previous);
    assert(!state.owns(wheel));
    assert(state.take_selection() == 0);
    assert(state.take_motion() == Point{});
}

void y_tap_survives_a_poll_before_its_queued_release() {
    YGesture y;
    const auto start = Clock::now();
    y.start(start);
    assert(!y.update(start + 399ms, [] { return false; }));
    assert(!y.update(start + 400ms, [] {
        assert(false);
        return true;
    }));
    assert(y.release(start + 400ms) == YAction::ToggleWeapon);
    assert(!y.release(start + 400ms));
}

void requires_the_left_stick_on_the_same_controller_before_the_face_button() {
    constexpr auto down = [] { return true; };
    constexpr auto up = [] { return false; };
    constexpr GamepadId pad = 41;
    constexpr GamepadId other_pad = 42;
    for (const auto& [face, action] :
         {std::pair{pad_face_up, BindingAction::Save}, std::pair{pad_face_right, BindingAction::Load}}) {
        GamepadChords chords;
        assert(chords.route({0, face, true, pad}, pad, true, down) == BindingAction::Forward);
        assert(chords.route({0, face, false, pad}, pad, true, down) == BindingAction::Forward);
        assert(chords.route({0, pad_left_stick, true, pad}, pad, true, down) == BindingAction::Forward);
        assert(chords.route({1, face, true, other_pad}, pad, true, down) == BindingAction::Forward);
        assert(chords.route({0, face, true, pad}, pad, true, down) == action);
        assert(chords.route({0, face, false, pad}, pad, true, down) == BindingAction::Consume);
        assert(chords.route({0, face, true, pad}, pad, true, down) == action);
        assert(chords.route({0, pad_left_stick, false, pad}, pad, false, up) == BindingAction::Forward);
        assert(chords.route({0, face, false, pad}, pad, false, up) == BindingAction::Consume);
        assert(chords.route({0, face, true, pad}, pad, true, up) == BindingAction::Forward);
    }
}

void rejects_wheel_paging_and_a_missed_stick_release() {
    GamepadChords chords;
    constexpr auto down = [] { return true; };
    constexpr auto up = [] { return false; };
    constexpr GamepadId pad = 41;
    chords.route({0, pad_left_stick, true, pad}, pad, false, down);
    assert(chords.route({0, pad_face_up, true, pad}, pad, true, down) == BindingAction::Forward);
    chords.route({0, pad_left_stick, true, pad}, pad, true, down);
    assert(chords.route({0, pad_face_right, true, pad}, pad, true, up) == BindingAction::Forward);
    assert(chords.route({0, pad_face_up, true, pad}, pad, true, down) == BindingAction::Forward);
}

void discards_shortcut_state_when_a_pad_replaces_slot_zero() {
    constexpr auto down = [] { return true; };
    constexpr GamepadId first = 41;
    constexpr GamepadId replacement = 42;

    GamepadChords before_poll;
    before_poll.route({0, pad_left_stick, true, first}, first, true, down);
    assert(before_poll.route({0, pad_face_right, true, replacement}, replacement, true, down) ==
           BindingAction::Forward);

    GamepadChords chords;
    chords.route({0, pad_left_stick, true, first}, first, true, down);
    assert(chords.route({0, pad_face_up, true, first}, first, true, down) == BindingAction::Save);
    assert(!chords.take_pending(replacement));
    assert(chords.route({0, pad_face_up, false, replacement}, replacement, true, down) ==
           BindingAction::Forward);
    assert(chords.route({0, pad_left_stick, true, first}, replacement, true, down) == BindingAction::Forward);
    assert(chords.route({0, pad_face_right, true, replacement}, replacement, true, down) ==
           BindingAction::Forward);

    chords.route({0, pad_left_stick, true, replacement}, replacement, true, down);
    assert(chords.route({0, pad_face_right, true, replacement}, replacement, true, down) ==
           BindingAction::Load);
    assert(chords.take_pending(replacement) == BindingAction::Load);
    assert(!chords.take_pending(replacement));
}

void attributes_legacy_edges_to_the_controller_that_changed_the_button() {
    LegacyButtonEdges edges;
    assert(!edges.take(pad_right_shoulder, true));
    edges.record({1, pad_right_shoulder, true});
    edges.record({0, pad_face_up, true, 41});
    const auto shoulder = edges.take(pad_right_shoulder, true);
    assert(shoulder && shoulder->controller == 1);
    assert(!edges.take(pad_right_shoulder, true));
    const auto face = edges.take(pad_face_up, true);
    assert(face && face->controller == 0 && face->device == 41);
}

void discards_unmatched_and_superseded_legacy_edges() {
    LegacyButtonEdges edges;
    edges.record({0, pad_face_up, true});
    edges.record({1, pad_face_up, false});
    assert(!edges.take(pad_face_up, true));
    assert(!edges.take(pad_face_up, false));
    edges.record({0, pad_face_up, true});
    edges.record({1, pad_face_up, true});
    const auto face = edges.take(pad_face_up, true);
    assert(face && face->controller == 1);
    edges.record({0, pad_face_right, true});
    edges.clear();
    assert(!edges.take(pad_face_right, true));
    edges.record({0, 999, true});
    assert(!edges.take(999, true));
}

void recovers_a_missing_legacy_release_after_one_update() {
    ReleaseFallback fallback;
    assert(!fallback.ready(true));
    assert(!fallback.ready(false));
    assert(fallback.ready(false));
    assert(!fallback.ready(false));

    assert(!fallback.ready(true));
    assert(!fallback.ready(false));
    fallback.clear();
    assert(!fallback.ready(false));
    assert(fallback.ready(false));
}

void y_tap_and_hold_fire_once_at_their_respective_boundaries() {
    YGesture y;
    const auto start = Clock::now();
    const auto before_hold = start + 399ms;
    const auto hold = start + 400ms;
    constexpr auto down = [] { return true; };
    y.start(start);
    assert(!y.update(before_hold, down));
    assert(y.release(before_hold) == YAction::ToggleWeapon);

    y.start(start);
    assert(y.update(hold, down));
    assert(!y.update(hold, down));
    assert(!y.release(hold));

    y.start(start);
    assert(y.release(hold) == YAction::ClearItem);
    assert(!y.update(hold, down));
}

void y_repeated_press_keeps_the_original_deadline_and_fires_once() {
    YGesture y;
    const auto start = Clock::now();
    const auto hold = start + 400ms;
    constexpr auto down = [] { return true; };
    y.start(start);
    y.start(start + 200ms);
    assert(y.update(hold, down));
    y.start(hold);
    assert(!y.update(hold + 400ms, down));
    assert(!y.release(hold + 400ms));

    y.start(hold);
    y.clear();
    assert(y.empty());
    assert(!y.release(hold));
}

}

int main() {
    promotes_compasses_and_preserves_pickup_order_within_each_group();
    sequential_weapons_use_five_sectors_and_empty_wheels_use_zero();
    preferred_variants_reserve_slots_and_demoted_weapons_fill_gaps();
    reserved_weapons_join_the_first_page_before_overflow();
    reopening_keeps_the_tracked_page_order_for_preferred_duplicates();
    reopening_applies_membership_then_metadata_changes();
    reopening_refreshes_classification_and_lantern_names();
    reopening_refreshes_generated_loot_and_regroups_weapons();
    stick_click_released_during_mouse_motion_can_turn_the_page_again();
    controller_aim_is_cleared_when_mouse_takes_over();
    neutral_stick_clears_the_highlight_at_the_frame_deadline();
    retiring_in_a_hud_callback_defers_cleanup_until_it_leaves();
    reopening_a_receiver_invalidates_its_previous_input();
    y_tap_survives_a_poll_before_its_queued_release();
    requires_the_left_stick_on_the_same_controller_before_the_face_button();
    rejects_wheel_paging_and_a_missed_stick_release();
    discards_shortcut_state_when_a_pad_replaces_slot_zero();
    attributes_legacy_edges_to_the_controller_that_changed_the_button();
    discards_unmatched_and_superseded_legacy_edges();
    recovers_a_missing_legacy_release_after_one_update();
    y_tap_and_hold_fire_once_at_their_respective_boundaries();
    y_repeated_press_keeps_the_original_deadline_and_fires_once();
}
