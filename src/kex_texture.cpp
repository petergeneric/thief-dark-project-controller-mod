#include "kex_texture.hpp"

#include <chrono>
#include <cstdio>
#include <utility>

namespace gamepad::kex {
namespace {

constexpr Sampler wheel_sampler{0x1279};
using DestroyResource = void (*)(Address, std::uint32_t);

}

std::optional<Renderer> Renderer::current(KexDark engine) noexcept {
    const auto& rvas = engine.rvas();
    const auto state = engine.get(rvas.rhi_state);
    if (!state) {
        return std::nullopt;
    }
    const auto vtable = read<Address>(state);
    if (vtable == engine.address(rvas.vk_state_vtable)) {
        // Kex needs a live Vulkan device wrapper and deletion queue to release resources.
        const auto wrapper = read<Address>(state + 0x68);
        if (wrapper && read<Address>(wrapper + 0x688)) {
            if (const auto device = read<Address>(wrapper)) {
                return Renderer{state, device, engine.address(rvas.vk_texture_vtable)};
            }
        }
    } else if (vtable == engine.address(rvas.d3d11_state_vtable)) {
        if (const auto backend = engine.get(rvas.rhi_backend)) {
            if (const auto device = read<Address>(backend + 0x98)) {
                return Renderer{state, device, engine.address(rvas.d3d11_texture_vtable)};
            }
        }
    }
    return std::nullopt;
}

bool Renderer::matches(Address texture) const noexcept {
    return texture && read<Address>(texture) == texture_vtable;
}

ResourceRef ResourceRef::adopt(Address raw, KexDark engine, Renderer renderer) noexcept {
    return {raw, engine, renderer, renderer.texture_vtable};
}

ResourceRef ResourceRef::retain(Address raw, KexDark engine, Renderer renderer) noexcept {
    ResourceRef ref{raw, engine, renderer, read<Address>(raw)};
    InterlockedIncrement(ref.references());
    return ref;
}

ResourceRef::~ResourceRef() {
    reset();
}

ResourceRef::ResourceRef(ResourceRef&& other) noexcept
    : raw_{std::exchange(other.raw_, 0)}, engine_{other.engine_}, renderer_{other.renderer_},
      vtable_{other.vtable_} {
}

ResourceRef& ResourceRef::operator=(ResourceRef&& other) noexcept {
    if (this != &other) {
        reset();
        raw_ = std::exchange(other.raw_, 0);
        engine_ = other.engine_;
        renderer_ = other.renderer_;
        vtable_ = other.vtable_;
    }
    return *this;
}

volatile LONG* ResourceRef::references() const noexcept {
    return reinterpret_cast<volatile LONG*>(raw_ + 8);
}

void ResourceRef::reset() noexcept {
    // The device can disappear during renderer teardown.
    if (raw_ && Renderer::current(engine_) == renderer_ && InterlockedDecrement(references()) == 0) {
        function_at<DestroyResource>(read<Address>(vtable_))(raw_, 1);
    }
    raw_ = 0;
}

TextureLoader::TextureLoader(KexDark engine) noexcept
    : engine_{engine}, load_{engine.function(engine.rvas().load_texture)} {
}

std::expected<ResourceRef, const char*> TextureLoader::load(Renderer renderer, const char* path,
                                                            Size size) const noexcept {
    Address raw{};
    // The loader expects the mounted KPF key with no Dark prefix.
    load_(&raw, path, &wheel_sampler);
    if (!raw) {
        return std::unexpected("KEX texture load failed");
    }
    if (!renderer.matches(raw)) {
        return std::unexpected("unrecognised KEX texture");
    }
    auto texture = ResourceRef::adopt(raw, engine_, renderer);
    if (read<Size>(raw + 0x44) != size) {
        return std::unexpected("KEX returned a placeholder texture");
    }
    return texture;
}

void TextureSlot::load(TextureLoader loader, Renderer renderer, const char* path, Size size,
                       LogSink log) noexcept {
    if (texture_ || failed_) {
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    auto loaded = loader.load(renderer, path, size);
    const auto milliseconds =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::array<char, 320> message{};
    if (loaded) {
        texture_.emplace(std::move(*loaded));
        std::snprintf(message.data(), message.size(), "[gamepad] Texture upload %s (%ux%u, %.2f ms)", path,
                      size[0], size[1], milliseconds);
    } else {
        failed_ = true;
        std::snprintf(message.data(), message.size(),
                      "[gamepad] Texture upload failed for %s (%ux%u, %.2f ms, %s)", path, size[0], size[1],
                      milliseconds, loaded.error());
    }
    log(message.data());
}

void TextureSlot::evict(const char* path, const char* reason, LogSink log) noexcept {
    if (texture_) {
        texture_.reset();
        std::array<char, 256> message{};
        std::snprintf(message.data(), message.size(), "[gamepad] Texture evict %s (%s)", path, reason);
        log(message.data());
    }
}

}
