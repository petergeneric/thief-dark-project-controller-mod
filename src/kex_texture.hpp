#pragma once

#include "diagnostics.hpp"
#include "geometry.hpp"
#include "kex_dark_rvas.hpp"

#include <expected>
#include <limits>

namespace gamepad::kex {

struct Sampler {
    float min_lod;
    float max_lod;
    std::uint32_t flags;
    constexpr explicit Sampler(std::uint32_t bits) noexcept
        : min_lod{0}, max_lod{std::numeric_limits<float>::max()}, flags{bits} {}
};
static_assert(sizeof(Sampler) == 12);

struct Renderer {
    Address state;
    Address device;
    Address texture_vtable;

    static std::optional<Renderer> current(KexDark engine) noexcept;
    bool matches(Address texture) const noexcept;
    bool operator==(const Renderer&) const noexcept = default;
};

// Owns an intrusive reference to a Kex resource.
class ResourceRef {
  public:
    static ResourceRef adopt(Address raw, KexDark engine, Renderer renderer) noexcept;
    static ResourceRef retain(Address raw, KexDark engine, Renderer renderer) noexcept;

    ~ResourceRef();
    ResourceRef(ResourceRef&& other) noexcept;
    ResourceRef& operator=(ResourceRef&& other) noexcept;
    ResourceRef(const ResourceRef&) = delete;
    ResourceRef& operator=(const ResourceRef&) = delete;

    Address raw() const noexcept { return raw_; }
    Address raw_for(Renderer renderer) const noexcept { return renderer == renderer_ ? raw_ : 0; }

  private:
    ResourceRef(Address raw, KexDark engine, Renderer renderer, Address vtable) noexcept
        : raw_{raw}, engine_{engine}, renderer_{renderer}, vtable_{vtable} {}
    void reset() noexcept;
    volatile LONG* references() const noexcept;

    Address raw_;
    KexDark engine_;
    Renderer renderer_;
    Address vtable_;
};

class TextureLoader {
  public:
    explicit TextureLoader(KexDark engine) noexcept;
    std::expected<ResourceRef, const char*> load(Renderer renderer, const char* path,
                                                 Size size) const noexcept;

  private:
    KexDark engine_;
    KexDarkRvas::LoadTexture* load_;
};

class TextureSlot {
  public:
    void load(TextureLoader loader, Renderer renderer, const char* path, Size size, LogSink log) noexcept;
    void evict(const char* path, const char* reason, LogSink log) noexcept;
    const ResourceRef* get() const noexcept { return texture_ ? &*texture_ : nullptr; }
    void retry_on_next_opening() noexcept { failed_ = false; }

  private:
    std::optional<ResourceRef> texture_;
    bool failed_{};
};

}
