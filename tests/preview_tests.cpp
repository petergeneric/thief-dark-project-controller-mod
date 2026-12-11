#include "kex_preview_cache.hpp"
#include "kex_preview_pass.hpp"

#include <cassert>
#include <limits>
#include <memory>
#include <vector>

namespace {

using namespace gamepad::preview;

Key key(std::int32_t object) {
    return {object, {96, 96}, false};
}

void evicts_the_least_recently_used_item() {
    Cache<int> cache;
    for (std::int32_t id = 0; id < 64; ++id) {
        cache.insert(key(id), id);
    }
    assert(cache.get(key(0)) && *cache.get(key(0)) == 0);
    const auto evicted = cache.insert(key(64), 64);
    assert(evicted && evicted->first == key(1) && evicted->second == 1);
    assert(!cache.get(key(1)));
    assert(cache.get(key(0)) && *cache.get(key(0)) == 0);
    assert(cache.get(key(64)) && *cache.get(key(64)) == 64);
    assert(cache.drain().size() == Cache<int>::capacity);
}

void retains_size_and_lighting_variants_and_replaces_only_an_exact_match() {
    Cache<int> cache;
    const auto bright = key(1);
    auto dimmed = bright;
    dimmed.dimmed = true;
    auto resized = bright;
    resized.size = {120, 120};

    assert(!cache.insert(dimmed, 1));
    assert(!cache.get(bright));
    assert(!cache.insert(bright, 2));
    const auto* reused = cache.get(dimmed);
    assert(reused && *reused == 1);

    assert(!cache.get(resized));
    assert(!cache.insert(resized, 3));
    const auto replaced = cache.insert(bright, 4);
    assert(replaced && replaced->first == bright && replaced->second == 2);
    const auto* updated = cache.get(bright);
    assert(updated && *updated == 4);
    const auto* retained_dimmed = cache.get(dimmed);
    const auto* retained_resized = cache.get(resized);
    assert(retained_dimmed && *retained_dimmed == 1);
    assert(retained_resized && *retained_resized == 3);
    assert(cache.drain().size() == 3);
    assert(!cache.get(dimmed));
    assert(!cache.insert(dimmed, 5));
    const auto* reinserted = cache.get(dimmed);
    assert(reinserted && *reinserted == 5);
}

struct TestEvent {
    std::uint32_t index;
    int identity;
    int preview;
};

struct TestItem {
    int preview;
    std::unique_ptr<int> target;
};

using TestPass = CapturePass<int, TestEvent, TestItem>;

void completes_only_items_with_all_events_drawn() {
    TestPass pass{1};
    pass.track({1, 10, 1});
    pass.track({2, 20, 1});
    pass.track({3, 30, 2});
    pass.add({1, std::make_unique<int>(11)});
    pass.add({2, std::make_unique<int>(22)});
    pass.add({3, nullptr});
    assert(!pass.take(1, std::optional{99}));
    assert(pass.take(1, std::optional{10}));
    assert(pass.take(3, std::optional{30}));
    std::vector<int> completed;
    pass.finish([&](TestItem& item) { completed.push_back(*item.target); });
    assert((completed == std::vector{22}));
    assert(!pass.take(2, std::optional{20}));
    assert(!pass.find(1));
    pass.finish([&](TestItem&) { assert(false); });
}

void discarding_a_pass_releases_its_targets_without_completing() {
    std::weak_ptr<int> target;
    struct SharedItem {
        int preview;
        std::shared_ptr<int> target;
    };
    {
        CapturePass<int, TestEvent, SharedItem> pass{1};
        auto resource = std::make_shared<int>(42);
        target = resource;
        pass.add({1, std::move(resource)});
        pass.track({1, 10, 1});
    }
    assert(target.expired());
}

void rebases_and_scales_item_bounds() {
    const Rect bounds{640, 340, 736, 428};
    const ViewRectangles original{Rect{632, 333, 741, 435}, Rect{630, 350, 750, 420}};
    assert(
        (item_view(original, bounds, 2) == ViewRectangles{Rect{-16, -14, 202, 190}, Rect{0, 20, 192, 160}}));
    assert(!item_view({bounds, Rect{0, 0, 100, 100}}, bounds, 2));
}

void uses_the_whole_item_when_clipping_is_disabled() {
    const Rect bounds{640, 340, 736, 428};
    const Rect full{0, 0, 192, 176};
    assert((item_view({bounds, Rect{1, 1, -1, -1}}, bounds, 2) == ViewRectangles{full, full}));
}

void rejects_view_coordinates_that_cannot_be_represented() {
    const Rect bounds{0, 0, 80, 80};
    const Rect large{0, 0, std::numeric_limits<std::int16_t>::max(), 80};
    assert(!item_view({large, bounds}, bounds, 2));
}

}

int main() {
    evicts_the_least_recently_used_item();
    retains_size_and_lighting_variants_and_replaces_only_an_exact_match();
    completes_only_items_with_all_events_drawn();
    discarding_a_pass_releases_its_targets_without_completing();
    rebases_and_scales_item_bounds();
    uses_the_whole_item_when_clipping_is_disabled();
    rejects_view_coordinates_that_cannot_be_represented();
}
