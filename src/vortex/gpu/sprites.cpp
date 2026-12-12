#include <vortex/gpu/copy_pass.h>
#include "vortex/render/first_person/sprites/sprite_sampling.h"
#include "vortex/gpu/sprites.h"
#include "vortex/gpu/diagnostics.h"
#include "sprites_shaders.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <array>
#include <limits>
#include <vortex/gpu/texture_upload.h>



namespace vortex::gpu {
namespace {
SDL_GPUShader* shader(SDL_GPUDevice* device, bool fragment) {
    SDL_GPUShaderCreateInfo info{};
    info.entrypoint = fragment ? "fs" : "vs";
    info.stage = fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
    info.num_samplers = fragment;
    info.num_storage_buffers = fragment;
    info.num_uniform_buffers = fragment;
    auto bytes = [&](const auto& data) { info.code = data; info.code_size = sizeof(data)-1; };
#ifdef __APPLE__
    info.format = SDL_GPU_SHADERFORMAT_MSL;
    bytes(sprites_hlsl);
#else
    if (SDL_GetGPUShaderFormats(device) & SDL_GPU_SHADERFORMAT_DXIL) {
        info.format = SDL_GPU_SHADERFORMAT_DXIL;
        if (fragment) bytes(sprites_fs_dxil); else bytes(sprites_vs_dxil);
    } else {
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        if (fragment) bytes(sprites_fs_spv); else bytes(sprites_vs_spv);
    }
#endif
    return SDL_CreateGPUShader(device, &info);
}
}
namespace {
using Word = Uint32;
constexpr int tileSize = 32;
struct Draw {
    int x,y,w,h;
    Word u,v,rank,overlayMin,impact;
};
static_assert(sizeof(Draw)==9*sizeof(Word));
struct Projected {
    sprites::Rectangle rect;
    const sprites::Instance* object;
};
}
struct Sprites::State {
    SDL_GPUDevice* gpu;
    SDL_GPUGraphicsPipeline* pipeline{};
    SDL_GPUTexture* atlas{};
    SDL_GPUSampler* sampler{};
    SDL_GPUTransferBuffer* transfer{};
    SDL_GPUBuffer* buffer{};
    Uint32 capacity{};
    const sprites::Bank* bank{};
    int atlasWidth{};
    std::vector<int> atlasY;
    std::vector<Uint8> mask;
    std::vector<Word> words;
    std::vector<double> depths;
    std::vector<Projected> projected;
    std::vector<Draw> draws;
    std::vector<std::vector<Word>> bins;
    Word frame[4]{};

    ~State() {
        if (buffer) SDL_ReleaseGPUBuffer(gpu,buffer);
        if (transfer) SDL_ReleaseGPUTransferBuffer(gpu,transfer);
        if (atlas) SDL_ReleaseGPUTexture(gpu,atlas);
        if (sampler) SDL_ReleaseGPUSampler(gpu,sampler);
        if (pipeline) SDL_ReleaseGPUGraphicsPipeline(gpu,pipeline);
    }
    bool makeAtlas(const sprites::Bank& images) {
        size_t h=0;
        atlasWidth=1;
        for (const auto& im : images.images) {
            atlasY.push_back(int(h));
            if (!validTexture(im.texture) || im.indices.size()!=im.texture.pixels.size()) continue;
            atlasWidth=std::max(atlasWidth,im.texture.width);
            h+=im.texture.height;
            if (h>UINT32_MAX/(4ull*atlasWidth)) return SDL_SetError("Sprite atlas too large");
        }
        h=std::max(size_t(1),h);
        std::vector<Uint8> rgba(h*atlasWidth*4);
        mask.resize(h*atlasWidth);
        for (size_t i=0;i<images.images.size();++i) {
            const auto& im=images.images[i];
            if (!validTexture(im.texture) || im.indices.size()!=im.texture.pixels.size()) continue;
            for (int y=0;y<im.texture.height;++y) for (int x=0;x<im.texture.width;++x) {
                size_t src=size_t(y)*im.texture.width+x, dst=size_t(y+atlasY[i])*atlasWidth+x;
                const auto rgb=im.texture.pixels[src];
                rgba[4*dst]=rgb.r;
                rgba[4*dst+1]=rgb.g;
                rgba[4*dst+2]=rgb.b;
                rgba[4*dst+3]=mask[dst]=im.indices[src] ? 255 : 0;
            }
        }
        SDL_GPUTextureCreateInfo t{};
        t.type=SDL_GPU_TEXTURETYPE_2D;
        t.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        t.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
        t.width=atlasWidth;
        t.height=Uint32(h);
        t.layer_count_or_depth=t.num_levels=1;
        atlas=SDL_CreateGPUTexture(gpu,&t);
        SDL_GPUSamplerCreateInfo si{};
        sampler=SDL_CreateGPUSampler(gpu,&si);
        return atlas && sampler && uploadRgba(gpu,atlas,rgba.data(),atlasWidth,Uint32(h));
    }

    // Only marked impacts need the CPU renderer's three live anchor probes.
    // Replay the earlier descriptors at those three points, never an image.
    Word probe(int x,int y) const {
        Word wall=words[x],live=wall;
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
        const auto& r=obj.rect;
        double scale=r.width/im.texture.width;
        double ax=std::floor(r.left+im.anchorX*scale),ay=std::floor(r.top+im.anchorY*scale);
        if (!(ax>=1 && ax<p.width-1 && ay>=0 && ay<p.height)) return 0;
        int cx=int(ax),cy=int(ay);
        double m=depths[probe(cx,cy)],l=depths[probe(cx-1,cy)],right=depths[probe(cx+1,cy)];
        if (!std::isfinite(m) || !std::isfinite(l) || !std::isfinite(right) || std::min({m,l,right})<=0 ||
            std::abs(m-r.depth)>std::max(1.,r.depth*.02) || std::max(std::abs(l-m),std::abs(right-m))>m*.4) return 0;
        Word start=Word(words.size());
        for (int x=d.x;x<d.x+d.w;++x) {
            double inverse=1/m+(x-cx)*((1/right-1/l)*.5);
            Word lo=0,hi=0;
            if (inverse>0) {
                double z=1/inverse,tol=std::max(.5,z*.015);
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
    Word axis(int first,int count,double origin,double extent,int size,bool flip,int atlasOffset) {
        Word start=Word(words.size());
        for (int n=first;n<first+count;++n) {
            int k=sprites::sourceTexel(n, origin, extent, size);
            words.push_back(atlasOffset+(flip ? size-1-k : k));
        }
        return start;
    }
};

Sprites::Sprites(SDL_GPUDevice* gpu):state_(std::make_unique<State>()) { state_->gpu=gpu; }
Sprites::~Sprites()=default;
bool Sprites::initialize(SDL_GPUTextureFormat format,const sprites::Bank& bank) {
    if (state_->bank) return SDL_SetError("Sprite renderer already initialized");
    auto next=std::make_unique<State>();
    auto& s=*next;
    s.gpu=state_->gpu;
    if (!s.makeAtlas(bank)) return false;
    auto* vs=shader(s.gpu,false);
    if (!vs) return false;
    auto* fs=shader(s.gpu,true);
    if (fs) {
        SDL_GPUColorTargetDescription color{};
        color.format=format;
        SDL_GPUGraphicsPipelineCreateInfo p{};
        p.vertex_shader=vs;
        p.fragment_shader=fs;
        p.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        // The shader resolves wall and ordered sprite depth in original double
        // order. CPU planes supply color but never enter the sprite depth test.
        p.depth_stencil_state.enable_depth_test=p.depth_stencil_state.enable_depth_write=true;
        p.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_ALWAYS;
        p.target_info={&color,1,SDL_GPU_TEXTUREFORMAT_D32_FLOAT,true};
        s.pipeline=SDL_CreateGPUGraphicsPipeline(s.gpu,&p);
        SDL_ReleaseGPUShader(s.gpu,fs);
    }
    SDL_ReleaseGPUShader(s.gpu,vs);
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
    if (!validTexture(old.texture) || old.indices.size()!=old.texture.pixels.size() ||
        !validTexture(texture) || texture.width!=old.texture.width || texture.height!=old.texture.height ||
        image.indices.size()!=texture.pixels.size()) return SDL_SetError("Incompatible sprite rectangle");
    std::vector<Uint8> rgba(texture.pixels.size()*4);
    for (std::size_t i=0;i<texture.pixels.size();++i) {
        const auto color=texture.pixels[i];
        rgba[4*i]=color.r; rgba[4*i+1]=color.g; rgba[4*i+2]=color.b;
        rgba[4*i+3]=image.indices[i] ? 255 : 0;
    }
    if (!uploadRgba(s.gpu,s.atlas,rgba.data(),texture.width,texture.height,0,s.atlasY[index])) return false;
    for (int y=0;y<texture.height;++y)
        for (int x=0;x<texture.width;++x)
            s.mask[std::size_t(s.atlasY[index]+y)*s.atlasWidth+x]=rgba[(std::size_t(y)*texture.width+x)*4+3];
    return true;
}

bool Sprites::prepare(const CameraPose& camera,const sprites::Projection& p,const std::vector<sprites::Instance>& objects) {
    auto& s=*state_;
    s.draws.clear();
    s.words.clear();
    s.depths.clear();
    s.projected.clear();
    if (!s.bank || p.width<=0 || p.height<=0) return SDL_SetError("Invalid sprite view");
    for (const auto& obj:objects) {
        if (obj.image>=s.bank->images.size()) continue;
        auto rect=sprites::project(obj,s.bank->images[obj.image],camera,p);
        if (!rect || sprites::coverageEdge(rect->left,p.width)>=sprites::coverageEdge(rect->left+rect->width,p.width) ||
            sprites::coverageEdge(rect->top,p.height)>=sprites::coverageEdge(rect->top+rect->height,p.height)) continue;
        s.projected.push_back({*rect,&obj});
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
    s.depths.push_back(INFINITY);
    std::sort(s.depths.begin(),s.depths.end());
    s.depths.erase(std::unique(s.depths.begin(),s.depths.end()),s.depths.end());
    auto rank=[&](double z){return Word(std::lower_bound(s.depths.begin(),s.depths.end(),z)-s.depths.begin());};
    for (int x=0;x<p.width;++x) s.words.push_back(rank(p.columnDepthLimit ? p.columnDepthLimit[x] : INFINITY));
    s.frame[2]=Word(s.words.size());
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
        d.x=sprites::coverageEdge(r.left,p.width);
        d.y=sprites::coverageEdge(r.top,p.height);
        d.w=sprites::coverageEdge(r.left+r.width,p.width)-d.x;
        d.h=sprites::coverageEdge(r.top+r.height,p.height)-d.y;
        d.u=s.axis(d.x,d.w,r.left,r.width,im.texture.width,obj.flipX,0);
        d.v=s.axis(d.y,d.h,r.top,r.height,im.texture.height,obj.flipY,s.atlasY[obj.image]);
        d.rank=rank(r.depth);
        d.overlayMin=obj.overlaySpriteAtEqualDepth ? Word(std::partition_point(s.depths.begin(),s.depths.end(),
            [&](double z){return r.depth-z>1e-8;})-s.depths.begin()) : UINT32_MAX;
        if (obj.wallImpact) d.impact=s.impactRanges(pr,im,d,p);
        Word descriptor=Word(s.words.size());
        s.words.insert(s.words.end(),{Word(d.x),Word(d.y),Word(d.w),Word(d.h),d.u,d.v,d.rank,d.overlayMin,d.impact,
            p.light ? Word(p.light->sample(obj.x,obj.y)) : Word(255)});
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
    auto& s=*state_;
    Uint32 bytes=Uint32(uploadBytes());
    if (!bytes) return true;
    if (s.capacity<bytes) {
        traceOperation("grow sprite buffers",s.gpu);
        SDL_GPUTransferBufferCreateInfo t{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,bytes};
        auto* transfer=SDL_CreateGPUTransferBuffer(s.gpu,&t);
        if (!transfer) return false;
        SDL_GPUBufferCreateInfo info{SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,bytes};
        auto* buffer=SDL_CreateGPUBuffer(s.gpu,&info);
        if (!buffer) { SDL_ReleaseGPUTransferBuffer(s.gpu,transfer); return false; }
        if (s.transfer) SDL_ReleaseGPUTransferBuffer(s.gpu,s.transfer);
        if (s.buffer) SDL_ReleaseGPUBuffer(s.gpu,s.buffer);
        s.transfer=transfer;
        s.buffer=buffer;
        s.capacity=bytes;
    }
    void* ptr=SDL_MapGPUTransferBuffer(s.gpu,s.transfer,true);
    if (!ptr) return false;
    std::memcpy(ptr,s.words.data(),bytes);
    SDL_UnmapGPUTransferBuffer(s.gpu,s.transfer);
    SDL_GPUTransferBufferLocation src{s.transfer,0};
    SDL_GPUBufferRegion dst{s.buffer,0,bytes};
    return vortex::gpu::recordCopyPass(cmd, [&](SDL_GPUCopyPass* pass) {
        SDL_UploadToGPUBuffer(pass,&src,&dst,true);
    });
}
void Sprites::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass) const {
    auto& s=*state_;
    if (s.draws.empty()) return;
    traceOperation("record sprite draw",s.gpu);
    SDL_BindGPUGraphicsPipeline(pass,s.pipeline);
    SDL_PushGPUFragmentUniformData(cmd,0,s.frame,sizeof(s.frame));
    SDL_BindGPUFragmentStorageBuffers(pass,0,&s.buffer,1);
    SDL_GPUTextureSamplerBinding binding{s.atlas,s.sampler};
    SDL_BindGPUFragmentSamplers(pass,0,&binding,1);
    SDL_DrawGPUPrimitives(pass,3,1,0,0);
}
}
