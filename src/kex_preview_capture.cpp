#include "kex_preview_capture.hpp"

#include "kex_preview_target.hpp"

#include "kex_dark_rvas.hpp"
#include "kex_hook.hpp"
#include "kex_preview_cache.hpp"
#include "native_mutex.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace gamepad::preview::capture {
namespace {

constexpr std::size_t event_count = 0xa4;
constexpr std::size_t event_array = 0x98;
constexpr std::size_t event_size = 0x88;
constexpr std::size_t event_view_index = 0x80;
constexpr std::size_t view_array = 0xb0;
constexpr std::size_t view_count = 0xbc;
constexpr std::size_t view_size = 0x2c;
constexpr std::size_t apply_view_slot = 0x48;
constexpr std::uint32_t overlay_pass = 2;

using EventIdentity = std::array<std::uint32_t, 5>;
using Message = std::array<char, 180>;

std::atomic<KexDarkRvas::SubmitModel*> stock_submit;
std::atomic<KexDarkRvas::DrawQueuedModel*> stock_draw_queued_model;
std::atomic<Address> model_renderer_address;
std::atomic<bool> reported;
std::atomic<bool> target_failure_reported;

struct Event {
    std::uint32_t index;
    EventIdentity identity;
    Preview preview;
};

struct ItemCapture {
    Preview preview;
    std::optional<Target> target;
};

struct Pass {
    KexDark engine;
    kex::Renderer renderer;
    Size viewport;
    DWORD thread;
};

Address event_address(Address renderer, std::uint32_t index) noexcept {
    const auto total = read<std::uint32_t>(renderer + event_count);
    const auto array = read<Address>(renderer + event_array);
    return array && index < total && total <= 1'000'000 ? array + index * event_size : 0;
}

std::optional<EventIdentity> event_identity(Address renderer, std::uint32_t index) noexcept {
    const auto address = event_address(renderer, index);
    if (!address) {
        return std::nullopt;
    }
    // The scene can reuse event indices, so compare the initialised fields.
    return EventIdentity{read<std::uint32_t>(address), read<std::uint32_t>(address + 4),
                         read<std::uint32_t>(address + 0x10), read<std::uint32_t>(address + 0x18),
                         read<std::uint32_t>(address + 0x7c)};
}

class LocalView {
  public:
    static std::optional<LocalView> rebase(KexDark engine, Address renderer, const Event& event,
                                           std::uint32_t scale) noexcept {
        const auto scene = read<Address>(renderer + 8);
        if (!scene || read<Address>(read<Address>(scene) + apply_view_slot) !=
                          engine.address(engine.rvas().apply_view)) {
            return std::nullopt;
        }
        const auto address = event_address(renderer, event.index);
        if (!address) {
            return std::nullopt;
        }
        const auto view = read<std::uint32_t>(address + event_view_index);
        const auto total = read<std::uint32_t>(renderer + view_count);
        const auto array = read<Address>(renderer + view_array);
        if (!array || view >= total) {
            return std::nullopt;
        }

        const auto rectangle = array + view * view_size;
        const auto original = read<ViewRectangles>(rectangle);
        const auto local = item_view(original, event.preview.bounds, scale);
        if (!local) {
            return std::nullopt;
        }
        return LocalView{rectangle, original, *local};
    }

    void draw(std::function_ref<void() const noexcept> native_draw) const noexcept {
        struct RestoreRectangles {
            Address address;
            ViewRectangles original;
            ~RestoreRectangles() { write(address, original); }
        } restore{address_, original_};
        write(address_, local_);
        native_draw();
    }

  private:
    LocalView(Address address, ViewRectangles original, ViewRectangles local) noexcept
        : address_{address}, original_{original}, local_{local} {}

    Address address_;
    ViewRectangles original_;
    ViewRectangles local_;
};

struct Capture {
    std::optional<Pass> pass;
    std::optional<kex::Renderer> failed_renderer;
    std::vector<Event> events;
    std::vector<ItemCapture> pending;
    Cache<Image> images;
    std::vector<Message> messages;

    void log(const char* action, Key key, Size size, const char* detail) noexcept {
        Message message{};
        std::snprintf(message.data(), message.size(), "[gamepad] Preview texture %s for item %d (%ux%u, %s)",
                      action, key.object, size[0], size[1], detail);
        try {
            messages.push_back(message);
        } catch (...) {
            debug_log(message.data());
        }
    }

    void reset(const char* reason) noexcept {
        pass.reset();
        events.clear();
        pending.clear();
        for (auto& [key, image] : images.drain()) {
            log("evict", key, image.dimensions, reason);
        }
    }

    void finish_pass() noexcept {
        for (auto& item : pending) {
            if (!item.target || std::ranges::any_of(events, [&](const Event& event) {
                    return event.preview == item.preview;
                })) {
                continue;
            }
            const auto key = item.preview.cache_key();
            try {
                if (const auto evicted = images.insert(key, std::move(*item.target).into_image())) {
                    const auto& [old, image] = *evicted;
                    log("evict", old, image.dimensions, old == key ? "preview replaced" : "LRU capacity");
                }
            } catch (...) {
                log("cache allocation failed", key, key.size, "using native preview");
            }
        }
        pending.clear();
        events.clear();
    }

    CaptureOutcome render(const Pass& current, const Event& event, Address renderer, Address context,
                          std::function_ref<void() const noexcept> draw) noexcept {
        auto item = std::ranges::find(pending, event.preview, &ItemCapture::preview);
        const bool first = item == pending.end();
        if (first) {
            const auto key = event.preview.cache_key();
            const auto started = std::chrono::steady_clock::now();
            auto target =
                Target::create(current.engine, context, current.renderer, current.viewport, key.size);
            const auto milliseconds =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            std::array<char, 96> detail{};
            if (target) {
                std::snprintf(detail.data(), detail.size(), "%.2f ms", milliseconds);
                log("allocate", key, target->dimensions(), detail.data());
            } else if (!target_failure_reported.exchange(true, std::memory_order_relaxed)) {
                std::snprintf(detail.data(), detail.size(), "requested bounds, %.2f ms, using native preview",
                              milliseconds);
                log("allocation failed", key, key.size, detail.data());
            }
            try {
                pending.push_back({event.preview, std::move(target)});
            } catch (...) {
                debug_log("[gamepad] Could not allocate preview capture state.");
                return CaptureOutcome::Skipped;
            }
            item = std::prev(pending.end());
        }

        if (!item->target) {
            return CaptureOutcome::Skipped;
        }
        const auto view = LocalView::rebase(current.engine, renderer, event, item->target->scale());
        const auto local_draw = [&]() noexcept { view->draw(draw); };
        const auto result =
            view ? item->target->capture(context, first, local_draw) : CaptureOutcome::Skipped;
        if (result != CaptureOutcome::Captured) {
            item->target.reset();
        }
        return result;
    }
};

NativeMutex capture_mutex;
// Allocate and free this during hook installation and removal, avoiding resource
// release by static destructors during DLL process detach.
Capture* capture_state{};
std::optional<std::array<Slot, 2>> attempted_slots;
// Pass IDs must stay unique across missions, even when capture state is replaced.
std::size_t capture_generation{};

void submit_model(Address renderer, Address model, Address material, std::uint32_t group, float scale,
                  std::uint32_t flags, Address transform, Address view) noexcept;
void draw_queued_model(Address renderer, Address context, std::uint32_t index, std::uint32_t pass) noexcept;

std::array<Slot, 2> slots(KexDark engine) noexcept {
    const auto& rvas = engine.rvas();
    return {{
        Slot::for_callback(engine, rvas.draw_queued_model_slot, rvas.draw_queued_model, draw_queued_model),
        Slot::for_callback(engine, rvas.submit_slot, rvas.submit, submit_model),
    }};
}

std::optional<Pass> capture_pass(KexDark engine, const void* context, ScreenRect viewport) noexcept {
    if (!attempted_slots || !std::ranges::all_of(*attempted_slots, &Slot::installed) ||
        read<Address>(address_of(context)) != engine.address(engine.rvas().vk_context_vtable) ||
        viewport.x != 0 || viewport.y != 0 ||
        !(viewport.width >= 1 && viewport.width <= 8192 && viewport.height >= 1 && viewport.height <= 8192)) {
        return std::nullopt;
    }
    if (const auto renderer = kex::Renderer::current(engine)) {
        return Pass{engine,
                    *renderer,
                    {static_cast<std::uint32_t>(viewport.width), static_cast<std::uint32_t>(viewport.height)},
                    GetCurrentThreadId()};
    }
    return std::nullopt;
}

void report(std::span<const Message> messages, LogSink log) noexcept {
    for (const auto& message : messages) {
        log(message.data());
    }
}

struct Candidate {
    Preview preview;
    std::size_t generation;
};

std::optional<Candidate> candidate(DWORD thread) noexcept {
    const std::unique_lock lock{capture_mutex, std::try_to_lock};
    if (!lock || !capture_state || !capture_state->pass || capture_state->pass->thread != thread) {
        return std::nullopt;
    }
    const auto& pass = *capture_state->pass;
    if (const auto preview = model_on_current_canvas(pass.engine)) {
        const auto [left, top, right, bottom] = preview->bounds;
        const auto [width, height] = pass.viewport;
        if (left >= 0 && top >= 0 && right > left && bottom > top &&
            static_cast<std::uint32_t>(right) <= width && static_cast<std::uint32_t>(bottom) <= height) {
            return Candidate{*preview, capture_generation};
        }
    }
    return std::nullopt;
}

void submit_model(Address renderer, Address model, Address material, std::uint32_t group, float scale,
                  std::uint32_t flags, Address transform, Address view) noexcept {
    const auto stock = stock_submit.load(std::memory_order_acquire);
    const auto draw = [&]() noexcept {
        stock(renderer, model, material, group, scale, flags, transform, view);
    };
    if (renderer != model_renderer_address.load(std::memory_order_acquire)) {
        draw();
        return;
    }
    const auto thread = GetCurrentThreadId();
    const auto model_event = candidate(thread);
    if (!model_event) {
        draw();
        return;
    }
    const auto index = read<std::uint32_t>(renderer + event_count);
    draw();
    const std::unique_lock lock{capture_mutex, std::try_to_lock};
    if (lock && capture_state && capture_generation == model_event->generation && index < 1'000'000 &&
        index + 1 == read<std::uint32_t>(renderer + event_count)) {
        if (const auto identity = event_identity(renderer, index)) {
            try {
                capture_state->events.push_back({index, *identity, model_event->preview});
            } catch (...) {
                debug_log("[gamepad] Could not track the preview event.");
            }
        }
    }
}

void draw_queued_model(Address renderer, Address context, std::uint32_t index, std::uint32_t pass) noexcept {
    const auto stock = stock_draw_queued_model.load(std::memory_order_acquire);
    const auto draw = [&]() noexcept { stock(renderer, context, index, pass); };
    if (pass == overlay_pass && renderer == model_renderer_address.load(std::memory_order_acquire)) {
        const std::unique_lock lock{capture_mutex, std::try_to_lock};
        if (lock && capture_state && capture_state->pass &&
            capture_state->pass->thread == GetCurrentThreadId()) {
            const auto identity = event_identity(renderer, index);
            const auto position = std::ranges::find_if(capture_state->events, [&](const Event& event) {
                return event.index == index && identity == event.identity;
            });
            if (position != capture_state->events.end()) {
                const auto event = *position;
                capture_state->events.erase(position);
                switch (capture_state->render(*capture_state->pass, event, renderer, context, draw)) {
                case CaptureOutcome::Skipped:
                    break;
                case CaptureOutcome::Captured:
                    if (!reported.exchange(true, std::memory_order_relaxed)) {
                        debug_log("[gamepad] Vulkan inventory model captured for HUD compositing.");
                    }
                    return;
                case CaptureOutcome::RestoreFailed:
                    capture_state->failed_renderer = capture_state->pass->renderer;
                    ++capture_generation;
                    capture_state->reset("framebuffer restore failed");
                    debug_log("[gamepad] Vulkan preview framebuffer restore failed.");
                    return;
                }
            }
        }
    }
    draw();
}

}

void install(KexDark engine) noexcept {
    const std::lock_guard lock{capture_mutex};
    if (capture_state) {
        return;
    }
    const auto native_slots = slots(engine);
    if (!Slot::mapped_in(engine, native_slots)) {
        return;
    }

    std::unique_ptr<Capture> state;
    try {
        state = std::make_unique<Capture>();
    } catch (...) {
        debug_log("[gamepad] Could not allocate the preview cache.");
        return;
    }

    // A slot may dispatch immediately after the swap, including during rollback.
    stock_submit.store(engine.function(engine.rvas().submit), std::memory_order_release);
    stock_draw_queued_model.store(engine.function(engine.rvas().draw_queued_model),
                                  std::memory_order_release);
    model_renderer_address.store(engine.address(engine.rvas().model_renderer), std::memory_order_release);
    attempted_slots = native_slots;
    if (Slot::install_all(*attempted_slots)) {
        ++capture_generation;
        capture_state = state.release();
    }
}

bool uninstall(LogSink log) noexcept {
    std::unique_ptr<Capture> retired;
    bool restored = true;
    {
        const std::lock_guard lock{capture_mutex};
        ++capture_generation;
        retired.reset(std::exchange(capture_state, nullptr));
        if (attempted_slots) {
            restored = Slot::restore_all(*attempted_slots);
            if (restored) {
                attempted_slots.reset();
            }
        }
    }
    if (retired) {
        retired->reset("module teardown");
        report(retired->messages, log);
    }
    return restored;
}

void reset_session(const char* reason, LogSink log) noexcept {
    std::vector<Message> messages;
    {
        const std::lock_guard lock{capture_mutex};
        if (!capture_state) {
            return;
        }
        ++capture_generation;
        capture_state->reset(reason);
        messages.swap(capture_state->messages);
    }
    report(messages, log);
}

bool begin_hud(KexDark engine, void* context, ScreenRect viewport, LogSink log) noexcept {
    bool active{};
    std::vector<Message> messages;
    {
        const std::lock_guard lock{capture_mutex};
        if (!capture_state) {
            return false;
        }
        ++capture_generation;
        auto pass = capture_pass(engine, context, viewport);
        if (pass && capture_state->failed_renderer == pass->renderer) {
            pass.reset();
        } else if (pass) {
            capture_state->failed_renderer.reset();
        }
        const auto& previous = capture_state->pass;
        if (pass && previous && previous->renderer == pass->renderer &&
            previous->viewport == pass->viewport && previous->thread == pass->thread) {
            capture_state->finish_pass();
        } else {
            capture_state->reset("preview context changed");
        }
        capture_state->pass = pass;
        active = pass.has_value();
        messages.swap(capture_state->messages);
    }
    report(messages, log);
    return active;
}

std::optional<Image> lookup(Key key) noexcept {
    const std::unique_lock lock{capture_mutex, std::try_to_lock};
    if (lock && capture_state) {
        if (const auto* image = capture_state->images.get(key)) {
            return *image;
        }
    }
    return std::nullopt;
}

}
