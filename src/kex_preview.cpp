#include "kex_preview.hpp"

#include "kex_dark_rvas.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>

namespace gamepad::preview {
namespace {

constexpr std::int32_t wheel_key_prefix = 0x57500000;
constexpr std::uint32_t dimmed_flag = 0x08;
constexpr std::size_t state_flags_offset = 0x28;
constexpr std::uint16_t bitmap_resource = 0x0100;
constexpr std::uint16_t model_resource = 0x0200;
constexpr auto reported = std::numeric_limits<std::uint32_t>::max();
std::atomic<std::uint32_t> preview_report;

struct PreviewRecord {
    Address state;
    Rect current_rect;
    std::uint32_t started;
    Rect target_rect;
    std::uint32_t until;
    Rect clip_rect;
    std::uint32_t flags;
    std::int32_t object;
    std::int32_t key;
    std::int32_t angle;
};

static_assert(sizeof(PreviewRecord) == 0x38);
static_assert(offsetof(PreviewRecord, target_rect) == 0x14);
static_assert(offsetof(PreviewRecord, flags) == 0x28);
static_assert(offsetof(PreviewRecord, object) == 0x2c);
static_assert(offsetof(PreviewRecord, key) == 0x30);
static_assert(count <= std::numeric_limits<std::uint32_t>::digits);

Address record_at(KexDark engine, std::size_t index) noexcept {
    return engine.address(engine.rvas().preview_records) + index * sizeof(PreviewRecord);
}

bool belongs_to_wheel(const PreviewRecord& record) noexcept {
    return record.object && (record.key & ~0xffff) == wheel_key_prefix;
}

std::uint16_t resource_flags(Address state) noexcept {
    return read<std::uint16_t>(state + state_flags_offset) & (bitmap_resource | model_resource);
}

void clear_record(KexDark engine, Address address) noexcept {
    if (const auto state = read<Address>(address)) {
        // The native release handles states queued for deferred work.
        engine.function(engine.rvas().free_preview_state)(state);
    }
    PreviewRecord empty{};
    empty.current_rect = {1, 1, -1, -1};
    write(address, empty);
}

void clear_stale(KexDark engine, std::uint32_t submitted) noexcept {
    for (std::size_t i = 0; i < count; ++i) {
        const auto address = record_at(engine, i);
        if (!(submitted & (1u << i)) && belongs_to_wheel(read<PreviewRecord>(address))) {
            clear_record(engine, address);
        }
    }
}

void report_previous_frame(KexDark engine) noexcept {
    const auto submitted = preview_report.load(std::memory_order_relaxed);
    if (!submitted || submitted == reported) {
        return;
    }
    preview_report.store(reported, std::memory_order_relaxed);
    unsigned queued{}, materialised{}, resources{};
    for (std::size_t i = 0; i < count; ++i) {
        const auto record = read<PreviewRecord>(record_at(engine, i));
        if (!belongs_to_wheel(record)) {
            continue;
        }
        ++queued;
        if (record.state) {
            ++materialised;
            if (resource_flags(record.state)) {
                ++resources;
            }
        }
    }
    std::array<char, 180> message{};
    std::snprintf(
        message.data(), message.size(),
        "[gamepad] Native previews: %u submitted, %u queued, %u materialised, %u with image or model.",
        submitted, queued, materialised, resources);
    debug_log(message.data());
}

}

bool ready(KexDark engine) noexcept {
    const auto& rvas = engine.rvas();
    return engine.get(rvas.current_dark_canvas) && engine.get(rvas.inventory_command_cell);
}

std::optional<Preview> Preview::make(std::int32_t object, std::int32_t key, ScreenRect rect,
                                     bool dimmed) noexcept {
    if (!object || key < 0 || key > std::numeric_limits<std::uint16_t>::max()) {
        return std::nullopt;
    }
    const auto [x, y, width, height] = rect;
    const std::array rounded{std::round(x), std::round(y), std::round(x + width), std::round(y + height)};
    if (!std::ranges::all_of(
            rounded,
            [](float edge) { return edge >= 0 && edge <= std::numeric_limits<std::int16_t>::max(); }) ||
        rounded[0] >= rounded[2] || rounded[1] >= rounded[3]) {
        return std::nullopt;
    }
    Rect bounds;
    std::ranges::transform(rounded, bounds.begin(),
                           [](float edge) { return static_cast<std::int16_t>(edge); });
    return Preview{object, wheel_key_prefix | key, bounds, dimmed};
}

Key Preview::cache_key() const noexcept {
    const auto [left, top, right, bottom] = bounds;
    return {
        object, {static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top)}, dimmed};
}

std::optional<Preview> model_on_current_canvas(KexDark engine) noexcept {
    const auto canvas = engine.get(engine.rvas().current_dark_canvas);
    if (!canvas) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto record = read<PreviewRecord>(record_at(engine, i));
        if (belongs_to_wheel(record) && record.state && record.state + 0x38 == canvas &&
            resource_flags(record.state) == model_resource) {
            return Preview{record.object, record.key, record.current_rect, (record.flags & dimmed_flag) != 0};
        }
    }
    return std::nullopt;
}

void clear_wheel_previews(KexDark engine) noexcept {
    clear_stale(engine, 0);
    preview_report.store(0, std::memory_order_relaxed);
}

Frame::Frame(KexDark engine) noexcept : engine_{engine} {
    report_previous_frame(engine_);
}

Frame::~Frame() {
    clear_stale(engine_, submitted_);
    if (submitted_) {
        std::uint32_t unset{};
        preview_report.compare_exchange_strong(unset, static_cast<std::uint32_t>(std::popcount(submitted_)),
                                               std::memory_order_relaxed);
    }
}

NativePreview Frame::submit(Preview preview) noexcept {
    const auto [object, key, bounds, dimmed] = preview;
    std::size_t index = count;
    std::size_t first_empty = count;
    for (std::size_t i = 0; i < count; ++i) {
        const auto address = record_at(engine_, i);
        const auto record = read<PreviewRecord>(address);
        if (!record.object) {
            first_empty = std::min(first_empty, i);
        } else if (record.key == key) {
            if (record.object == object) {
                index = i;
            } else {
                clear_record(engine_, address);
                first_empty = std::min(first_empty, i);
            }
            break;
        }
    }
    if (index == count) {
        index = first_empty;
        if (index == count) {
            return NativePreview::Unavailable;
        }
        const auto [left, top, right, bottom] = bounds;
        engine_.function(engine_.rvas().prepare_preview_object)(object);
        engine_.function(engine_.rvas().request_preview)(object, key, 1, (left + right) * 0.5f,
                                                         (top + bottom) * 0.5f);
    }

    const auto address = record_at(engine_, index);
    auto record = read<PreviewRecord>(address);
    if (record.object != object || record.key != key) {
        return NativePreview::Unavailable;
    }
    record.target_rect = bounds;
    record.current_rect = bounds;
    record.started = 0;
    record.until = 0;
    // Use the stock lighting without idle rotation.
    record.flags = 0x41 | (dimmed ? dimmed_flag : 0);
    write(address, record);
    submitted_ |= 1u << index;

    // Kex defers the draw, so keep the request alive until then.
    if (!record.state) {
        return NativePreview::Pending;
    }
    return resource_flags(record.state) ? NativePreview::Drawable : NativePreview::Unavailable;
}

}
