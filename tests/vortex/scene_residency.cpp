#ifdef VORTEX_TEST_OVERLAY_FAULTS
#include "overlay_faults.h"
#endif

#include "../../src/vortex/gpu/atlas_layout.h"
#include <vortex/core/graphics/texture_animation.h>
#include <vortex/core/geometry/planar_faces.h>
#include <vortex/effects/particle_visuals.h>
#include <vortex/gpu/copy_pass.h>
#include <vortex/gpu/indexed_grid_scene.h>
#include <vortex/gpu/overlay_pass.h>
#include <vortex/gpu/postprocess.h>
#include <vortex/gpu/prepared_span_scene.h>
#include <vortex/gpu/presenter.h>
#include <vortex/gpu/scene_materials.h>
#include <vortex/gpu/scene_renderer.h>
#include <vortex/render/first_person/render_workers.h>
#include <vortex/render/first_person/planes/grid_planes.h>
#include <vortex/render/first_person/ray_lighting.h>
#include <vortex/render/first_person/sprites/indexed_billboards.h>

#include <SDL3/SDL.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {
constexpr Uint32 downloadPixels = 641 * 361;

bool softwareWindow() {
    auto* original = SDL_CreateWindow("Software fallback", 80, 60, 0);
    if (!original) return false;
    const auto id = SDL_GetWindowID(original);
    SDL_Renderer* renderer = nullptr;
    bool ok = true;
#ifdef VORTEX_TEST_OVERLAY_FAULTS
    // Fail after renderer creation. The renderer must be retired before
    // destroying its window. Preserve the error and allow another attempt.
    overlay_faults::arm(overlay_faults::Boundary::showWindow);
    auto* rejected = vortex::gpu::createSoftwarePresentationWindow(original, &renderer);
    ok = !rejected && !renderer && overlay_faults::consumed() &&
         std::string_view(SDL_GetError()) == "controlled overlay failure";
    if (renderer) SDL_DestroyRenderer(renderer);
    if (rejected) SDL_DestroyWindow(rejected);
#endif
    auto* next = vortex::gpu::createSoftwarePresentationWindow(original, &renderer);
    ok = ok && next && next != original && renderer && SDL_GetRenderer(next) == renderer &&
         SDL_GetWindowFromID(id) == original && SDL_RenderClear(renderer);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (next) SDL_DestroyWindow(next);
    SDL_DestroyWindow(original);
    return ok;
}

// Rejection and identity bypass must complete before any device access.
bool postprocessInputs() {
    vortex::gpu::Postprocess post(nullptr);
    constexpr auto format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    for (int invalid : {std::numeric_limits<int>::min(), -1, 0, 1}) {
        if (post.prepare(format, invalid, 2, {1, 0}) || post.prepare(format, 2, invalid, {1, 0}))
            return false;
    }
    return !post.prepare(format, 65536, 65536, {1, 0.5}) &&
           post.prepare(format, 2, 2, {1, 0}) && post.tryComposite(nullptr, nullptr);
}

bool downloadRegion(SDL_GPUDevice* device, SDL_GPUTexture* target, SDL_GPUTransferBuffer* transfer,
                    Uint32 x, Uint32 y, Uint32 width, Uint32 height) {
    auto* commands = SDL_AcquireGPUCommandBuffer(device);
    if (!commands) return false;
    SDL_GPUTextureRegion source{};
    source.texture = target;
    source.x = x;
    source.y = y;
    source.w = width;
    source.h = height;
    source.d = 1;
    SDL_GPUTextureTransferInfo destination{};
    destination.transfer_buffer = transfer;
    if (!vortex::gpu::recordCopyPass(commands, [&](SDL_GPUCopyPass* copy) {
            SDL_DownloadFromGPUTexture(copy, &source, &destination);
        })) {
        SDL_CancelGPUCommandBuffer(commands);
        return false;
    }
    auto* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
    if (!fence) return false;
    const bool ready = SDL_WaitForGPUFences(device, true, &fence, 1);
    SDL_ReleaseGPUFence(device, fence);
    return ready;
}

bool centre(SDL_GPUDevice* device,SDL_GPUTexture* target,SDL_GPUTransferBuffer* transfer,
            Uint8 red, Uint8 green, Uint32 x = 16, Uint32 y = 16) {
    if (!downloadRegion(device, target, transfer, x, y, 1, 1)) return false;
    auto* p=static_cast<Uint8*>(SDL_MapGPUTransferBuffer(device,transfer,false));
    if(!p) return false;
    const bool match=p[0]==red && p[1]==green;
    if(!match) SDL_SetError("Expected RG %u,%u, read %u,%u",red,green,p[0],p[1]);
    SDL_UnmapGPUTransferBuffer(device,transfer);
    return match;
}

bool compareFrame(SDL_GPUDevice* device,SDL_GPUTexture* target,SDL_GPUTransferBuffer* transfer,
                  int width,int height,const std::vector<std::uint32_t>& reference) {
    if (width <= 0 || height <= 0 || std::uint64_t(width) * std::uint64_t(height) != reference.size() ||
        reference.size() > downloadPixels)
        return SDL_SetError("Invalid reference or scene download dimensions");
    if (!downloadRegion(device, target, transfer, 0, 0, Uint32(width), Uint32(height))) return false;
    const auto* data=static_cast<const Uint8*>(SDL_MapGPUTransferBuffer(device,transfer,false));
    if(!data) return false;
    bool ok=true;
    for(std::size_t i=0;i<reference.size() && ok;++i)
        for(unsigned c=0;c<4;++c)
            if(data[4*i+c]!=Uint8(reference[i]>>(24-8*c))) {
                SDL_SetError("Scene mismatch at (%d,%d) channel %u GPU=%u CPU=%u",int(i%width),int(i/width),c,
                             unsigned(data[4*i+c]),unsigned(Uint8(reference[i]>>(24-8*c))));
                ok=false;
                break;
            }
    SDL_UnmapGPUTransferBuffer(device,transfer);
    return ok;
}

// Read back the entire resolved target after palette changes, failed input
// and resizing on a single prepared scene. No host intermediate texture.
bool indexedResolution(SDL_GPUDevice* device,SDL_GPUTransferBuffer* transfer) {
    using namespace vortex::gpu;
    PreparedSpanScene scene(device);
    SceneRenderer target(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    constexpr Uint32 gray=0x474747ff;
    std::array<Uint32,256> palette{};
    if (!scene.replaceMaterials({ColorBlock{&gray,1}})) return false;
    for (int size:{3,3,5,2}) {
        palette[0x47]+=0x23150900;
        palette[0x47]|=0xff;
        if (!target.resize(size,size) || !scene.beginFrame(size,size)) return false;
        for (int x=0;x<size;++x) scene.appendColumnSpan(x,0,{0,size,0,0,0,1,0});
#ifdef VORTEX_TEST_OVERLAY_FAULTS
        overlay_faults::arm(overlay_faults::Boundary::render,1);
        if (scene.submitIndexed(target.colorTarget(),palette) || !overlay_faults::consumed())
            return SDL_SetError("Indexed resolve did not cancel its failed second pass");
#endif
        if (scene.submitIndexed(nullptr,palette) || !scene.submitIndexed(target.colorTarget(),palette) ||
            !compareFrame(device,target.colorTarget(),transfer,size,size,
                          std::vector<Uint32>(size*size,palette[0x47]))) return false;
    }
    return true;
}

// Two logical columns in a six-pixel-wide world: the top corners attach
// to the viewport, the second row is centred, and the panel extends sideways.
bool overlayComposition(SDL_GPUDevice* device,SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    constexpr Uint32 world=0x008000ff, red=0xff0000ff, blue=0x0000ffff;
    constexpr Uint32 yellow=0xffff00ff, left=0x444444ff, right=0xaaaaaaff;
    const OverlayLayout layout{6,3,2,2,3,true};
    const std::vector<int> margins{1,0};
    const std::vector<Uint32> edges{left,right};
    std::vector<Uint32> ink{blue,yellow,world,red,red,blue};
    const std::vector<Uint32> expected{
        blue,blue,world,world,world,yellow,
        blue,blue,world,world,world,yellow,
        world,world,world,red,red,world,
        left,left,red,blue,blue,right,
        left,left,red,blue,blue,right
    };
    std::vector<Uint32> cpu(expected.size());
    if (!composeOverlay(layout,std::vector<Uint32>(18,world),ink,cpu,
                        [&](int row){return margins.at(row);},
                        [&](int,bool farEdge){return farEdge?right:left;}) || cpu!=expected)
        return SDL_SetError("Fractional CPU overlay mismatch");

    gpu::SceneRenderer source(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    gpu::SceneRenderer target(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    gpu::PreparedSpanScene fill(device);
    if (!source.resize(6,3) || !target.resize(6,5) ||
        !fill.replaceMaterials({gpu::ColorBlock{&world,1}}) || !fill.beginFrame(6,3)) return false;
    for (int x=0;x<6;++x) fill.appendColumnSpan(x,0,{0,3,0,0,0,1,0});
    if (!fill.submit(source.colorTarget())) return false;

    gpu::OverlayPass overlay(device);
    constexpr Uint32 key=1;
    const std::vector<Uint32> backdrop{blue,yellow,red,left};
    // The world's green channel is 128, which rounds to one on a 0..1 axis.
    ink[1]=key;
    ink[2]=0;
    gpu::OverlayLayers layers{&ink,&edges,nullptr,&backdrop,key,1,false};
    auto frame=[&](const std::vector<Uint32>& pixels) {
        return overlay.draw(source.colorTarget(),target.colorTarget(),layout,margins,layers) &&
               compareFrame(device,target.colorTarget(),transfer,6,5,pixels);
    };
#ifdef VORTEX_TEST_OVERLAY_FAULTS
    overlay_faults::arm(overlay_faults::Boundary::pipelineAfterSampler);
    if (overlay.initialize() || !overlay_faults::consumed())
        return SDL_SetError("Expected overlay pipeline rejection after sampler creation");
#endif
    // Retry initialization and verify the completed pipeline on the same instance.
    if (!overlay.initialize()) return false;
    if (!frame(expected)) return false;
    const OverlayBorder border{margins,edges};
    auto prepared=layers;
    prepared.edgeColors=nullptr;
    const OverlayBorder absent;
    if (overlay.drawLayers(source.colorTarget(),target.colorTarget(),layout,prepared,&absent) ||
        !overlay.drawLayers(source.colorTarget(),target.colorTarget(),layout,prepared,&border) ||
        !compareFrame(device,target.colorTarget(),transfer,6,5,expected)) return false;
#ifdef VORTEX_TEST_OVERLAY_FAULTS
    // Changing only the row margins stages the coordinate buffer first.
    const std::vector<int> centeredMargins{0,0};
    overlay_faults::arm(overlay_faults::Boundary::map);
    if (overlay.draw(source.colorTarget(),target.colorTarget(),layout,centeredMargins,layers) ||
        !overlay_faults::consumed()) return SDL_SetError("Overlay coordinate failure lifecycle mismatch");
    if (!compareFrame(device,target.colorTarget(),transfer,6,5,expected)) return false;
    const std::vector<Uint32> centered{
        world,world,blue,yellow,yellow,world,
        world,world,blue,yellow,yellow,world,
        world,world,world,red,red,world,
        left,left,red,blue,blue,right,
        left,left,red,blue,blue,right
    };
    if (!overlay.draw(source.colorTarget(),target.colorTarget(),layout,centeredMargins,layers) ||
        !compareFrame(device,target.colorTarget(),transfer,6,5,centered) || !frame(expected)) return false;
#endif
    const std::vector<Uint32> incompleteEdges{right};
    layers.edgeColors=&incompleteEdges;
    if (overlay.draw(source.colorTarget(),target.colorTarget(),layout,margins,layers))
        return SDL_SetError("Incomplete panel edge colors accepted");
    layers.edgeColors=&edges;
    ChannelTables invertRed{};
    for (Uint32 i=0;i<256;++i) {
        invertRed[0][i]=(255-i)<<24;
        invertRed[1][i]=i<<16;
        invertRed[2][i]=i<<8;
    }
    layers.channels=&invertRed;
    constexpr Uint32 magenta=0xff00ffff, orange=0xff8000ff;
    constexpr Uint32 green=0x00ff00ff, black=0x000000ff;
    const std::vector<Uint32> inverted{
        magenta,magenta,orange,orange,orange,green,
        magenta,magenta,orange,orange,orange,green,
        orange,orange,orange,black,black,orange,
        0xbb4444ff,0xbb4444ff,black,magenta,magenta,0x55aaaaff,
        0xbb4444ff,0xbb4444ff,black,magenta,magenta,0x55aaaaff
    };
#ifdef VORTEX_TEST_OVERLAY_FAULTS
    using overlay_faults::Boundary;
    for (auto boundary : {Boundary::map,Boundary::copy,Boundary::render,Boundary::submit}) {
        layers.channels=&invertRed;
        overlay_faults::arm(boundary);
        if (overlay.draw(source.colorTarget(),target.colorTarget(),layout,margins,layers) ||
            !overlay_faults::consumed()) return SDL_SetError("Overlay failure lifecycle mismatch");
        if (!compareFrame(device,target.colorTarget(),transfer,6,5,expected) || !frame(inverted))
            return false;
        layers.channels=nullptr;
        if (!frame(expected)) return false;
        // Changing the actual LUT bytes ensures the next iteration really uploads.
        invertRed[0][17]^=0x01000000u;
    }
    layers.channels=&invertRed;
#endif
    // A second frame must reuse the uploaded lookup table.
    for (int repeat = 0; repeat < 2; ++repeat)
        if (!frame(inverted)) return false;
    layers.channels=nullptr;
    if (!frame(expected)) return false;

    // The blue overlay equals the center world sample, but must also cover the
    // green subpixel beside it. Black around the inset is the uncovered background.
    const std::vector<Uint32> stripes{red,green,blue,yellow,red,green,blue,yellow};
    const std::vector<Uint32> mask{0,blue,0,red,0,0};
    const OverlayLayout inset{6,4,3,2,2,false,{1,1,4,2,1}};
    const std::vector<Uint32> insetExpected{
        black,black,blue,blue,black,black,
        black,red,blue,blue,yellow,black,
        red,red,green,blue,yellow,black,
        red,red,black,black,black,black
    };
    cpu.resize(insetExpected.size());
    if (!composeOverlay(inset,stripes,mask,cpu,[](int){return 0;},[](int,bool){return 0u;}) ||
        cpu!=insetExpected) return SDL_SetError("CPU inset coverage mismatch");
    if (!source.resize(4,2) || !target.resize(6,4) ||
        !fill.replaceMaterials({gpu::ColorBlock{stripes.data(),4}}) || !fill.beginFrame(4,2)) return false;
    for (unsigned x=0;x<4;++x) fill.appendColumnSpan(x,0,{0,2,0,0,0,1,x});
    const OverlayLayout crop{6,4,3,2,2,false,{1,0,4,2,1,1}};
    const std::vector<Uint32> empty(6);
    if (!composeOverlay(crop,stripes,empty,cpu,[](int){return 0;},[](int,bool){return 0u;}) ||
        cpu[1]!=red || cpu[7]!=black || !fill.submit(source.colorTarget()) ||
        !overlay.draw(source.colorTarget(),target.colorTarget(),crop,std::vector<int>(2,0),{&empty}) ||
        !compareFrame(device,target.colorTarget(),transfer,6,4,cpu)) return false;
    return overlay.draw(source.colorTarget(),target.colorTarget(),inset,std::vector<int>(2,0),{&mask}) &&
           compareFrame(device,target.colorTarget(),transfer,6,4,insetExpected);
}

// Keep the geometry and atlas fixed while changing only the panorama phase.
bool mappedPanorama(SDL_GPUDevice* device,SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    using namespace first_person;
    std::array<Uint32,256> palette{0xff,0xff0000ff,0x00ff00ff,0x0000ffff};
    const Uint8 skyPixels[]{1,2,3}, clear=0;
    const int distance=1;
    const std::vector<int> offsets{-1,1,1,0};
    const IndexedMaterial sky{skyPixels,3,1,palette.data()};
    IndexedGridView view{{8,8,4,1,1,131072,131072,0,65536,2,1,0,1,false,&distance,&offsets,nullptr,3},
        palette,sky,&clear,[](const void*,int,int) { return GridTiles{-1,0}; },
        [](const void* ctx,unsigned) { return IndexedMaterial{static_cast<const Uint8*>(ctx),1,1,nullptr}; }};
    IndexedGridFrame frame;
    frame.columns.prepare(4,2,[](int){return 0;},[](int,std::size_t){return std::nullopt;},
        [](int){return std::optional<IndexedColumnSurface>{};},std::vector<std::vector<VerticalSpan>>{});
    RenderWorkers workers(2);
    gpu::SceneRenderer target(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    gpu::IndexedGridScene scene(device);
    if (!target.resize(4,2) || !scene.replace(1,IndexedLighting{},[&](std::size_t) {
        return std::optional{view.image(view.context,0)};
    },sky,0)) return false;
    for (int origin : {0,1,1,2,0}) {
        view.planes.panoramaOrigin=origin;
        std::vector<Uint32> expected(8,palette[0]),cpu;
        for (int x=0;x<4;++x) expected[x]=palette[skyPixels[(origin+offsets[x]+3)%3]];
        if (!frame.render(workers,view,cpu) || cpu!=expected ||
            !scene.render(target.colorTarget(),frame,workers,view) ||
            !compareFrame(device,target.colorTarget(),transfer,4,2,expected)) return false;
    }
    return true;
}

bool gridAndBillboardScene(SDL_GPUDevice* device,SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    using namespace first_person;
    constexpr int width=4,height=4,horizon=2;
    constexpr Uint32 red=0xff0000ff,green=0x00ff00ff,blue=0x0000ffff;
    std::array<Uint32,256> palette{0xff,red,green,blue};
    Uint8 floorIndex=1,clearIndex=0,skyIndex=2;
    GridPlaneMaterials surfaces{0,1,{},{&floorIndex,1,1,palette.data()},
        {&clearIndex,1,1,palette.data(),nullptr,0},0};
    IndexedMaterial sky{&skyIndex,1,1,palette.data()};
    const int distances[]{65536,32768};
    GridPlaneView view{8,8,width,horizon,1,131072,131072,0,65536,2,1,0,2,true,distances};
    GridPlanePolicy policy{&surfaces,[](void* context,int,int,int) {
        return *static_cast<const GridPlaneMaterials*>(context);
    },nullptr};
    RenderWorkers workers(2);
    GridPlaneScratch gridScratch;
    std::vector<Uint32> cpu(width*height);
    GridPlaneTarget cpuTarget{cpu.data(),nullptr,sky};
    renderGridPlanes(view,policy,gridScratch,workers,&cpuTarget);

    sprites::Bank bank;
    bank.images.emplace_back();
    auto& image=bank.images.front();
    image.texture.width=image.texture.height=64;
    image.indices.assign(4096,3);
    sprites::IndexedProjection camera{view.x,view.y,0,65536,width,height,1,2,65536,16};
    std::vector<Uint32> wallDepth(width,UINT32_MAX);
    wallDepth[2]=65536; // The left half ties the primary wall and is rejected.
    std::vector<sprites::IndexedBillboard> projected;
    sprites::prepareIndexedBillboards(camera,bank,{{view.x,view.y+65536,0}},wallDepth,{},projected);
    sprites::IndexedSpriteSpans billboards;
    sprites::prepareIndexedSpriteSpans(camera,bank,projected,billboards);
    SpanBatch columnScratch;
    if (!sprites::composeIndexedSpriteColumns(billboards.columns,palette,workers,
                                               columnScratch,width,height,cpu)) return false;
    const std::vector<Uint32> expected{green,green,green,blue,green,green,green,blue,
                                       red,red,red,blue,red,red,red,blue};
    if (cpu!=expected) return SDL_SetError("Synthetic grid and billboard CPU mismatch");

    gpu::PreparedSpanScene gpuScene(device);
    if (!gpuScene.replaceMaterials({gpu::IndexedTile{surfaces.floor},gpu::IndexedTile{surfaces.ceiling},
                                    gpu::IndexedTile{sky},gpu::ColorBlock{palette.data(),palette.size()}}) ||
        !gpuScene.beginFrame(width,height)) return false;
    // A noncapturing callback must receive the local horizon through its context (MSVC C3493).
    struct SceneContext { gpu::PreparedSpanScene& scene; int horizon; } context{gpuScene,horizon};
    renderGridPlanes(view,policy,gridScratch,workers,nullptr,[](void* opaque,const GridPlaneInterval& s) {
        auto& state=*static_cast<SceneContext*>(opaque);
        state.scene.row(state.horizon-1-s.row).push_back({s.begin,s.end,s.begin,std::size_t(s.ceilingSlot),2,s.uv,s.skyUV});
        state.scene.row(state.horizon+s.row).push_back({s.begin,s.end,s.begin,std::size_t(s.floorSlot),{},s.uv,{}});
    },&context);
    for (int x=0;x<width;++x)
        for (const auto& span:billboards.columns.at(x)) gpuScene.appendColumnSpan(x,3,span);
    gpu::SceneRenderer target(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    return target.resize(width,height) && gpuScene.submit(target.colorTarget()) &&
           compareFrame(device,target.colorTarget(),transfer,width,height,expected);
}

bool preparedSpans(SDL_GPUDevice* device,SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    gpu::SceneRenderer target(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    if (!target.resize(2,2)) return false;
    gpu::PreparedSpanScene scene(device);
    constexpr Uint32 black=0x000000ff,red=0xff0000ff,green=0x00ff00ff,blue=0x0000ffff;
    Uint32 palette[256]={black,green};
    Uint8 indices[]={0,1},background[]={1};
    Uint32 samples[]={blue,red};
    std::vector<gpu::SpanMaterial> catalog{
        gpu::IndexedTile{{indices,2,1,palette,nullptr,0}},gpu::IndexedTile{{background,1,1,palette}},
        gpu::ColorBlock{samples,2},std::monostate{}
    };
    if (!scene.replaceMaterials(catalog) || !scene.beginFrame(2,2)) return false;
    scene.row(0).push_back({0,2,0,0,1,{0,0,65536,0},{}});
    scene.appendColumnSpan(1,2,{0,2,0,1,-1,1,0});
    auto expect=[&](Uint32 first) {
        return scene.submit(target.colorTarget()) &&
               compareFrame(device,target.colorTarget(),transfer,2,2,{first,red,black,blue});
    };
    if (!expect(green)) return false;
    palette[1]=0x123456ff;
    if (!expect(green)) return false; // No borrowing after replacement.
    catalog[2]=gpu::ColorBlock{nullptr,2};
    if (scene.replaceMaterials(catalog) || !expect(green)) return false;
    catalog[2]=gpu::ColorBlock{samples,2};
    if (!scene.replaceMaterials(catalog) || !expect(palette[1])) return false;
    auto& interval=scene.row(0).front();
    interval.material=3;
    if (scene.submit(target.colorTarget())) return false;
    interval.material=0;
    if (!expect(palette[1])) return false;
    scene.appendColumnSpan(0,2,{0,1,0,0,0,1,2}); // End of block, even if the atlas has padding.
    if (scene.submit(target.colorTarget()) || !scene.beginFrame(2,2)) return false;
    return scene.submit(target.colorTarget()) &&
           compareFrame(device,target.colorTarget(),transfer,2,2,{black,black,black,black});
}

// The two handles select different rows and repeat once. An alpha-zero
// sample must expose the alternate tile only on the keyed row.
bool pairedTiles(SDL_GPUDevice* device,SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    gpu::SceneRenderer target(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    gpu::PreparedSpanScene scene(device);
    if (!target.resize(4,2) || !scene.beginFrame(4,2)) return false;
    constexpr Uint32 red=0x9b3311ff,green=0x12aa52ff,blue=0x1122c5ff;
    Uint32 palette[256]={red,green,blue};
    Uint8 indices[]={1,1},background[]={2};
    IndexedMaterial opaque{indices,2,1,palette};
    auto keyed=opaque;
    keyed.key=0;
    for (int y=0;y<2;++y)
        scene.row(y).push_back({0,4,0,std::size_t(y),2,{0,0,65536,0},{}});
    const auto replace=[&] {
        return scene.replaceMaterials({gpu::IndexedTile{opaque},gpu::IndexedTile{keyed},
                                       gpu::IndexedTile{{background,1,1,palette}}});
    };
    const auto verify=[&](Uint32 top,Uint32 bottom) {
        return scene.submit(target.colorTarget()) &&
               compareFrame(device,target.colorTarget(),transfer,4,2,
                            {top,green,top,green,bottom,green,bottom,green});
    };
    if (!replace() || !verify(green,green)) return false;
#ifdef VORTEX_TEST_OVERLAY_FAULTS
    // A single 2x1 plus 1x1 (2x2 with padding), instead of 3x2.
    if (overlay_faults::texturePixels()!=4) return SDL_SetError("Duplicate tile region");
#endif
    indices[0]=0;
#ifdef VORTEX_TEST_OVERLAY_FAULTS
    overlay_faults::arm(overlay_faults::Boundary::map);
    if (replace() || !overlay_faults::consumed() || !verify(green,green))
        return SDL_SetError("Failed tile replacement changed resident catalog");
#endif
    if (!replace() || !verify(red,blue)) return false;
    Uint8 translation[256]={1,1,0};
    indices[0]=2;
    opaque.translation=keyed.translation=translation;
    if (!replace() || !verify(red,red)) return false;
    keyed.keyAfterTranslation=true;
    if (!replace() || !verify(red,blue)) return false;
    keyed.keyAfterTranslation=false;
    keyed.translation=nullptr;
    if (!replace() || !verify(red,blue)) return false;
    Uint32 other[256]={red,green,0x457196ff};
    opaque.translation=nullptr;
    keyed.palette=other;
    return replace() && verify(blue,other[2]);
}

// Unchanged tile at x=0, edited tile at x=1, edited linear block at x=2.
// A 64-sample block spans several atlas rows. Sample both endpoints.
bool editedGridSlot(SDL_GPUDevice* device,SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    using namespace first_person;
    gpu::SceneRenderer target(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    gpu::IndexedGridScene scene(device);
    if (!target.resize(3,2)) return false;
    std::array<Uint8,64> indices;
    indices.fill(1);
    Uint8 fixed=1,sky=3;
    constexpr Uint32 black=0x000000ff,red=0xc51315ff,green=0x11ac77ff,blue=0x1122c5ff;
    const std::array<Uint32,256> palette{black,red,green,blue};
    const auto replace=[&](std::optional<std::size_t> changed) {
        return scene.replace(2,IndexedLighting{},[&](std::size_t slot) {
            return std::optional{slot ? IndexedMaterial{indices.data(),8,8,nullptr} :
                                       IndexedMaterial{&fixed,1,1,nullptr}};
        },{&sky,1,1,nullptr},0,0,changed);
    };
    if (!replace({}) || !scene.beginFrame(3,2)) return false;
    for (int x=0;x<2;++x)
        gpu::IndexedGridScene::planeInterval(&scene,{0,x,x+1,{},{},x,x,{}});
    IndexedColumns columns;
    const IndexedColumnSurface edge{{1,0,indices.data(),64,nullptr},{0,2,0,0,63,1,0},{},false};
    columns.prepare(3,2,[](int){return 0;},[](int,std::size_t){return std::nullopt;},
                    [&](int x){return x==2 ? std::optional{edge} : std::nullopt;},
                    std::vector<std::vector<VerticalSpan>>{});
    const auto verify=[&](Uint32 top,Uint32 bottom,Uint32 last) {
        return scene.submit(target.colorTarget(),columns,palette) &&
               compareFrame(device,target.colorTarget(),transfer,3,2,{red,top,bottom,red,bottom,last});
    };
    if (!verify(red,red,red) || replace(2)) return false;
    indices.front()=2;
    indices.back()=3;
#ifdef VORTEX_TEST_OVERLAY_FAULTS
    const auto before=overlay_faults::texturePixels();
    overlay_faults::arm(overlay_faults::Boundary::map);
    if (replace(1) || !overlay_faults::consumed() || !verify(red,red,red))
        return SDL_SetError("Failed grid edit changed resident samples");
#endif
    if (!replace(1) || !verify(green,green,blue)) return false;
#ifdef VORTEX_TEST_OVERLAY_FAULTS
    if (before!=overlay_faults::texturePixels()) return SDL_SetError("Grid edit recreated atlas");
#endif
    // Divergent transparency requires distinct regions, then can merge again.
    indices.front()=0;
    if (!replace(1) || !verify(blue,black,blue)) return false;
    indices.front()=1;
    return replace(1) && verify(red,red,blue);
}

bool particleResidency(SDL_GPUDevice* device, SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    gpu::SceneRenderer renderer(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    gpu::Materials materials(device);
    if (!materials.initialize({{nullptr,{0,0,0}}})) return false;
    PreparedRayScene scene;
    const first_person::View view{{},{32,32,1,0,1,16,0},2,16,scene};
    effects::ParticleVisuals visuals;
    std::vector<effects::Particle> particles(2);
    particles[0].point = {4,2,0};
    particles[1].point = {4,-2,0};
    particles[1].material = 1;
    for (auto& particle : particles) particle.maxProjectedPixels = 0;
    const effects::ParticleVisualMaterial red{{255,0,0},{},2};
    const effects::ParticleVisualMaterial green{{0,255,0},{},2};
    const effects::ParticleVisualMaterial yellow{{255,255,0},{},2};
    first_person::SpriteLayer layer{&visuals.bank(), &visuals.instances()};
    first_person::SceneStyle style;
    style.layers = &layer;
    style.layerCount = 1;
    auto frame = [&](Uint8 r, Uint8 g) {
        return renderer.render(view,style,materials,
                   [](const void*,const RayHit&) { return gpu::WallTexels{}; },
                   nullptr,{},{},{1,0})
            && centre(device,renderer.colorTarget(),transfer,255,0,8,16)
            && centre(device,renderer.colorTarget(),transfer,r,g,24,16);
    };
    visuals.configure({red,green});
    const auto identity = visuals.bank().version.identity;
    const auto revision = visuals.bank().version.value;
    visuals.update(particles);
    if (!frame(0,255) || visuals.bank().version.value != revision) return false;
    const auto generation = renderer.spriteAtlasGeneration();
    visuals.configure({red,yellow});
    visuals.update(particles);
    // Two resident rectangles. Only the second image changes; both centers
    // are opaque at texel (2,2). Fixed readback colors verify both offsets.
    if (visuals.bank().version.identity != identity || visuals.bank().version.value == revision ||
        !frame(255,255) || renderer.spriteAtlasGeneration() != generation)
        return SDL_SetError("Particle reconfiguration failed to update the resident image");
    return true;
}

bool absentSpriteSlot(SDL_GPUDevice* device) {
    using namespace vortex;
    sprites::Image present{{2,2,std::vector<Rgb>(4,{5,6,7})},1,1,{1,1,1,1}};
    auto absent = present;
    absent.indices.clear(); // Same dimensions; the atlas does not reserve this rectangle.
    sprites::Bank bank{{absent,present}};
    gpu::Sprites pass(device);
    if (!pass.initialize(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,bank)) return false;
    if (pass.updateImage(0,present)) return SDL_SetError("Updated an unallocated sprite slot");
    return pass.updateImage(1,present);
}

bool cutoutUploads(SDL_GPUDevice* device) {
    using namespace vortex;
    sprites::Bank bank;
    bank.images.push_back({{2,2,std::vector<Rgb>(4,{5,6,7})},1,2,{1,1,1,1}});
    gpu::Sprites pass(device);
    if (!pass.initialize(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,bank)) return false;
    std::vector<double> opaque(32,16.);
    sprites::Projection projection{32,32,16,4,opaque.data()};
    std::vector<sprites::Instance> objects{{8,0,0,8,0}};
    const auto prepare = [&](double depth) {
        return pass.prepare({},projection,objects,{{16,0,32,depth}});
    };
    if (!prepare(7)) return false;
    const auto full = pass.uploadBytes();
    if (!prepare(9) || pass.uploadBytes() + 32*sizeof(Uint32) != full) return false;
    // A tie still hides ordinary sprites. Surface impacts query the depth
    // table even when the sprite plane lies in front of the masked wall.
    if (!prepare(8) || pass.uploadBytes() + sizeof(Uint32) != full) return false;
    objects.front().wallImpact = true;
    return prepare(9) && pass.uploadBytes() >= full;
}

bool planeBoundary(SDL_GPUDevice* device,SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    namespace fp=first_person;
    PreparedRayScene scene;
    constexpr double pi=3.14159265358979323846;
    const auto projection=fp::standardProjection(384,150,pi/2,165,70*pi/180,320,320);
    fp::View view{{500,2300,pi/2},projection.columns,256,projection.planeAndSpriteFocal,scene};
    fp::SceneStyle style;
    PlaneBank planes;
    planes.ceiling={128,128,{}};
    for (unsigned i=0;i<128*128;++i) planes.ceiling.pixels.push_back({Uint8(i%128),0,0});
    TextureBank bank;
    fp::WallCatalog walls{&bank,nullptr,{},Rgb{42,43,44}};
    walls.bind(style);
    style.planeRepeat=400;
    style.planes=&planes;
    gpu::SceneMaterials atlas(device,{});
    gpu::SceneRenderer renderer(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    fp::RenderBuffers buffers;
    std::vector<Uint32> pixels;
    // 500 - 37.5 * 91 / 45.5 = 425, exactly texel 8 of the next repeat.
    return fp::render(view,style,pixels,buffers) && (pixels[29*384+154]>>24)==8 &&
        atlas.renderCatalog(renderer,view,style,walls,{1,0}) &&
        centre(device,renderer.colorTarget(),transfer,8,0,154,29);
}

bool regionalPlanes(SDL_GPUDevice* device,SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    namespace fp=first_person;
    gpu::SceneRenderer renderer(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    gpu::SceneMaterials atlas(device,{});
    PreparedRayScene scene;
    fp::View view{{0,5,0},{13,3,1,0,1.3,5,1},2,5,scene};
    fp::SceneStyle style;
    style.planeRepeat=4;
    style.ceilingColor=0x121212ff;
    style.floorColor=0x343434ff;
    planes::RegionSet set;
    std::vector<planes::RegionMaterials> pairs{
        {{nullptr,{1,2,3}},{nullptr,{4,5,6}}},{{nullptr,{7,8,9}},{nullptr,{10,11,12}}}};
    const planes::RegionLayer layer{set,pairs};
    fp::RenderBuffers buffers;
    std::vector<Uint32> pixels;
    const auto frame=[&](double strength=0) {
        FisheyeEffect post({1,strength});
        auto reference=style;
        if (strength) reference.fisheye=&post;
        return fp::renderWithRegions(view,reference,layer,pixels,buffers) &&
               atlas.renderWithRegions(renderer,view,style,layer,{1,strength}) &&
               compareFrame(device,renderer.colorTarget(),transfer,view.projection.width,view.projection.height,pixels);
    };
    PlanarSubdivision graph;
    PlanarFaces faces;
    if (!buildPlanarSubdivision({{0,0},{10,0},{10,10},{0,10},{3,3},{7,3},{7,7},{3,7}},
                                {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4}},graph) ||
        !extractPlanarFaces(graph,faces)) return false;
    const auto a=faces.sides.at(graph.fragments[0][0].edge).left;
    const auto b=faces.sides.at(graph.fragments[4][0].edge).left;
    // X=5 and Y=11-column. The annulus owns both shared endpoints.
    for (const auto& selection:std::vector<std::vector<std::size_t>>{{a,b},{a},{}}) {
        pairs.resize(selection.size());
        if (!set.replaceFaces(graph,faces,selection) || !frame()) return false;
        for (int x=0;x<13;++x) {
            const bool hole=x>=5 && x<8;
            const bool ground=!pairs.empty() && x>0 && x<12 && (!hole || pairs.size()==2);
            if (pixels[x]!=(!ground ? style.ceilingColor : hole ? 0x0a0b0cff : 0x040506ff) ||
                pixels[x+13]!=style.ceilingColor ||
                pixels[x+26]!=(!ground ? style.floorColor : hole ? 0x070809ff : 0x010203ff))
                return SDL_SetError("Incorrect nested ownership at column %d",x);
        }
    }
    // Two touching islands, one with an inner cycle. A branch is not a face.
    if (!buildPlanarSubdivision({{0,0},{10,0},{10,10},{0,10},{1,1},{5,1},{5,5},{1,5},
                                 {9,5},{9,9},{5,9},{2,2},{4,2},{4,4},{2,4},{0,6},{2,6}},
                                {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},
                                 {6,8},{8,9},{9,10},{10,6},{11,12},{12,13},{13,14},{14,11},{15,16}},
                                graph) || !extractPlanarFaces(graph,faces) || faces.faces.size()!=5 ||
        !set.replaceFaces(graph,faces,{4,2,1,3})) return false;
    for (Uint8 tag:std::array<Uint8,4>{11,22,33,44})
        pairs.push_back({{nullptr,{tag,0,0}},{nullptr,{0,tag,0}}});
    view.projection.height=11;
    for (double x:{-2.,0.,2.,5.,12.}) {
        view.camera.x=x;
        if (!frame()) return false;
    }
    pairs.resize(2);
    if (!set.replace({{{0,0},{10,0},{10,5},{0,5}},{{0,5},{10,5},{10,10},{0,10}}})) return false;
    view.camera.x=0;
    if (!frame()) return false;
    const auto generation=atlas.atlasGeneration();
    pairs.pop_back();
    if (atlas.renderWithRegions(renderer,view,style,layer,{1,0}) || atlas.atlasGeneration()!=generation)
        return SDL_SetError("Invalid regional selection published");
    if (!set.replace({{{1,-1},{3,-1},{3,-0.5},{1.5,-0.5},{1.5,0.5},{3,0.5},{3,1},{1,1}}})) return false;
    view.camera={};
    view.projection={9,9,1,0,1.125,4,1};
    view.planeAndSpriteFocal=4;
    const CellLight light{1,0,1,1,0,128,255};
    view.light=&light;
    pairs={{{nullptr,{255,0,0}},{nullptr,{100,50,20}}}};
    if (!frame() || pixels[4]!=0x32190aff || pixels[2]!=0x643214ff || !frame(0.5)) return false;
    view.light=nullptr;
    if (!set.replace({{{-100,-100},{100,-100},{100,100},{-100,100}}})) return false;
    Texture tile;
    for (int size:{13,128}) {
        tile={size,size==13 ? 11 : size,{}};
        for (int y=0;y<tile.height;++y) for (int x=0;x<size;++x)
            tile.pixels.push_back({Uint8(x),Uint8(y),150});
        atlas.invalidate();
        pairs[0]={{&tile},{&tile}};
        if (!frame()) return false;
        if (size==13) {
            // Both rows project Y=-3, hence floor(-3*11/4)=-9, row 2.
            if (pixels[3*9+7]!=0x000296ff || pixels[5*9+7]!=0x000296ff)
                return SDL_SetError("Incorrect negative plane repeat");
            // Repeat the odd tile through both global plane pipelines.
            const PlaneBank bank{{},{},&tile,&tile};
            const auto draw=[&](const fp::View& v,double period) {
                auto global=style;
                global.planeRepeat=period;
                auto reference=global;
                reference.planes=&bank;
                return fp::render(v,reference,pixels,buffers) &&
                       atlas.renderSurfaces(renderer,v,global,pairs[0],{1,0}) &&
                       compareFrame(device,renderer.colorTarget(),transfer,v.projection.width,v.projection.height,pixels);
            };
            // Large, exactly representable indices. The last column
            // projects to -4*11*262144+4 and must sample row 4.
            fp::View farView{{0,4./262144,0},{9,3,1,0,1.125,4,11},22,4,scene};
            if (!draw(farView,11./262144)) return false;
            if (pixels[8]!=0x000496ff || pixels[26]!=0x000496ff)
                return SDL_SetError("Incorrect distant plane repeat");
            farView.camera={};
            if (!draw(farView,0x1p-30)) return false; // Whole repeats beyond UINT32_MAX.
            farView.camera={0x1p34+.25,-0x1p34,0};
            if (!draw(farView,4)) return false;
            PreparedRayScene room;
            room.walls.push_back(prepareRaySurface({-8,-8},{-8,8},{},0,16));
            room.walls.push_back(prepareRaySurface({8,8},{8,-8},{},0,16));
            fp::View lit{{},view.projection,2,4,room};
            fp::RayLighting::Options options;
            options.ambient=lighting::Color{.5f,.5f,.5f};
            fp::RayLighting field(room,2,4,1,options);
            lit.radiance=&field;
            field.update(room,{},0);
            if (!draw(lit,4)) return false;
            field.setAmbient({.25f,.5f,.125f});
            field.update(room,{},0);
            if (!draw(lit,4)) return false;
        }
        const auto generation=atlas.atlasGeneration();
        view.camera.x=0.25;
        if (!frame() || !frame(.5) || atlas.atlasGeneration()!=generation) return false;
    }
    Texture invalid;
    pairs[0].floor.texture=&invalid;
    if (atlas.renderWithRegions(renderer,view,style,layer,{1,0})) return false;
    pairs[0].floor.texture=&tile;
    if (!frame()) return false;
    tile.pixels.assign(tile.pixels.size(),{24,118,221});
    atlas.invalidate();
    if (!frame() || pixels[0]!=0x1876ddff) return false;

    // One full-width interval per row per side, distinct tiles on each side.
    pairs[0]={{nullptr,{23,45,67}},{nullptr,{78,90,12}}};
    for (int n:{119,120,121,1024}) {
        view.projection={8,n*2,1,0,1,4,1};
        if (!frame()) return false;
        const auto generation=atlas.atlasGeneration();
        std::swap(pairs[0].floor,pairs[0].ceiling);
        if (!frame() || atlas.atlasGeneration()!=generation) return false;
    }
    return true;
}

bool elevatedRegions(SDL_GPUDevice* device, SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    namespace fp = first_person;
    gpu::SceneRenderer renderer(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    gpu::SceneMaterials atlas(device,{});
    PreparedRayScene scene;
    fp::View view{{},{128,100,1,0,1,64,32},64,64,scene};
    view.wallAttenuation.ambient = 1;
    TextureBank textures;
    textures.textures = {{1,4,{{210,0,0},{211,0,0},{212,0,0},{213,0,0}}},{1,1,{{0,215,0}}}};
    fp::WallCatalog catalog{&textures};
    std::vector<fp::VerticalBand> bands;
    std::vector<std::uint8_t> mask{1,0,1,0};
    fp::MaskedWallLayer walls{scene.walls,[](const void* ctx,std::uint16_t) {
        return static_cast<const std::vector<std::uint8_t>*>(ctx);
    },&mask,&bands};
    sprites::Bank bank;
    bank.images.push_back({{2,2,std::vector<Rgb>(4,{0,0,255})},1,2,{1,0,1,1}});
    std::vector<sprites::Instance> objects{{96,0,0,64,0}};
    fp::SpriteLayer sprites{&bank,&objects};
    fp::SceneStyle style;
    style.layers = &sprites;
    style.layerCount = 1;
    style.planeRepeat = 64;
    style.maskedWalls = &walls;
    style.floorColor = 0x112233ff;
    style.ceilingColor = 0x443322ff;
    catalog.bind(style);
    planes::RegionSet set;
    if (!set.replace({{{-16,-128},{64,-128},{64,128},{-16,128}},
                      {{64,-128},{128,-128},{128,128},{64,128}}})) return false;
    std::vector<planes::RegionMaterials> pairs{
        {{nullptr,{1,2,3}},{nullptr,{4,5,6}}},{{nullptr,{7,8,9}},{nullptr,{10,11,12}}}};
    std::vector<VerticalRange> heights{{0,64},{16,48}};
    fp::RegionLayer layer{set,pairs,&heights};
    std::vector<Uint32> pixels;
    fp::RenderBuffers buffers;
    for (auto space : {VerticalRange{16,48},{-24,64},{0,48},{16,64},{0,64,true},{80,128},{0,64}}) {
        heights[1] = space;
        for (bool masked : {false,true}) {
            bands.clear();
            fp::appendBoundary(bands,{64,-128},{64,128},{},{heights[0]},{space,0,1,1});
            if (masked) {
                fp::appendBoundary(bands,{48,-128},{48,128},{},{heights[0],0,0,0,0},{heights[0]});
                bands.back().masked = true;
            }
            fp::appendBoundary(bands,{128,-128},{128,128},{},{space,0,0,0,1},{space});
            objects.front().flipX = masked;
            objects.front().flipY = !masked;
            for (int w : {128,97}) {
                view.projection.width = w;
                view.projection.plane = w/128.;
                view.projection.height = w==128 ? 100 : 65;
                if (!fp::renderWithRegions(view,style,layer,pixels,buffers) ||
                    !atlas.renderCatalogWithRegions(renderer,view,style,catalog,layer,{1,0}) ||
                    !compareFrame(device,renderer.colorTarget(),transfer,w,view.projection.height,pixels))
                    return false;
            }
        }
    }
    return atlas.atlasGeneration() == 1;
}

bool maskedWalls(SDL_GPUDevice* device, SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    namespace fp = first_person;
    TextureBank textures;
    textures.textures = {{2, 4, std::vector<Rgb>(8, {255, 0, 0})}, {1, 1, {{0, 255, 0}}}};
    fp::WallCatalog catalog{&textures};
    PreparedRayScene scene;
    scene.walls.push_back(prepareRaySurface({16, 16}, {16, -16}, {}, 1, 1));
    std::vector<PreparedRaySurface> faces{prepareRaySurface({4, 4}, {4, -4}, {}, 0, 1)};
    std::vector<std::uint8_t> mask{1, 0, 0, 1, 1, 0, 0, 1};
    const fp::MaskedWallLayer walls{faces, [](const void* context, std::uint16_t) {
        return static_cast<const std::vector<std::uint8_t>*>(context);
    }, &mask};
    sprites::Bank sprites;
    sprites.images.push_back({{2, 2, std::vector<Rgb>(4, {0, 0, 255})}, 1, 2, {1, 1, 1, 1}});
    std::vector<sprites::Instance> objects{{8, 0, 0, 8, 0}};
    const fp::SpriteLayer layer{&sprites, &objects};
    PlaneBank planes{{1, 1, {{21, 22, 23}}}, {1, 1, {{41, 42, 43}}}};
    fp::SceneStyle style;
    style.layers = &layer;
    style.layerCount = 1;
    style.planes = &planes;
    style.planeRepeat = 8;
    style.maskedWalls = &walls;
    catalog.bind(style);
    fp::View view{{}, {32, 32, 1, 0, 1, 16, 4}, 8, 16, scene};
    view.wallAttenuation.ambient = 1;
    gpu::SceneRenderer renderer(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    gpu::SceneMaterials atlas(device, {});
    std::vector<Uint32> pixels;
    fp::RenderBuffers buffers;
    vortex::planes::RegionSet set;
    if (!set.replace({{{0,-128},{128,-128},{128,128},{0,128}}})) return false;
    const std::vector<vortex::planes::RegionMaterials> pairs{{{&planes.floor},{&planes.ceiling}}};
    const fp::RegionLayer layerRegions{set,pairs};
    const auto frame = [&] {
        auto bounded=style;
        bounded.planes=nullptr;
        return fp::render(view, style, pixels, buffers) &&
               atlas.renderCatalog(renderer, view, style, catalog, {1, 0}) &&
               compareFrame(device, renderer.colorTarget(), transfer, 32, 32, pixels) &&
               fp::renderWithRegions(view,bounded,layerRegions,pixels,buffers) &&
               atlas.renderCatalogWithRegions(renderer,view,bounded,catalog,layerRegions,{1,0}) &&
               compareFrame(device,renderer.colorTarget(),transfer,32,32,pixels);
    };
    if (!frame() || pixels[10 * 32 + 10] != 0x0000ffff || pixels[20 * 32 + 10] != 0xff0000ff ||
        pixels[15 * 32 + 3] != 0x00ff00ff) return false;
    // Uneven worker ranges, horizon skip, same-depth cutouts, resize,
    // a failed draw and retry. Compare every channel to the CPU route.
    for (unsigned count : {1u, 4u}) {
        fp::RenderWorkers workers(count);
        gpu::SceneRenderer parallel(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, workers);
        auto bounded = style;
        bounded.planes = nullptr;
        auto wide = view;
        const auto draw = [&] {
            return atlas.renderCatalogWithRegions(parallel, wide, bounded, catalog, layerRegions, {1,0});
        };
        wide.projection = {641, 361, 1, 0, 1, 320, 4};
        wide.planeAndSpriteFocal = 320;
        auto validMask = mask;
        mask.clear();
        if (draw()) return false;
        mask = validMask;
        for (int height : {360, 361}) {
            wide.projection.height = height;
            for (double x : {3., 4., 8., 17.}) {
                objects.front().x = x;
                if (!fp::renderWithRegions(wide,bounded,layerRegions,pixels,buffers) || !draw() ||
                    !compareFrame(device,parallel.colorTarget(),transfer,641,height,pixels)) return false;
            }
        }
    }
    objects.front().x = 4;
    if (!frame() || pixels[20 * 32 + 10] != 0xff0000ff) return false;
    objects.front().x = 3;
    if (!frame() || pixels[20 * 32 + 10] != 0x0000ffff) return false;
    objects.front().x = 8;
    faces.push_back(prepareRaySurface({5, 6}, {11, -11}, {}, 0, 1));
    if (!frame()) return false;
    mask.clear();
    if (atlas.renderCatalog(renderer, view, style, catalog, {1, 0})) return false;
    mask.assign(8, 0);
    if (!frame()) return false;

    // Distinct ray distances can encode to the same D32 value. The double
    // comparison must still win, including the opaque tie at exactly 16.
    objects.clear();
    mask.assign(8, 1);
    faces = {prepareRaySurface({16, 16}, {16, -16}, {}, 0, 1)};
    if (!frame() || pixels[16 * 32 + 16] != 0x00ff00ff) return false;
    constexpr double nearer = 16 - 1e-8;
    faces = {prepareRaySurface({nearer, 16}, {nearer, -16}, {}, 0, 1)};
    if (!frame() || pixels[16 * 32 + 16] != 0xff0000ff) return false;
    scene.walls.clear();
    if (!frame()) return false;
    style.maskedWalls = nullptr;
    return frame();
}

bool wallBoundary(SDL_GPUDevice* device,SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    // At pixel centre 4.5 the binary64 reference for top 2.3, bottom 5.9
    // selects row 10. Rounding the two shader coefficients first selects 11.
    Texture stripe{1,18,std::vector<Rgb>(18,{0,255,0})};
    stripe.pixels[10]={255,0,0};
    gpu::Materials materials(device);
    if (!materials.initialize({{&stripe,{}}})) return false;
    PreparedRayScene scene;
    scene.walls.push_back(prepareRaySurface({10,-100},{10,100},{0,0},0,1));
    first_person::View view{{},{8,10,1,0,1,3,3},12,3,scene};
    view.wallAttenuation.ambient=1;
    first_person::SceneStyle style;
    style.wallMaterial=[](const void* ctx,const RayHit&) {
        return first_person::WallSample{static_cast<const Texture*>(ctx),0,{}};
    };
    style.wallContext=&stripe;
    std::vector<std::uint32_t> cpu;
    first_person::RenderBuffers buffers;
    if (!first_person::render(view,style,cpu,buffers) || cpu[4*8+4]!=0xff0000ff)
        return SDL_SetError("CPU wall boundary changed");
    gpu::SceneRenderer renderer(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    return renderer.render(view,style,materials,[](const void*,const RayHit&) {
        return gpu::WallTexels{0,0,18};
    },nullptr,{},{},{1,0}) && centre(device,renderer.colorTarget(),transfer,255,0,4,4);
}

bool materialPatches(SDL_GPUDevice* device,SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    const Texture red{1,1,{{255,0,0}}}, green{1,1,{{0,255,0}}}, blue{1,1,{{0,0,255}}};
    TextureBank bank;
    bank.textures={red,green};
    gpu::Materials atlas(device);
    if (!atlas.initialize({{&bank.textures[0],{},bank.stamp(0)}})) return false;
    auto* texture=atlas.binding().texture;
    const auto matches=[&](unsigned slot,Uint32 rgba) {
        return atlas.synchronize(bank,{{slot,0}}) && atlas.binding().texture==texture &&
               compareFrame(device,texture,transfer,1,1,{rgba});
    };
    if (!matches(1,0x00ff00ff)) return false;
    const TexturePatch patches[]={{1,&blue,0,0},{0,&blue,1,0}};
    if (bank.applyPatches(patches,2) || bank.revision || !matches(1,0x00ff00ff)) return false;
    if (!bank.applyPatches(patches,1) || !matches(1,0x0000ffff)) return false;
    const auto previous=bank.revision;
    if (!bank.applyPatches(patches,1) || bank.revision!=previous) return false;
    if (!atlas.update(0,red) || !matches(1,0x0000ffff)) return false;
    TextureBank replacement;
    replacement.textures={red,red};
    bank=replacement;
    return matches(1,0xff0000ff);
}

bool catalogPlayback(SDL_GPUDevice* device,SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    // At depth four a centered 8x8 leaf fills the 8x8 view. Its original
    // 16-unit span is half retracted, selecting columns 0,0,1,1,2,2,3,3.
    struct Face { Point a,b; std::uint16_t material; };
    struct Group { std::array<Face,1> faces; };
    const std::vector<Group> groups{{{{{{4,12},{4,-4},0}}}}};
    PreparedRayScene scene;
    prepareOpeningSurfaces(scene,{0,0},groups,[](const auto&){return .5;});
    first_person::View view{{},{8,8,1,0,1,4,4},8,4,scene};
    view.wallAttenuation.ambient=1;
    first_person::SceneStyle style;
    TextureBank bank,images;
    bank.textures={{8,1,{{40,0,0},{80,0,0},{120,0,0},{160,0,0},{},{},{},{}}},
                   {},{1,1,{{0,255,0}}}};
    images.textures={{1,1,{{0,0,255}}},{1,1,{{255,255,0}}}};
    first_person::WallCatalog walls{&bank,nullptr,{},Rgb{42,43,44}};
    walls.bind(style);
    gpu::SceneMaterials materials(device,{});
    gpu::SceneRenderer renderer(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    const auto frame=[&](std::array<Uint32,4> row) {
        std::vector<Uint32> expected(64),cpu;
        first_person::RenderBuffers buffers;
        for (unsigned i=0;i<64;++i) expected[i]=row[i%8/2];
        if (!first_person::render(view,style,cpu,buffers) || cpu!=expected)
            return SDL_SetError("CPU catalog geometry or revision changed");
        return materials.renderCatalog(renderer,view,style,walls,{1,0}) &&
               compareFrame(device,renderer.colorTarget(),transfer,8,8,expected);
    };
    const auto flat=[&](Uint32 pixel){return frame({pixel,pixel,pixel,pixel});};
    if (!frame({0x280000ff,0x500000ff,0x780000ff,0xa00000ff})) return false;
    const auto initial=materials.atlasGeneration();
    TextureAnimation clock(2,.125);
    const auto patches=[](unsigned tick){return std::array<TexturePlacement,1>{{{0,tick,1,0}}};};
    if (!clock.update(0,bank,images,patches) || !frame({0x280000ff,0x0000ffff,0x780000ff,0xa00000ff}) ||
        !clock.update(.125,bank,images,patches) || !frame({0x280000ff,0xffff00ff,0x780000ff,0xa00000ff}))
        return false;
    walls.overrideTexture=&bank.textures[2];
    if (!flat(0x00ff00ff)) return false;
    walls.overrideTexture=&bank.textures[1]; // Invalid override, automatic fallback.
    if (!flat(0x2a2b2cff) || materials.atlasGeneration()!=initial) return false;
    walls.overrideTexture=nullptr;
    TextureBank replacement;
    replacement.textures={{1,1,{{255,0,255}}}};
    bank=replacement; // Same address, new generation, different layout.
    if (!flat(0xff00ffff) || materials.atlasGeneration()!=initial+1) return false;
    walls.bank=nullptr;
    return flat(0x2a2b2cff);
}

bool sceneUpdates(SDL_GPUDevice* device,SDL_GPUTransferBuffer* transfer) {
    using namespace vortex;
    gpu::SceneRenderer renderer(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    gpu::Materials materials(device);
    if(!materials.initialize({{nullptr,{0,0,0}}}) || !renderer.resize(8,8)) return false;
    auto* previous=renderer.colorTarget();
    if(renderer.resize(0,8) || previous!=renderer.colorTarget()) return false;
    std::unique_ptr<gpu::Materials> resident;
    Texture texture{1,1,{{1,2,3}}};
    const std::vector<gpu::SurfaceMaterial> sources{{&texture,{}}};
    if(!gpu::Materials::replace(resident,device,sources)) return false;
    const auto binding=resident->binding().texture;
    texture.width=2; // Invalid length is rejected before a GPU allocation.
    if(gpu::Materials::replace(resident,device,sources) || binding!=resident->binding().texture) return false;
    texture.pixels.push_back({4,5,6});
    if(!gpu::Materials::replace(resident,device,sources) || resident->tile(0).width!=2) return false;
    PreparedRayScene scene;
    first_person::View view{{},{32,32,1,0,1,16,0},2,16,scene};
    sprites::Image image{{2,2,std::vector<Rgb>(4,{255,0,0})},1,1,{1,1,1,1}};
    sprites::Bank bank{{image}},other{{image}};
    std::vector<sprites::Instance> objects{{4,0,0,2,0}};
    first_person::SpriteLayer layers[]={{&bank,&objects},{&other,nullptr}};
    first_person::SceneStyle style;
    style.ceilingColor=0x12345678;style.floorColor=0xabcdef98;
    style.planeRepeat=1;
    const auto comparePlanes = [&](int height, int mask) {
        auto planeStyle = style;
        auto planeView = view;
        PlaneBank planes{};
        Texture black{1,1,{{0,0,0}}};
        if(mask&1) planes.floor=black;
        if(mask&2) planes.ceiling=black;
        planeStyle.planes=mask ? &planes : nullptr;
        planeView.projection.height = height;
        planeView.projection.eyeHeight = 1;
        first_person::RenderBuffers buffers;
        std::vector<std::uint32_t> reference;
        if(!first_person::render(planeView,planeStyle,reference,buffers) ||
           !renderer.render(planeView,planeStyle,materials,[](const void*,const RayHit&){return gpu::WallTexels{};},
                            nullptr,mask&1 ? materials.tile(0) : gpu::PlaneTile{},
                            mask&2 ? materials.tile(0) : gpu::PlaneTile{},{1,0})) return false;
        return compareFrame(device, renderer.colorTarget(), transfer, 32, height, reference);
    };
    for (int height : {31, 32}) {
        for (int mask = 0; mask < 4; ++mask) {
            if (!comparePlanes(height, mask)) return false;
        }
    }
    style.layers=layers;style.layerCount=2;
    scene.walls.push_back(prepareRaySurface({8,-3},{8,3},{0,0},0,6));
    first_person::RenderBuffers buffers;
    std::vector<std::uint32_t> reference;
    if(!first_person::render(view,style,reference,buffers) ||
       !renderer.render(view,style,materials,[](const void* ctx,const RayHit&) {
           return static_cast<const gpu::Materials*>(ctx)->wall(0,0);
       },&materials,{},{},{1,0}) ||
       !compareFrame(device,renderer.colorTarget(),transfer,32,32,reference)) return false;
    {
        // Stationary paint keeps one depth row and one receiver row. Even a
        // change of ambient should upload only the light map after warm-up.
        first_person::RayLighting::Options options;
        options.ambient=lighting::Color{.5f,.5f,.5f};
        first_person::RayLighting light(scene,2,2,.25,options);
        auto litView=view;
        litView.radiance=&light;
        std::vector<effects::Decal> paint(1);
        auto& mark=paint.front();
        mark.point={8,0,1};
        mark.normal={-1,0,0};
        mark.surface=effects::Surface::Wall;
        mark.width=mark.height=1.5;
        mark.stain=std::make_shared<effects::StainLayer>();
        mark.stain->texels.fill({0,255,0});
        mark.stain->left=mark.stain->top=0;
        mark.stain->right=mark.stain->bottom=32;
        const decals::Material ink{{0,192,0},{0,192,0},255};
        auto painted=style;
        painted.decals=&paint;
        painted.decalMaterials=&ink;
        painted.decalMaterialCount=1;
        painted.layerCount=0;
        const auto draw=[&] {
            light.update(scene,{},0);
            return renderer.render(litView,painted,materials,[](const void* ctx,const RayHit&) {
                return static_cast<const gpu::Materials*>(ctx)->wall(0,0);
            },&materials,{},{},{1,0});
        };
        if (!draw() || !renderer.paintStats().visible || !renderer.paintStats().frameBytes) return false;
        light.setAmbient({.12f,.12f,.12f});
        if (!draw()) return false;
        const auto stats=renderer.paintStats();
        if (stats.frameBytes || stats.tileBytes || stats.paletteBytes)
            return SDL_SetError("Stationary lit paint uploaded unchanged data");
        renderer.clearPaint();
    }
    scene.walls.clear();
    auto frame=[&](Uint8 red,Uint8 green) {
        return renderer.render(view,style,materials,
            [](const void*,const RayHit&){return gpu::WallTexels{};},nullptr,{},{},{1,0})
            && centre(device,renderer.colorTarget(),transfer,red,green);
    };
    if(!frame(255,0)) return false;
    std::vector<effects::Decal> marks;
    style.decals=&marks;
    if(!frame(255,0)) return false;
    marks.emplace_back();
    style.decalMaterialCount=1;
    if(frame(255,0)) return false;
    decals::Material markMaterial{};
    style.decalMaterials=&markMaterial;
    if(!frame(255,0)) return false;
    style.decals=nullptr;
    if(!frame(255,0)) return false;
    const auto beforeEdit = renderer.spriteAtlasGeneration();
    bank.editImage(0).texture.pixels.assign(4,{0,255,0});
    if(!frame(0,255) || renderer.spriteAtlasGeneration() != beforeEdit) return false;
    std::vector<gpu::PlaneTile> wide(3, {0, 0, 11000, 10240});
    Uint32 wideWidth{}, wideHeight{};
    if (!gpu::detail::layoutAtlas(wide, wideWidth, wideHeight) || wideWidth != 11000 ||
        wideHeight != 30720 || wide.back().x || wide.back().y != 20480)
        return SDL_SetError("Column wrapping increased the required device dimension");
    // Cross both the column boundary and the height of a single 32k strip.
    sprites::Image strip{{2,2048,std::vector<Rgb>(4096,{0,0,255})},1,1,std::vector<Uint8>(4096,1)};
    bank.images.insert(bank.images.end(),18,strip);
    bank.images.push_back(image);
    bank.version.invalidate();
    objects[0].image=bank.images.size()-1;
    if (!frame(255,0)) return false;
    const auto residentGeneration=renderer.spriteAtlasGeneration();
    bank.editImage(objects[0].image).texture.pixels.assign(4,{0,255,0});
    if (!frame(0,255) || residentGeneration!=renderer.spriteAtlasGeneration()) return false;
    bank.editImage(objects[0].image)=image;
    std::vector<gpu::SurfaceMaterial> tall(18,{&strip.texture,{}});
    gpu::Materials columns(device);
    if (!columns.initialize(tall) || !columns.tile(17).x ||
        columns.wall(17,1).x!=int(columns.tile(17).x)+1 || !columns.update(17,strip.texture))
        return SDL_SetError("Multi-column materials");

    if(!frame(255,0)) return false;
    objects[0].image=0;
    bank=other;
    // Check both the replacement and the first frame with the resident atlas.
    for (int repeat = 0; repeat < 2; ++repeat)
        if (!frame(255, 0)) return false;
    other.images[0].texture.pixels.assign(4,{0,255,0});
    other.version.invalidate();
    auto overlay=objects;
    layers[1].objects=&overlay;
    if(!frame(255,0)) return false; // Equal depth retains the first opaque sample.
    const auto generation=renderer.spriteAtlasGeneration();
    std::swap(layers[0],layers[1]);
    if(!frame(0,255)) return false;
    if(renderer.spriteAtlasGeneration()!=generation) return false;
    other.images[0].indices.assign(4,0);
    other.version.invalidate();
    return frame(255,0);
}
}
int main(int argc,char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--software-window") {
        if (!SDL_Init(SDL_INIT_VIDEO)) return 77;
        const bool ok = softwareWindow();
        SDL_Quit();
        return ok ? 0 : 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--postprocess-inputs")
        return postprocessInputs() ? 0 : 1;
    const bool overlayOnly=argc==2 && std::string_view(argv[1])=="--overlay";
    if (argc>1 && !overlayOnly) return 1;
    if(!SDL_Init(SDL_INIT_VIDEO)) return 77;
    auto* device=SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_MSL|SDL_GPU_SHADERFORMAT_SPIRV|SDL_GPU_SHADERFORMAT_DXIL,false,nullptr);
    if(!device) { SDL_Quit(); return 77; }
    SDL_GPUTransferBufferCreateInfo info{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, downloadPixels * 4, 0};
    auto* transfer=SDL_CreateGPUTransferBuffer(device,&info);
    const bool ok=transfer && indexedResolution(device,transfer) && overlayComposition(device,transfer) &&
        (overlayOnly || (absentSpriteSlot(device) && particleResidency(device,transfer) &&
         mappedPanorama(device,transfer) && gridAndBillboardScene(device,transfer) && preparedSpans(device,transfer) &&
         pairedTiles(device,transfer) && editedGridSlot(device,transfer) && materialPatches(device,transfer) &&
         catalogPlayback(device,transfer) && cutoutUploads(device) && planeBoundary(device,transfer) && regionalPlanes(device,transfer) && elevatedRegions(device,transfer) && maskedWalls(device,transfer) && wallBoundary(device,transfer) && sceneUpdates(device,transfer)));
    if(!ok) std::fprintf(stderr,"%s\n",SDL_GetError());
    if(transfer) SDL_ReleaseGPUTransferBuffer(device,transfer);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
    return ok ? 0 : 1;
}
