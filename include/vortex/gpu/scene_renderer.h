#pragma once
#include "vortex/gpu/materials.h"
#include "vortex/render/first_person/planes/plane_regions.h"
#include "vortex/gpu/sprites.h"
#include "vortex/gpu/postprocess.h"
#include "vortex/gpu/surface_effects.h"
#include "vortex/gpu/walls.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace vortex::detail { struct RegionalWork; }
namespace vortex::first_person { class RenderWorkers; }

namespace vortex::gpu {
// Optional ordered world pass. Device outlives this render-thread owner.
// Inputs are borrowed during render. colorTarget remains owned here until
// successful resize or destruction. Submit HUD work after render returns.
class SceneRenderer {
public:
    SceneRenderer(SDL_GPUDevice* device, SDL_GPUTextureFormat format);
    // Optional parallel preparation of flat regional scenes. Workers must
    // outlive this renderer. Lend the pool exclusively for each synchronous
    // draw. Wall, mask and lighting callbacks must support concurrent reads
    // of stable inputs. All GPU commands stay on the calling thread.
    // See docs/gpu-walls.md and tests/vortex/scene_residency.cpp.
    SceneRenderer(SDL_GPUDevice*, SDL_GPUTextureFormat, first_person::RenderWorkers&);
    ~SceneRenderer();
    // Initializes base passes. A scene providing decals initializes paint on demand;
    // failure leaves base passes usable and the next request retries.
    bool initialize();
    bool resize(int width, int height);
    // Empty tiles use SceneStyle background colors independently. The centre
    // horizon row belongs to the ceiling, as in first_person::fillBackground.
    bool render(const first_person::View&, const first_person::SceneStyle&, const Materials&,
                ResolveWall, const void* context, PlaneTile floor, PlaneTile ceiling,
                FisheyeEffect::Settings);
    // One resident material ID pair per published region, in publication order.
    struct RegionSlots { std::size_t floor, ceiling; };
    bool renderWithRegions(const first_person::View&, const first_person::SceneStyle&, const Materials&,
                           ResolveWall, const void* context, const planes::RegionLayer&,
                           const std::vector<RegionSlots>&, FisheyeEffect::Settings,
                           PlaneTile background = {});
    // Changes only after replacing the resident sprite bank set.
    std::uint64_t spriteAtlasGeneration() const { return atlasGeneration_; }
    SurfaceEffectStats paintStats() const { return paint.stats(); }
    void clearPaint() { paint.clear(); }
    SDL_GPUTexture* colorTarget() const { return worldColor; }
private:
    bool renderScene(const first_person::View&, const first_person::SceneStyle&, const Materials&,
                     ResolveWall, const void*, PlaneTile, PlaneTile, FisheyeEffect::Settings,
                     const std::vector<Planes::Group>*, bool elevated = false,
                     PlaneTile background = {}, bool full = false);
    std::unique_ptr<Materials> flatFloor;
    std::uint32_t flatFloorColor{};
    void collectBanks(const first_person::SceneStyle&);
    bool atlasLayoutChanged() const;
    bool replaceSpriteAtlas();
    bool refreshSpriteImages();
    bool prepareLayers(const first_person::SceneStyle&);
    SDL_GPUDevice* device;
    SDL_GPUTextureFormat format;
    std::unique_ptr<vortex::detail::RegionalWork> regional;
    struct Lighting;
    std::unique_ptr<Lighting> lighting;
    Walls walls{device};
    Planes planes{device};
    SurfaceEffects paint{device};
    Postprocess post{device};
    std::unique_ptr<sprites::Bank> merged;
    std::unique_ptr<Sprites> spritePass;
    std::vector<std::pair<std::uint64_t,std::size_t>> resident, requested;
    std::vector<std::uint64_t> revisions;
    std::vector<const sprites::Bank*> sources;
    std::vector<sprites::Instance> objects;
    std::vector<double> depths;
    std::vector<WallDepthRun> maskedDepths;
    std::vector<decals::Material> palette;
    SDL_GPUTexture *worldColor{}, *depth{};
    std::uint64_t atlasGeneration_{};
    int width{}, height{};
    bool wallsReady{}, planesReady{}, paintReady{};
};
}
