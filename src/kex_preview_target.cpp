#include "kex_preview_target.hpp"

#include "kex_dark_rvas.hpp"

#include <algorithm>
#include <utility>

namespace gamepad::preview {
namespace {

constexpr std::size_t current_target = 0x1b38;
constexpr std::size_t raster_bounds = 0x1b40;
constexpr std::size_t active_colour_mask = 0x2a80;
constexpr std::size_t colour_attachment = 0x38;
constexpr std::uint32_t colour_write = 1;
constexpr std::uint32_t depth_write = 3;
constexpr std::uint32_t shader_read = 0;
constexpr std::uint8_t clear_colour_depth_stencil = 7;
constexpr std::uint32_t capture_scale = 2;
constexpr std::uint32_t max_target_edge = 8192;
constexpr kex::Sampler preview_sampler{0x127a};

using RasterBounds = std::array<std::uint32_t, 14>;
using CreateFramebuffer = Address (*)(Address, std::uint32_t, std::uint32_t, std::uint8_t, std::uint32_t);
using CreateSampler = Address (*)(Address, const kex::Sampler*);
using CreateTexture = Address (*)(Address, Address, std::uint32_t, Address, std::uint32_t, std::uint32_t,
                                  std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                                  std::uint32_t);
using Attach = void (*)(Address, std::uint32_t, Address, std::uint32_t, std::uint32_t, std::uint32_t);
using GetDepth = Address (*)(Address);

struct Transition {
    Address view;
    std::uint32_t state;
    std::uint32_t padding{};
};
static_assert(sizeof(Transition) == 16);

using TransitionTextures = void (*)(Address, const Transition*, std::uint32_t);
using BeginTarget = void (*)(Address, Address, std::uint32_t, std::uint32_t);
using EndTarget = void (*)(Address);
using SetClearColour = void (*)(Address, float, float, float, float);

struct DefaultTarget {
    Address device;
    Address framebuffer;
};

std::optional<DefaultTarget> default_target(KexDark engine, Address context, Size size,
                                            kex::Renderer renderer) noexcept {
    if (!context || read<Address>(context) != engine.address(engine.rvas().vk_context_vtable)) {
        return std::nullopt;
    }
    const auto device = engine.get(engine.rvas().vk_device);
    if (!device || renderer.state != device || kex::Renderer::current(engine) != renderer ||
        read<Address>(device) != engine.address(engine.rvas().vk_state_vtable)) {
        return std::nullopt;
    }
    const auto framebuffer = read<Address>(device + 0x30);
    if (!framebuffer || read<Address>(context + current_target) != framebuffer ||
        read<Size>(framebuffer + 0x2c) != size) {
        return std::nullopt;
    }
    return DefaultTarget{device, framebuffer};
}

Address depth_attachment(Address framebuffer) noexcept {
    return method<GetDepth>(framebuffer, 0x28)(framebuffer);
}

class TargetPass {
  public:
    TargetPass(Address context, Address framebuffer, Address colour_view, Address depth_view, Address prior,
               Address prior_colour, Address prior_depth, bool clear) noexcept
        : context_{context}, prior_{prior}, colour_view_{colour_view}, clear_{clear},
          original_{{{prior_colour, colour_write}, {prior_depth, depth_write}}},
          bounds_{read<RasterBounds>(context + raster_bounds)},
          colour_{read<std::array<float, 4>>(context + 8)},
          transition_{method<TransitionTextures>(context, 0x178)}, begin_{method<BeginTarget>(context, 0x50)},
          end_{method<EndTarget>(context, 0x58)}, set_clear_colour_{method<SetClearColour>(context, 0x28)} {
        const std::array attachments{Transition{colour_view, colour_write},
                                     Transition{depth_view, depth_write}};
        transition_(context_, attachments.data(), 2);
        if (clear_) {
            set_clear_colour_(context_, 0, 0, 0, 0);
        }
        begin_(context_, framebuffer, clear_ ? clear_colour_depth_stencil : 0, 1);
    }

    ~TargetPass() {
        end_(context_);
        const Transition readable{colour_view_, shader_read};
        transition_(context_, &readable, 1);
        transition_(context_, original_.data(), original_[1].view ? 2 : 1);
        if (clear_) {
            set_clear_colour_(context_, colour_[0], colour_[1], colour_[2], colour_[3]);
        }
        begin_(context_, prior_, 0, 1);
        write(context_ + raster_bounds, bounds_);
    }

    TargetPass(const TargetPass&) = delete;
    TargetPass& operator=(const TargetPass&) = delete;

  private:
    Address context_;
    Address prior_;
    Address colour_view_;
    bool clear_;
    std::array<Transition, 2> original_;
    RasterBounds bounds_;
    std::array<float, 4> colour_;
    TransitionTextures transition_;
    BeginTarget begin_;
    EndTarget end_;
    SetClearColour set_clear_colour_;
};

}

Target::Target(KexDark engine, kex::Renderer renderer, Size viewport, kex::ResourceRef framebuffer,
               kex::ResourceRef texture, Address colour, Address depth, Size dimensions,
               std::uint32_t scale) noexcept
    : engine_{engine}, renderer_{renderer}, viewport_{viewport}, framebuffer_{std::move(framebuffer)},
      texture_{std::move(texture)}, colour_view_{colour}, depth_view_{depth}, dimensions_{dimensions},
      scale_{scale} {
}

std::optional<Target> Target::create(KexDark engine, Address context, kex::Renderer renderer, Size viewport,
                                     Size size) noexcept {
    const auto target = default_target(engine, context, viewport, renderer);
    if (!target || std::ranges::any_of(size, [](auto edge) { return !edge || edge > max_target_edge; })) {
        return std::nullopt;
    }
    const auto device = target->device;
    const auto scale =
        std::ranges::all_of(size, [](auto edge) { return edge <= max_target_edge / capture_scale; })
            ? capture_scale
            : 1;
    const auto width = size[0] * scale;
    const auto height = size[1] * scale;
    const auto fb =
        method<CreateFramebuffer>(device, 0xa0)(device, width, height, clear_colour_depth_stencil, 1);
    if (!fb || read<Address>(fb) != engine.address(engine.rvas().vk_framebuffer_vtable)) {
        return std::nullopt;
    }
    auto framebuffer = kex::ResourceRef::retain(fb, engine, renderer);
    const auto depth = depth_attachment(fb);
    if (!depth) {
        return std::nullopt;
    }
    const auto sampler = method<CreateSampler>(device, 0x60)(device, &preview_sampler);
    if (!sampler) {
        return std::nullopt;
    }
    const auto colour =
        method<CreateTexture>(device, 0x58)(device, 0, 2, sampler, 1, 1, width, height, 1, 1, 1, 1);
    if (!renderer.matches(colour)) {
        return std::nullopt;
    }
    auto texture = kex::ResourceRef::retain(colour, engine, renderer);
    method<Attach>(fb, 8)(fb, 0, colour, 1, 0, 0);
    const auto colour_view = read<Address>(fb + colour_attachment);
    if (!colour_view) {
        return std::nullopt;
    }
    return Target{engine, renderer,        viewport, std::move(framebuffer), std::move(texture), colour_view,
                  depth,  {width, height}, scale};
}

Image Target::into_image() && {
    // Keep the colour reference after releasing the framebuffer: Kex defers GPU destruction.
    return {std::make_shared<kex::ResourceRef>(std::move(texture_)), dimensions_};
}

CaptureOutcome Target::capture(Address context, bool clear,
                               std::function_ref<void() const noexcept> draw) const noexcept {
    const auto target = default_target(engine_, context, viewport_, renderer_);
    if (!target || read<std::uint32_t>(context + active_colour_mask) != 1) {
        return CaptureOutcome::Skipped;
    }
    const auto prior = target->framebuffer;
    const auto colour = read<Address>(prior + colour_attachment);
    const auto depth = depth_attachment(prior);
    if (!colour) {
        return CaptureOutcome::Skipped;
    }
    const auto prior_ref = kex::ResourceRef::retain(prior, engine_, renderer_);
    {
        const TargetPass render{
            context, framebuffer_.raw(), colour_view_, depth_view_, prior_ref.raw(), colour, depth, clear};
        draw();
    }
    return read<Address>(context + current_target) == prior ? CaptureOutcome::Captured
                                                            : CaptureOutcome::RestoreFailed;
}

}
