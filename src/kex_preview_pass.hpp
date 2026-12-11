#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace gamepad::preview {

// A pass owns its queued events and temporary targets until it is completed or discarded.
template <typename Context, typename Event, typename Item> class CapturePass {
  public:
    explicit CapturePass(Context context) : context{std::move(context)} {}

    void track(Event event) { events_.push_back(std::move(event)); }

    template <typename Identity> std::optional<Event> take(std::uint32_t index, const Identity& identity) {
        const auto position = std::ranges::find_if(
            events_, [&](const Event& event) { return event.index == index && identity == event.identity; });
        if (position == events_.end()) {
            return std::nullopt;
        }
        auto event = std::move(*position);
        events_.erase(position);
        return event;
    }

    template <typename Preview> Item* find(const Preview& preview) noexcept {
        const auto item = std::ranges::find(pending_, preview, &Item::preview);
        return item == pending_.end() ? nullptr : &*item;
    }

    Item& add(Item item) {
        pending_.push_back(std::move(item));
        return pending_.back();
    }

    template <typename Complete> void finish(Complete complete) {
        for (auto& item : pending_) {
            if (item.target && !std::ranges::any_of(events_, [&](const Event& event) {
                    return event.preview == item.preview;
                })) {
                complete(item);
            }
        }
        pending_.clear();
        events_.clear();
    }

    Context context;

  private:
    std::vector<Event> events_;
    std::vector<Item> pending_;
};

}
