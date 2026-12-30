#include "vortex/gpu/scene_renderer.h"
#include "resident_buffer.h"
#include <vortex/render/first_person/ray_lighting.h>

#include "../render/first_person/planes/elevation_rows.h"
#include "../render/first_person/regional_work.h"
#include "vortex/gpu/diagnostics.h"
#include "vortex/gpu/render_pass.h"
#include "vortex/render/first_person/sprites/sprite_types.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace vortex::gpu {
struct SceneRenderer::Lighting {
    explicit Lighting(SDL_GPUDevice* d) : probes{d}, walls(d), planes(d) {}
    detail::Buffer probes;
    std::uint64_t identity{};
    Walls walls;
    Planes planes;
};

SceneRenderer::SceneRenderer(SDL_GPUDevice* d, SDL_GPUTextureFormat f) : device(d), format(f) {}
SceneRenderer::SceneRenderer(SDL_GPUDevice* d, SDL_GPUTextureFormat f, first_person::RenderWorkers& workers)
    : SceneRenderer(d,f) {
    regional = std::make_unique<vortex::detail::RegionalWork>(workers);
}
SceneRenderer::~SceneRenderer() {
    if(worldColor) SDL_ReleaseGPUTexture(device,worldColor);
    if(depth) SDL_ReleaseGPUTexture(device,depth);
}
bool SceneRenderer::initialize() {
    if (!device) return false;
    if (!wallsReady) wallsReady=walls.initialize(format);
    if (wallsReady && !planesReady) planesReady=planes.initialize(format);
    return planesReady;
}
bool SceneRenderer::resize(int w,int h) {
    if(!device || w<=0 || h<=0) return false;
    if(width==w && height==h) return true;
    SDL_GPUTextureCreateInfo t{};
    t.type=SDL_GPU_TEXTURETYPE_2D;t.format=format;
    t.width=w;t.height=h;t.num_levels=t.layer_count_or_depth=1;
    t.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
    auto* color=SDL_CreateGPUTexture(device,&t);
    if(!color) return false;
    t.format=SDL_GPU_TEXTUREFORMAT_D32_FLOAT;t.usage=SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    auto* z=SDL_CreateGPUTexture(device,&t);
    if(!z) {SDL_ReleaseGPUTexture(device,color);return false;}
    if(worldColor) SDL_ReleaseGPUTexture(device,worldColor);
    if(depth) SDL_ReleaseGPUTexture(device,depth);
    worldColor=color;depth=z;width=w;height=h;
    return true;
}
void SceneRenderer::collectBanks(const first_person::SceneStyle& style) {
    sources.clear();
    for (std::size_t i=0;i<style.layerCount;++i) {
        const auto* bank=style.layers[i].bank;
        if (bank && !bank->images.empty()) sources.push_back(bank);
    }
    std::sort(sources.begin(),sources.end(),[](auto* a,auto* b) {
        return a->version.identity<b->version.identity;
    });
    sources.erase(std::unique(sources.begin(),sources.end()),sources.end());
    requested.clear();
    for (const auto* bank:sources) requested.emplace_back(bank->version.identity,bank->images.size());
}

namespace {
// Banks are in atlas order. Publish a bank's revision only after all of its
// edits succeed, so an interrupted upload is retried on the next frame.
template<class ImageEdit, class BankDone>
bool visitSpriteChanges(const std::vector<const sprites::Bank*>& sources,
                        const std::vector<std::uint64_t>& revisions, ImageEdit edit, BankDone done) {
    std::size_t base = 0;
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const auto& bank = *sources[i];
        if (revisions[i] != bank.version.value) {
            for (std::size_t j = 0; j < bank.images.size(); ++j) {
                if (bank.imageRevision(j) <= revisions[i]) continue;
                if (!edit(base + j, bank.images[j])) return false;
            }
            done(i, bank.version.value);
        }
        base += bank.images.size();
    }
    return true;
}
}

bool SceneRenderer::atlasLayoutChanged() const {
    // Preflight every edit before uploading any. A later layout mismatch
    // requires replacement of the entire atlas.
    if (requested != resident) return true;
    const auto fits = [&](std::size_t slot, const sprites::Image& image) {
        const auto& old = merged->images[slot];
        return old.texture.width == image.texture.width && old.texture.height == image.texture.height &&
               old.texture.pixels.size() == image.texture.pixels.size() && old.indices.size() == image.indices.size();
    };
    return !visitSpriteChanges(sources, revisions, fits, [](std::size_t, std::uint64_t) {});
}

bool SceneRenderer::replaceSpriteAtlas() {
    auto next=std::make_unique<sprites::Bank>();
    std::vector<std::uint64_t> nextRevisions;
    nextRevisions.reserve(sources.size());
    for (const auto* bank:sources) {
        next->images.insert(next->images.end(),bank->images.begin(),bank->images.end());
        nextRevisions.push_back(bank->version.value);
    }
    auto nextResident=requested;
    std::unique_ptr<Sprites> pass;
    if (!next->images.empty()) {
        pass=std::make_unique<Sprites>(device);
        if (!pass->initialize(format,*next)) return false;
    }
    spritePass=std::move(pass);
    merged=std::move(next);
    resident.swap(nextResident);
    revisions.swap(nextRevisions);
    ++atlasGeneration_;
    return true;
}

bool SceneRenderer::refreshSpriteImages() {
    const auto refresh = [&](std::size_t slot, const sprites::Image& image) {
        auto& old = merged->images[slot];
        const bool changed = sprites::validMaskedImage(image) &&
            (image.indices != old.indices || std::memcmp(image.texture.pixels.data(),
                old.texture.pixels.data(), image.texture.pixels.size() * sizeof(Rgb)) != 0);
        if (changed) {
            if (!spritePass->updateImage(slot, image)) return false;
            old = image;
        } else {
            old.anchorX = image.anchorX;
            old.anchorY = image.anchorY;
        }
        return true;
    };
    return visitSpriteChanges(sources, revisions, refresh, [&](std::size_t bank, std::uint64_t revision) {
        revisions[bank] = revision;
    });
}

bool SceneRenderer::prepareLayers(const first_person::SceneStyle& style) {
    if (style.layerCount && !style.layers) return SDL_SetError("Missing sprite layers");
    collectBanks(style);
    if (atlasLayoutChanged()) {
        if (!replaceSpriteAtlas()) return false;
    } else if (!refreshSpriteImages()) return false;
    objects.clear();
    for (std::size_t i=0;i<style.layerCount;++i) {
        const auto& layer=style.layers[i];
        if (!layer.bank || !layer.objects || layer.bank->images.empty()) continue;
        std::size_t offset=0;
        for (auto key:resident) {
            if (key.first==layer.bank->version.identity) break;
            offset+=key.second;
        }
        for (auto object:*layer.objects) if (object.image<layer.bank->images.size()) {
            object.image+=offset;
            object.selfLit |= layer.selfLit;
            objects.push_back(object);
        }
    }
    return true;
}
bool SceneRenderer::render(const first_person::View& v,const first_person::SceneStyle& style,
                           const Materials& atlas,ResolveWall resolve,const void* context,
                           PlaneTile floor,PlaneTile ceiling,FisheyeEffect::Settings settings) {
    return renderScene(v,style,atlas,resolve,context,floor,ceiling,settings,nullptr);
}

bool SceneRenderer::renderWithRegions(const first_person::View& v,const first_person::SceneStyle& style,
                                      const Materials& atlas,ResolveWall resolve,const void* context,
                                      const planes::RegionLayer& layer,const std::vector<RegionSlots>& slots,
                                      FisheyeEffect::Settings settings, PlaneTile background) {
    if (!first_person::validRegionalInputs(v,style,layer) || slots.size()!=layer.geometry.size())
        return SDL_SetError("Invalid regional scene or material count");
    const auto& backdrop = layer.backdrop;
    if (backdrop.texture) {
        if (!atlas.contains(background) || background.width != Uint32(backdrop.texture->width) ||
            background.height != Uint32(backdrop.texture->height)) return SDL_SetError("Invalid backdrop tile");
        background.x += backdrop.first;
        background.width = backdrop.columns;
        background.height = backdrop.rows;
    } else background = {};
    for (const auto& pair:slots)
        if (pair.floor>=atlas.tileCount() || pair.ceiling>=atlas.tileCount())
            return SDL_SetError("Unknown regional atlas slot");

    const auto& p=v.projection;
    const planes::Projection projection{p.width,p.height,v.planeAndSpriteFocal,p.eyeHeight,
                                        v.wallHeight,v.light,v.lightField};
    const auto append = [&](Planes::Group& group, const planes::Row& row, planes::RegionInterval run,int y) {
        const auto& materials = layer.materials[run.region];
        const auto& surface = row.ceiling ? materials.ceiling : materials.floor;
        planes::visitCoverage(surface,row,run.begin,run.end,style.planeRepeat,[&](int first,int past) {
            planes::visitLightSpans(row,first,past,projection.lighting(),[&](int a,int b,unsigned gain) {
                group.spans.push_back({Uint32(a),Uint32(b),Uint32(y),gain});
            });
        });
    };
    // Ownership is disjoint before depth testing. Group even nonadjacent runs
    // using the same atlas slot, independent of region and side.
    if (layer.elevations) {
        planes::ElevationRows rows(layer,p.eyeHeight);
        std::map<std::pair<std::size_t,double>,std::size_t> indices;
        std::vector<Planes::Group> groups;
        for (int y=0;y<p.height;++y) {
            const auto emit=[&](const planes::Row& row, planes::RegionInterval run, double z) {
                const auto& pair=slots[run.region];
                const auto id=row.ceiling ? pair.ceiling : pair.floor;
                const auto distance=std::abs(z-p.eyeHeight);
                const auto index=indices.emplace(std::make_pair(id,distance),groups.size());
                if (index.second) groups.push_back({atlas.tile(id),{},distance});
                auto& group=groups[index.first->second];
                append(group,row,run,y);
            };
            if (!rows.visit(v.camera,projection,y,emit))
                return SDL_SetError("Invalid elevated projection at row %d",y);
        }
        return renderScene(v,style,atlas,resolve,context,{},{},settings,&groups,true,background,backdrop.full);
    }
    std::vector<Planes::Group> groups(atlas.tileCount());
    const bool parallel=regional && regional->pool && p.height>=360 && !slots.empty();
    if (parallel && !regional->project(v.camera,projection,layer.geometry))
        return SDL_SetError("Regional projection failed");
    planes::RegionScratch scratch;
    std::vector<planes::RegionInterval> intervals;
    for (int y=0;!slots.empty() && y<p.height;++y) {
        if (p.height%2 && y==p.height/2) continue;
        const auto row=parallel ? regional->rows[y].projection : planes::projectRow(v.camera,projection,y);
        if (!row || (!parallel && !scratch.intervals(layer.geometry,*row,p.width,intervals)))
            return SDL_SetError("Regional projection failed at row %d",y);
        for (const auto& run:parallel ? regional->rows[y].intervals : intervals) {
            const auto& pair=slots[run.region];
            const auto id=row->ceiling ? pair.ceiling : pair.floor;
            auto& group=groups[id];
            group.tile=atlas.tile(id);
            append(group,*row,run,y);
        }
    }
    return renderScene(v,style,atlas,resolve,context,{},{},settings,&groups,false,background,backdrop.full);
}

bool SceneRenderer::renderScene(const first_person::View& v,const first_person::SceneStyle& style,
                                const Materials& atlas,ResolveWall resolve,const void* context,
                                PlaneTile floor,PlaneTile ceiling,FisheyeEffect::Settings settings,
                                const std::vector<Planes::Group>* groups,bool elevated,PlaneTile background,bool full) {
    const auto& p=v.projection;
    if (!groups && style.maskedWalls && style.maskedWalls->bands)
        return SDL_SetError("Vertical bands require regional elevations");
    if (!initialize() || !resize(p.width,p.height) || !prepareLayers(style)) return false;
    if (v.radiance && (groups || style.maskedWalls || v.wallBase || v.wallRows))
        return SDL_SetError("Ray lighting requires opaque full-height segments");
    if (v.radiance && !lighting) {
        auto next = std::make_unique<Lighting>(device);
        if (!next->walls.initializePipeline(format,false,true) ||
            !next->planes.initializePipeline(format,false,true)) return false;
        lighting = std::move(next);
    }
    auto& wallPass = v.radiance ? lighting->walls : walls;
    auto& planePass = v.radiance ? lighting->planes : planes;
    if (regional && regional->pool && groups && !elevated) {
        if (!wallPass.prepareRanges(v,resolve,context,depths,style,maskedDepths,*regional->pool)) return false;
    } else if (!wallPass.prepare(v, resolve, context, depths, style, maskedDepths)) return false;
    if (spritePass) {
        const sprites::Projection projection{width, height, v.planeAndSpriteFocal, p.eyeHeight, depths.data(),
                                             v.spriteReferenceHeight, v.light, v.lightField, v.radiance};
        if (!spritePass->useSceneDepth(format,elevated)) return false;
        // D32 already contains the visible vertical runs and regional planes.
        // Ordinary billboards need no additional per-pixel rank table.
        if (elevated && std::none_of(objects.begin(),objects.end(),[](const auto& o){return o.wallImpact;}))
            maskedDepths.clear();
        if (!spritePass->prepare(v.camera, projection, objects, maskedDepths)) return false;
    }
    const bool drawPaint=style.decals && !style.decals->empty() && style.decalMaterialCount;
    if(drawPaint) {
        if(!style.decalMaterials) return SDL_SetError("Missing decal material table");
        if(!paintReady) {
            paintReady=paint.initialize(format);
            if(!paintReady) return false;
        }
        palette.assign(style.decalMaterials,style.decalMaterials+style.decalMaterialCount);
        if(!paint.prepare(v,*style.decals,palette,depths) ||
           (v.radiance && !paint.lightReceivers(v,wallPass,format))) {
            gpu::traceOperation("paint preparation failed",device,SDL_GetError());
            return false;
        }
    }
    if(!post.prepare(format,width,height,settings)) return false;
    const bool floorCovered=floor.width && floor.height && p.eyeHeight>0 &&
        style.planeRepeat>0 && std::isfinite(style.planeRepeat) &&
        v.planeAndSpriteFocal>0 && std::isfinite(v.planeAndSpriteFocal);
    const bool fillFloor=!full && !floorCovered && style.floorColor!=style.ceilingColor && height>1;
    if(fillFloor && (!flatFloor || flatFloorColor!=style.floorColor)) {
        auto candidate=std::make_unique<Materials>(device);
        if(!candidate->initializeSamples(1,1,{style.floorColor})) return false;
        flatFloor=std::move(candidate);
        flatFloorColor=style.floorColor;
    }
    auto* cmd=SDL_AcquireGPUCommandBuffer(device);
    if(!cmd) return false;
    const auto cancel = [&] {
        SDL_CancelGPUCommandBuffer(cmd);
        paint.clear();
        return false;
    };
    if (v.radiance) {
        auto& probes = lighting->probes;
        if (v.radiance->map().words.empty() ||
            !probes.sendMap(cmd, &v.radiance->map(), lighting->identity == v.radiance->identity()))
            return cancel();
        wallPass.probes_ = planePass.probes_ = probes.gpu;
    }
    if (!wallPass.upload(cmd) || (spritePass && !spritePass->upload(cmd)) || (drawPaint && !paint.upload(cmd))) {
        gpu::traceOperation("world upload failed", device, SDL_GetError());
        return cancel();
    }
    SDL_GPUColorTargetInfo color{};
    color.texture = post.sceneTarget(worldColor);
    color.cycle = true;
    const auto channel = [&](unsigned shift) { return float((style.ceilingColor >> shift) & 255) / 255; };
    color.clear_color = {channel(24), channel(16), channel(8), channel(0)};
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    if(fillFloor) {
        SDL_GPUBlitInfo fill{};
        fill.source.texture=flatFloor->binding().texture;
        fill.source.w=fill.source.h=1;
        fill.destination.texture=color.texture;
        fill.destination.y=height-height/2;
        fill.destination.w=width;
        fill.destination.h=height/2;
        // A partial Vulkan blit can leave pixels outside its destination
        // undefined. Clear the complete attachment before filling the floor.
        if (!recordRenderPass(cmd,color,nullptr,[](SDL_GPURenderPass*){})) return cancel();
        fill.load_op=SDL_GPU_LOADOP_LOAD;
        SDL_BlitGPUTexture(cmd,&fill);
        color.cycle=false;
        color.load_op=SDL_GPU_LOADOP_LOAD;
    }
    if (background.width) {
        if (color.load_op == SDL_GPU_LOADOP_CLEAR &&
            !recordRenderPass(cmd,color,nullptr,[](SDL_GPURenderPass*){})) return cancel();
        SDL_GPUBlitInfo fill{};
        fill.source.texture = atlas.binding().texture;
        fill.source.x = background.x;
        fill.source.y = background.y;
        fill.source.w = background.width;
        fill.source.h = background.height;
        fill.destination.texture = color.texture;
        fill.destination.w = width;
        fill.destination.h = full ? height : height-height/2;
        fill.load_op = SDL_GPU_LOADOP_LOAD;
        fill.filter = SDL_GPU_FILTER_NEAREST;
        SDL_BlitGPUTexture(cmd,&fill);
        color.cycle = false;
        color.load_op = SDL_GPU_LOADOP_LOAD;
    }
    SDL_GPUDepthStencilTargetInfo z{};
    z.texture = depth;
    z.cycle = true;
    z.load_op = SDL_GPU_LOADOP_CLEAR;
    z.store_op = SDL_GPU_STOREOP_DONT_CARE;
    const bool recorded = recordRenderPass(cmd, color, &z, [&](SDL_GPURenderPass* pass) {
        wallPass.draw(cmd, pass, atlas.binding());
        if (groups || floor.width || ceiling.width) {
            const planes::Projection projection{width, height, v.planeAndSpriteFocal, p.eyeHeight,
                                                 v.wallHeight, v.light, v.lightField, v.radiance};
            planePass.record(cmd, pass, v.camera, projection, style.planeRepeat, atlas.binding(), floor, ceiling, groups);
        }
        if (drawPaint) paint.record(cmd, pass, wallPass.probes_);
        if (spritePass) spritePass->draw(cmd, pass);
    });
    if (!recorded || !post.tryComposite(cmd, worldColor)) return cancel();
    if (gpu::submitCommands(device,cmd,"submit world")) {
        if (v.radiance) {
            lighting->identity = v.radiance->identity();
            lighting->probes.revision = v.radiance->map().revision;
        }
        return true;
    }
    paint.clear();
    return false;
}
}
