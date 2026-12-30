#include <vortex/gpu/sprites.h>
#include <vortex/render/first_person/ray_lighting.h>

#include "../render/first_person/sprites/sprite_projection.h"
#include "shader_setup.h"
#include "atlas_layout.h"
#include "sprites_shaders.h"
#include "upload_instances.h"

#include <vortex/gpu/diagnostics.h>
#include <vortex/gpu/texture_upload.h>
#include <vortex/gpu/walls.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

namespace vortex::gpu {
namespace {
SDL_GPUShader* shader(SDL_GPUDevice* device, bool fragment) {
    SDL_GPUShaderCreateInfo info{};
    info.num_samplers = fragment;
    info.num_storage_buffers = fragment;
    info.num_uniform_buffers = fragment;
#ifdef __APPLE__
    return detail::createShader(device, fragment, info, sprites_hlsl);
#else
    return detail::createShader(device, fragment, info, sprites_vs_dxil, sprites_fs_dxil,
                                sprites_vs_spv, sprites_fs_spv);
#endif
}

using Word = Uint32;
constexpr int tileSize = 32;
struct Draw {
    int x,y,w,h;
    Word u,v,rank,overlayMin,impact;
};
static_assert(sizeof(Draw)==9*sizeof(Word));
struct Projected {
    sprites::Rectangle rect;
    sprites::projection_detail::Bounds bounds;
    const sprites::Instance* object;
};

// The initial atlas can publish its mask immediately. In-place updates
// publish only after the device has accepted the replacement rectangle.
void packImage(const sprites::Image& image, Uint8* rgba, Uint32 pitch, Uint8* mask) {
    const auto& texture = image.texture;
    const auto width = std::size_t(texture.width);
    const auto height = std::size_t(texture.height);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const auto src = y * width + x;
            const auto dst = y * pitch + x;
            const auto color = texture.pixels[src];
            rgba[4 * dst] = color.r;
            rgba[4 * dst + 1] = color.g;
            rgba[4 * dst + 2] = color.b;
            rgba[4 * dst + 3] = image.indices[src] ? 255 : 0;
            if (mask) mask[dst] = rgba[4 * dst + 3];
        }
    }
}
} // namespace

struct Sprites::State {
    SDL_GPUDevice* gpu;
    SDL_GPUGraphicsPipeline* pipeline{};
    SDL_GPUGraphicsPipeline* depthPipeline{};
    bool sceneDepth = false;
    SDL_GPUTexture* atlas{};
    SDL_GPUSampler* sampler{};
    SDL_GPUTransferBuffer* transfer{};
    SDL_GPUBuffer* buffer{};
    Uint32 capacity{};
    const sprites::Bank* bank{};
    Uint32 atlasWidth{};
    std::vector<PlaneTile> slots;
    std::vector<Uint8> mask;
    std::vector<Word> words;
    std::vector<double> depths, farthest;
    std::vector<Projected> projected;
    std::vector<Draw> draws;
    std::vector<std::vector<Word>> bins;
    Word frame[4]{};

    ~State() {
        if (buffer) SDL_ReleaseGPUBuffer(gpu,buffer);
        if (transfer) SDL_ReleaseGPUTransferBuffer(gpu,transfer);
        if (atlas) SDL_ReleaseGPUTexture(gpu,atlas);
        if (sampler) SDL_ReleaseGPUSampler(gpu,sampler);
        if (depthPipeline) SDL_ReleaseGPUGraphicsPipeline(gpu,depthPipeline);
        if (pipeline) SDL_ReleaseGPUGraphicsPipeline(gpu,pipeline);
    }
    bool makeAtlas(const sprites::Bank& images) {
        slots.reserve(images.images.size());
        for (const auto& im : images.images) {
            PlaneTile tile{};
            if (sprites::validMaskedImage(im))
                tile = {0, 0, Uint32(im.texture.width), Uint32(im.texture.height)};
            slots.push_back(tile);
        }
        Uint32 height{};
        if (!detail::layoutAtlas(slots, atlasWidth, height)) return false;
        const auto pixels = std::size_t(height) * atlasWidth;
        std::vector<Uint8> rgba(pixels * 4);
        mask.resize(pixels);
        for (std::size_t i = 0; i < images.images.size(); ++i) {
            const auto& im=images.images[i];
            if (!sprites::validMaskedImage(im)) continue;
            const auto offset = std::size_t(slots[i].y) * atlasWidth + slots[i].x;
            packImage(im, rgba.data() + 4 * offset, atlasWidth, mask.data() + offset);
        }
        SDL_GPUTextureCreateInfo t{};
        t.type=SDL_GPU_TEXTURETYPE_2D;
        t.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        t.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
        t.width=atlasWidth;
        t.height = Uint32(height);
        t.layer_count_or_depth=t.num_levels=1;
        atlas=SDL_CreateGPUTexture(gpu,&t);
        SDL_GPUSamplerCreateInfo si{};
        sampler=SDL_CreateGPUSampler(gpu,&si);
        return atlas && sampler && uploadRgba(gpu, atlas, rgba.data(), atlasWidth, t.height);
    }

    // Only marked impacts need the CPU renderer's three live anchor probes.
    // Replay the earlier descriptors at those three points, never an image.
    Word probe(int x,int y) const {
        const Word rows = frame[3] ? words[frame[3] + x] : 0;
        const Word wall = words[x];
        Word live = rows ? words[rows + y] : wall;
        for (const auto& d:draws) {
            int dx=x-d.x,dy=y-d.y;
            if (dx<0 || dy<0 || dx>=d.w || dy>=d.h) continue;
            if (d.impact) {
                auto k=d.impact+2*dx;
                if (live<words[k] || live>=words[k+1]) continue;
            } else if (d.rank>=wall || (d.rank>=live && (live<d.overlayMin || live==wall))) continue;
            if (mask[size_t(words[d.v+dy])*atlasWidth+words[d.u+dx]]) live=std::min(live,d.rank);
        }
        return live;
    }
    Word impactRanges(const Projected& obj,const sprites::Image& im,const Draw& d,const sprites::Projection& p) {
        const auto plane = sprites::projection_detail::impactPlane(im, obj.rect, p, [&](int x, int y) {
            return depths[probe(x, y)];
        });
        if (!plane) return 0;
        Word start=Word(words.size());
        for (int x=d.x;x<d.x+d.w;++x) {
            const double inverse = plane->inverseAt(x);
            Word lo=0,hi=0;
            if (inverse>0) {
                const double z = 1 / inverse, tol = plane->tolerance(z);
                auto a=std::partition_point(depths.begin(),depths.end(),[&](double v){return z-v>tol;});
                auto b=std::partition_point(a,depths.end(),[&](double v){return std::isfinite(v) && v-z<=tol;});
                lo=Word(a-depths.begin());
                hi=Word(b-depths.begin());
            }
            words.push_back(lo);
            words.push_back(hi);
        }
        return start;
    }
    Word axis(int first,int count,double origin,double extent,int size,bool flip,int atlasOffset,
              const std::vector<int>* samples) {
        Word start=Word(words.size());
        for (int n=first;n<first+count;++n) {
            const int texel = sprites::projection_detail::sampleAxis(n, origin, extent, size, flip, samples);
            words.push_back(atlasOffset + texel);
        }
        return start;
    }
};

Sprites::Sprites(SDL_GPUDevice* gpu):state_(std::make_unique<State>()) { state_->gpu=gpu; }
Sprites::~Sprites()=default;
static SDL_GPUGraphicsPipeline* spritePipeline(SDL_GPUDevice* gpu, SDL_GPUTextureFormat format, bool depth) {
    SDL_GPUGraphicsPipeline* pipeline = nullptr;
    auto* vs=shader(gpu,false);
    if (!vs) return nullptr;
    auto* fs=shader(gpu,true);
    if (fs) {
        SDL_GPUColorTargetDescription color{};
        color.format=format;
        SDL_GPUGraphicsPipelineCreateInfo p{};
        p.vertex_shader=vs;
        p.fragment_shader=fs;
        p.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        // The shader resolves wall and ordered sprite depth in original double
        // order. Elevated scenes additionally test the nearest fragment against D32.
        p.depth_stencil_state.enable_depth_test=p.depth_stencil_state.enable_depth_write=true;
        p.depth_stencil_state.compare_op=depth ? SDL_GPU_COMPAREOP_GREATER : SDL_GPU_COMPAREOP_ALWAYS;
        p.target_info = detail::colorTarget(&color, true);
        pipeline=SDL_CreateGPUGraphicsPipeline(gpu,&p);
        SDL_ReleaseGPUShader(gpu,fs);
    }
    SDL_ReleaseGPUShader(gpu,vs);
    return pipeline;
}

bool Sprites::useSceneDepth(SDL_GPUTextureFormat format, bool enabled) {
    auto& s = *state_;
    if (enabled && !s.depthPipeline) {
        s.depthPipeline = spritePipeline(s.gpu,format,true);
        if (!s.depthPipeline) return false;
    }
    s.sceneDepth = enabled;
    return true;
}

bool Sprites::initialize(SDL_GPUTextureFormat format,const sprites::Bank& bank) {
    if (state_->bank) return SDL_SetError("Sprite renderer already initialized");
    auto next=std::make_unique<State>();
    auto& s=*next;
    s.gpu=state_->gpu;
    if (!s.makeAtlas(bank)) return false;
    s.pipeline=spritePipeline(s.gpu,format,false);
    if (!s.pipeline) return false;
    s.bank=&bank;
    state_=std::move(next);
    return true;
}

bool Sprites::updateImage(std::size_t index,const sprites::Image& image) {
    auto& s=*state_;
    if (!s.bank || index>=s.bank->images.size()) return SDL_SetError("Invalid sprite slot");
    const auto& old=s.bank->images[index];
    const auto& texture=image.texture;
    if (!sprites::validMaskedImage(old) || !sprites::validMaskedImage(image) ||
        texture.width != old.texture.width || texture.height != old.texture.height)
        return SDL_SetError("Incompatible sprite rectangle");
    std::vector<Uint8> rgba(texture.pixels.size() * 4);
    const auto width = Uint32(texture.width);
    const auto height = Uint32(texture.height);
    const auto top = s.slots[index].y;
    const auto left = s.slots[index].x;
    packImage(image, rgba.data(), width, nullptr);
    if (!uploadRgba(s.gpu, s.atlas, rgba.data(), width, height, left, top)) return false;
    for (std::size_t y = 0; y < height; ++y)
        for (std::size_t x = 0; x < width; ++x)
            s.mask[(top + y) * s.atlasWidth + left + x] = rgba[(y * width + x) * 4 + 3];
    return true;
}

bool Sprites::prepare(const CameraPose& camera,const sprites::Projection& p,const std::vector<sprites::Instance>& objects) {
    return prepare(camera, p, objects, {});
}

bool Sprites::prepare(const CameraPose& camera, const sprites::Projection& p,
                      const std::vector<sprites::Instance>& objects, const std::vector<WallDepthRun>& runs) {
    auto& s=*state_;
    s.draws.clear();
    s.words.clear();
    s.depths.clear();
    s.projected.clear();
    if (!s.bank || p.width<=0 || p.height<=0) return SDL_SetError("Invalid sprite view");
    for (const auto& obj:objects) {
        if (obj.image>=s.bank->images.size()) continue;
        auto rect=sprites::project(obj,s.bank->images[obj.image],camera,p);
        if (!rect) continue;
        const auto bounds = sprites::projection_detail::clip(*rect, p);
        if (bounds.empty()) continue;
        s.projected.push_back({*rect, bounds, &obj});
        s.depths.push_back(rect->depth);
    }
    if (s.projected.empty()) return true;
    if (p.columnDepthLimit) {
        for (int x=0;x<p.width;++x) {
            double depth=p.columnDepthLimit[x];
            if (!(depth>=0)) return SDL_SetError("Invalid wall column depth");
            s.depths.push_back(depth);
        }
    }
    for (const auto& run : runs) {
        if (run.x < 0 || run.x >= p.width || run.begin < 0 || run.begin >= run.end || run.end > p.height ||
            !(run.distance > 0) || !std::isfinite(run.distance))
            return SDL_SetError("Invalid masked wall coverage");
        s.depths.push_back(run.distance);
    }
    s.depths.push_back(INFINITY);
    std::sort(s.depths.begin(),s.depths.end());
    s.depths.erase(std::unique(s.depths.begin(),s.depths.end()),s.depths.end());
    auto rank=[&](double z){return Word(std::lower_bound(s.depths.begin(),s.depths.end(),z)-s.depths.begin());};
    for (int x=0;x<p.width;++x) s.words.push_back(rank(p.columnDepthLimit ? p.columnDepthLimit[x] : INFINITY));
    // Keep the original depth ranks for open columns. Only columns with
    // visible cutouts need a row table, indexed by a nonzero word offset.
    s.frame[3] = 0;
    if (!runs.empty()) {
        // A cutout needs a per-row table only if it can hide a sprite
        // that would pass the opaque column. Impact decals use different
        // rank rules and must retain the complete wall depth table.
        auto& farthest=s.farthest;
        farthest.clear();
        if (p.columnDepthLimit && std::none_of(s.projected.begin(),s.projected.end(),
                [](const auto& pr) { return pr.object->wallImpact; })) {
            farthest.resize(p.width);
            for (const auto& pr : s.projected) {
                for (int x=pr.bounds.x0; x<pr.bounds.x1; ++x) {
                    if (pr.rect.depth < p.columnDepthLimit[x])
                        farthest[x]=std::max(farthest[x],pr.rect.depth);
                }
            }
        }
        s.frame[3] = Word(p.width);
        s.words.resize(2 * std::size_t(p.width));
        for (const auto& run : runs) {
            const auto entry = std::size_t(p.width) + run.x;
            if (!s.words[entry]) {
                if (!farthest.empty() && run.distance > farthest[run.x]) continue;
                if (s.words.size() + p.height > UINT32_MAX / sizeof(Word))
                    return SDL_SetError("Masked wall depth table exceeds buffer limit");
                s.words[entry] = Word(s.words.size());
                const Word base = s.words[run.x];
                s.words.insert(s.words.end(), p.height, base);
            }
            const auto rows = s.words.begin() + s.words[entry];
            std::fill(rows + run.begin, rows + run.end, rank(run.distance));
        }
    }
    // Buffer byte size is bounded by UINT32_MAX. The word offset has two free bits.
    s.frame[2]=Word(s.words.size());
    if (p.radiance) s.frame[2] |= 0x40000000u;
    if (p.radiance && p.radiance->exposure()) s.frame[2] |= 0x80000000u;
    for (double z:s.depths) {
        float encoded=float(1/(1+z));
        Word bits;
        std::memcpy(&bits,&encoded,4);
        s.words.push_back(bits);
    }
    auto tiles=[](int n){return 1+(n-1)/tileSize;};
    s.frame[0]=tiles(p.width);
    s.bins.resize(size_t(s.frame[0])*tiles(p.height));
    for (auto& b:s.bins) b.clear();
    for (const auto& pr:s.projected) {
        auto& r=pr.rect;
        auto& obj=*pr.object;
        auto& im=s.bank->images[obj.image];
        Draw d{};
        d.x = pr.bounds.x0;
        d.y = pr.bounds.y0;
        d.w = pr.bounds.x1 - d.x;
        d.h = pr.bounds.y1 - d.y;
        d.u=s.axis(d.x,d.w,r.left,r.width,im.texture.width,obj.flipX,int(s.slots[obj.image].x),
                   obj.grid.columns);
        d.v=s.axis(d.y,d.h,r.top,r.height,im.texture.height,obj.flipY,int(s.slots[obj.image].y),
                   obj.grid.rows);
        d.rank=rank(r.depth);
        d.overlayMin = UINT32_MAX;
        if (obj.overlaySpriteAtEqualDepth) {
            const auto first = std::partition_point(s.depths.begin(), s.depths.end(), [&](double z) {
                return r.depth - z > sprites::projection_detail::coincidentDepthTolerance;
            });
            d.overlayMin = Word(first - s.depths.begin());
        }
        if (obj.wallImpact) d.impact=s.impactRanges(pr,im,d,p);
        Word descriptor=Word(s.words.size());
        s.words.insert(s.words.end(),{Word(d.x),Word(d.y),Word(d.w),Word(d.h),d.u,d.v,d.rank,d.overlayMin,d.impact,
            Word(p.lighting().sample(obj.x,obj.y))});
        if (p.radiance) {
            const auto light=p.vertical(obj,im);
            s.words.back() |= light.top<<8;
            s.words.insert(s.words.end(),{(light.middle<<8)|obj.emissionPeak,light.bottom,
                                          Word(s.slots[obj.image].y),Word(im.texture.height)});
        }
        s.draws.push_back(d);
        for (int y=d.y/tileSize;y<tiles(d.y+d.h);++y)
            for (int x=d.x/tileSize;x<tiles(d.x+d.w);++x) s.bins[y*s.frame[0]+x].push_back(descriptor);
    }
    s.frame[1]=Word(s.words.size());
    s.words.resize(s.words.size()+2*s.bins.size());
    size_t entry=s.frame[1];
    for (auto& b:s.bins) {
        s.words[entry++]=Word(s.words.size());
        s.words[entry++]=Word(b.size());
        s.words.insert(s.words.end(),b.begin(),b.end());
    }
    return s.words.size()<=UINT32_MAX/4 || SDL_SetError("Sprite batch exceeds buffer limit");
}

size_t Sprites::deviceBytes() const { return state_->mask.size()*4+size_t(state_->capacity)*2; }
size_t Sprites::uploadBytes() const { return state_->words.size()*sizeof(Word); }
bool Sprites::upload(SDL_GPUCommandBuffer* cmd) {
    auto& s = *state_;
    const auto bytes = static_cast<Uint32>(uploadBytes());
    if (s.capacity < bytes) traceOperation("grow sprite buffers", s.gpu);
    return detail::uploadInstances(s.gpu, cmd, s.transfer, s.buffer, s.capacity, s.words.data(), bytes,
                                   SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ);
}

void Sprites::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass) const {
    auto& s=*state_;
    if (s.draws.empty()) return;
    traceOperation("record sprite draw",s.gpu);
    SDL_BindGPUGraphicsPipeline(pass,s.sceneDepth ? s.depthPipeline : s.pipeline);
    SDL_PushGPUFragmentUniformData(cmd,0,s.frame,sizeof(s.frame));
    SDL_BindGPUFragmentStorageBuffers(pass,0,&s.buffer,1);
    SDL_GPUTextureSamplerBinding binding{s.atlas,s.sampler};
    SDL_BindGPUFragmentSamplers(pass,0,&binding,1);
    SDL_DrawGPUPrimitives(pass,3,1,0,0);
}
}
