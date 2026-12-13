#include "vortex/gpu/render_pass.h"
#include "vortex/gpu/scene_renderer.h"
#include "vortex/gpu/diagnostics.h"
#include <algorithm>
#include <cstring>
namespace vortex::gpu {
SceneRenderer::SceneRenderer(SDL_GPUDevice* d, SDL_GPUTextureFormat f) : device(d), format(f) {}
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
    for (size_t i=0;i<style.layerCount;++i) {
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

bool SceneRenderer::atlasLayoutChanged() const {
    if (requested!=resident) return true;
    size_t base=0;
    for (size_t i=0;i<sources.size();++i) {
        const auto& bank=*sources[i];
        if (revisions[i]!=bank.version.value) {
            for (size_t j=0;j<bank.images.size();++j) {
                if (bank.imageRevision(j)<=revisions[i]) continue;
                const auto& image=bank.images[j];
                const auto& old=merged->images[base+j];
                if (old.texture.width!=image.texture.width || old.texture.height!=image.texture.height ||
                    old.texture.pixels.size()!=image.texture.pixels.size() || old.indices.size()!=image.indices.size())
                    return true;
            }
        }
        base+=bank.images.size();
    }
    return false;
}

bool SceneRenderer::replaceSpriteAtlas() {
    auto next=std::make_unique<sprites::Bank>();
    std::vector<std::uint64_t> nextRevisions;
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
    size_t base=0;
    for (size_t i=0;i<sources.size();++i) {
        const auto& bank=*sources[i];
        if (revisions[i]!=bank.version.value) {
            for (size_t j=0;j<bank.images.size();++j) {
                if (bank.imageRevision(j)<=revisions[i]) continue;
                const auto& image=bank.images[j];
                auto& old=merged->images[base+j];
                if (validTexture(image.texture) && image.indices.size()==image.texture.pixels.size() &&
                    (image.indices!=old.indices || std::memcmp(image.texture.pixels.data(),
                        old.texture.pixels.data(),image.texture.pixels.size()*sizeof(Rgb))!=0)) {
                    if (!spritePass->updateImage(base+j,image)) return false;
                    old=image;
                } else {
                    old.anchorX=image.anchorX;
                    old.anchorY=image.anchorY;
                }
            }
            revisions[i]=bank.version.value;
        }
        base+=bank.images.size();
    }
    return true;
}

bool SceneRenderer::prepareLayers(const first_person::SceneStyle& style) {
    if (style.layerCount && !style.layers) return SDL_SetError("Missing sprite layers");
    collectBanks(style);
    if (atlasLayoutChanged()) {
        if (!replaceSpriteAtlas()) return false;
    } else if (!refreshSpriteImages()) return false;
    objects.clear();
    for (size_t i=0;i<style.layerCount;++i) {
        const auto& layer=style.layers[i];
        if (!layer.bank || !layer.objects || layer.bank->images.empty()) continue;
        size_t offset=0;
        for (auto key:resident) {
            if (key.first==layer.bank->version.identity) break;
            offset+=key.second;
        }
        for (auto object:*layer.objects) if (object.image<layer.bank->images.size()) {
            object.image+=offset;
            objects.push_back(object);
        }
    }
    return true;
}
bool SceneRenderer::render(const first_person::View& v,const first_person::SceneStyle& style,
                           const Materials& atlas,ResolveWall resolve,const void* context,
                           PlaneTile floor,PlaneTile ceiling,FisheyeEffect::Settings settings) {
    const auto& p=v.projection;
    if (!initialize() || !resize(p.width,p.height) || !prepareLayers(style) ||
        !walls.prepare(v,resolve,context,&depths)) return false;
    if(spritePass && !spritePass->prepare(v.camera,{width,height,v.planeAndSpriteFocal,p.eyeHeight,depths.data(),v.spriteReferenceHeight,v.light,v.lightField},objects)) return false;
    const bool drawPaint=style.decals && !style.decals->empty() && style.decalMaterialCount;
    if(drawPaint) {
        if(!style.decalMaterials) return SDL_SetError("Missing decal material table");
        if(!paintReady) {
            paintReady=paint.initialize(format);
            if(!paintReady) return false;
        }
        palette.assign(style.decalMaterials,style.decalMaterials+style.decalMaterialCount);
        if(!paint.prepare(v,*style.decals,palette,depths)) {
            gpu::traceOperation("paint preparation failed",device,SDL_GetError());
            return false;
        }
    }
    if(!post.prepare(format,width,height,settings)) return false;
    const bool floorCovered=floor.width && floor.height && p.eyeHeight>0 &&
        style.planeRepeat>0 && std::isfinite(style.planeRepeat) &&
        v.planeAndSpriteFocal>0 && std::isfinite(v.planeAndSpriteFocal);
    const bool fillFloor=!floorCovered && style.floorColor!=style.ceilingColor && height>1;
    if(fillFloor && (!flatFloor || flatFloorColor!=style.floorColor)) {
        auto candidate=std::make_unique<Materials>(device);
        if(!candidate->initializeSamples(1,1,{style.floorColor})) return false;
        flatFloor=std::move(candidate);
        flatFloorColor=style.floorColor;
    }
    auto* cmd=SDL_AcquireGPUCommandBuffer(device);
    if(!cmd) return false;
    if(!walls.upload(cmd) || (spritePass && !spritePass->upload(cmd)) || (drawPaint && !paint.upload(cmd))) {
        gpu::traceOperation("world upload failed",device,SDL_GetError());
        SDL_CancelGPUCommandBuffer(cmd);paint.clear();return false;
    }
    SDL_GPUColorTargetInfo color{};
    color.texture=post.sceneTarget(worldColor);color.cycle=true;
    color.clear_color={float(style.ceilingColor>>24)/255,float((style.ceilingColor>>16)&255)/255,float((style.ceilingColor>>8)&255)/255,float(style.ceilingColor&255)/255};color.load_op=SDL_GPU_LOADOP_CLEAR;color.store_op=SDL_GPU_STOREOP_STORE;
    if(fillFloor) {
        SDL_GPUBlitInfo fill{};
        fill.source.texture=flatFloor->binding().texture;
        fill.source.w=fill.source.h=1;
        fill.destination.texture=color.texture;
        fill.destination.y=height-height/2;
        fill.destination.w=width;
        fill.destination.h=height/2;
        fill.clear_color=color.clear_color;
        fill.load_op=SDL_GPU_LOADOP_CLEAR;
        fill.cycle=true;
        SDL_BlitGPUTexture(cmd,&fill);
        color.cycle=false;
        color.load_op=SDL_GPU_LOADOP_LOAD;
    }
    SDL_GPUDepthStencilTargetInfo z{};
    z.texture=depth;z.cycle=true;z.load_op=SDL_GPU_LOADOP_CLEAR;z.store_op=SDL_GPU_STOREOP_DONT_CARE;
    if(!recordRenderPass(cmd,color,&z,[&](SDL_GPURenderPass* pass) {
        walls.draw(cmd,pass,atlas.binding());
        if (floor.width || ceiling.width) planes.draw(cmd,pass,v.camera,{width,height,v.planeAndSpriteFocal,p.eyeHeight,v.wallHeight,v.light,v.lightField},style.planeRepeat,atlas.binding(),floor,ceiling);
        if(drawPaint) paint.draw(cmd,pass);
        if(spritePass) spritePass->draw(cmd,pass);
    }) || !post.tryComposite(cmd,worldColor)) {
        SDL_CancelGPUCommandBuffer(cmd);
        paint.clear();
        return false;
    }
    if(gpu::submitCommands(device,cmd,"submit world")) return true;
    paint.clear();
    return false;
}
}
