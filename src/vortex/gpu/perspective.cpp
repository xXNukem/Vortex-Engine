#include <vortex/gpu/perspective.h>
#include <vortex/gpu/render_pass.h>
#include <vortex/render/lighting.h>
#include "perspective_shaders.h"
#include "shader_setup.h"
#include "submit_commands.h"
#include "upload_instances.h"

namespace vortex::gpu {
namespace {
using namespace perspective;
using Row=std::array<float,4>;
Row pack(Vector v,double extra=0) { return {float(v.x),float(v.y),float(v.z),float(extra)}; }
struct Instance { Row p[4],v; float depthScale; Uint32 face; };
struct Selection { Tile tile; Uint32 tag; };
struct View { Row eye,forward,right,up; Uint32 tags[4]; };
constexpr auto format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
SDL_GPUShader* shader(SDL_GPUDevice* device,bool fragment) {
    SDL_GPUShaderCreateInfo info{};
    info.num_uniform_buffers=!fragment;
    info.num_storage_buffers=fragment?2:0;
#ifdef __APPLE__
    return detail::createShader(device,fragment,info,perspective_hlsl);
#else
    return detail::createShader(device,fragment,info,perspective_vs_dxil,perspective_fs_dxil,
                                perspective_vs_spv,perspective_fs_spv);
#endif
}
SDL_GPUGraphicsPipeline* pipeline(SDL_GPUDevice* device,bool overlays) {
    auto* vs=shader(device,false);
    if (!vs) return nullptr;
    auto* fs=shader(device,true);
    SDL_GPUGraphicsPipeline* result=nullptr;
    if (fs) {
        SDL_GPUColorTargetDescription color{};
        color.format=format;
        if (overlays) {
            auto& blend=color.blend_state;
            blend.enable_blend=true;
            blend.src_color_blendfactor=SDL_GPU_BLENDFACTOR_SRC_ALPHA;
            blend.dst_color_blendfactor=SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            blend.src_alpha_blendfactor=SDL_GPU_BLENDFACTOR_ZERO;
            blend.dst_alpha_blendfactor=SDL_GPU_BLENDFACTOR_ONE;
            blend.alpha_blend_op=blend.color_blend_op=SDL_GPU_BLENDOP_ADD;
        }
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader=vs;
        info.fragment_shader=fs;
        SDL_GPUVertexBufferDescription buffers[]={
            {0,sizeof(Instance),SDL_GPU_VERTEXINPUTRATE_INSTANCE,0},
            {1,sizeof(Selection),SDL_GPU_VERTEXINPUTRATE_INSTANCE,0}};
        SDL_GPUVertexAttribute attributes[8]{};
        for (Uint32 i=0;i<5;++i)
            attributes[i]={i,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,i*16};
        attributes[5]={5,1,SDL_GPU_VERTEXELEMENTFORMAT_UINT4,0};
        attributes[6]={6,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT,offsetof(Instance,depthScale)};
        attributes[7]={7,0,SDL_GPU_VERTEXELEMENTFORMAT_UINT,offsetof(Instance,face)};
        info.vertex_input_state={buffers,2,attributes,8};
        info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.target_info=detail::colorTarget(&color,true);
        info.rasterizer_state.cull_mode=SDL_GPU_CULLMODE_BACK;
        info.rasterizer_state.front_face=SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        info.depth_stencil_state.enable_depth_test=true;
        info.depth_stencil_state.enable_depth_write=true;
        info.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_GREATER;
        result=SDL_CreateGPUGraphicsPipeline(device,&info);
        SDL_ReleaseGPUShader(device,fs);
    }
    SDL_ReleaseGPUShader(device,vs);
    return result;
}
struct Buffer {
    SDL_GPUDevice* device;
    SDL_GPUTransferBuffer* transfer{};
    SDL_GPUBuffer* gpu{};
    Uint32 capacity{};
    std::optional<std::uint64_t> revision{};
    ~Buffer() {
        if (transfer) SDL_ReleaseGPUTransferBuffer(device,transfer);
        if (gpu) SDL_ReleaseGPUBuffer(device,gpu);
    }
    bool send(SDL_GPUCommandBuffer* commands,const void* p,std::size_t n,SDL_GPUBufferUsageFlags usage) {
        revision.reset();
        if (n>UINT32_MAX) return SDL_SetError("Perspective buffer exceeds device limits");
        return detail::uploadInstances(device,commands,transfer,gpu,capacity,p,Uint32(n),usage);
    }
};
}
struct Perspective::State {
    SDL_GPUDevice* device;
    Uploads totals;
    Buffer pixels,world,actors,probes,worldTiles,actorTiles;
    std::vector<Selection> selections;
    bool select(SDL_GPUCommandBuffer* cmd,Buffer& buf,const Batch& batch) {
        if (batch.size()>UINT32_MAX/sizeof(Selection)) return SDL_SetError("Too many tile bindings");
        selections.clear();
        selections.reserve(batch.size());
        for (const auto& q:batch) selections.push_back({q.tile,q.tag});
        return buf.send(cmd,selections.data(),selections.size()*sizeof(Selection),SDL_GPU_BUFFERUSAGE_VERTEX);
    }
    const lighting::Map* active{};
    Uint32 firstActor{};
    std::uint64_t patchRevision{};
    SDL_GPUTexture *color{},*depth{};
    SDL_GPUGraphicsPipeline* program{};
    Uint32 width{},height{};
    std::vector<Instance> staging;
    explicit State(SDL_GPUDevice* d):device(d),pixels{d},world{d},actors{d},probes{d},worldTiles{d},actorTiles{d} {}
    ~State() {
        if (color) SDL_ReleaseGPUTexture(device,color);
        if (depth) SDL_ReleaseGPUTexture(device,depth);
        if (program) SDL_ReleaseGPUGraphicsPipeline(device,program);
    }
    bool blending{};
    bool prepare(Uint32 w,Uint32 h,bool overlays) {
        if (!program || blending!=overlays) {
            if (program) SDL_ReleaseGPUGraphicsPipeline(device,program);
            program=pipeline(device,overlays);
            blending=overlays;
        }
        if (!program) return false;
        if (width==w && height==h) return true;
        SDL_GPUTextureCreateInfo info{};
        info.format=format;
        info.width=w;
        info.height=h;
        info.layer_count_or_depth=info.num_levels=1;
        info.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
        auto* next=SDL_CreateGPUTexture(device,&info);
        if (!next) return false;
        info.format=SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        info.usage=SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
        auto* z=SDL_CreateGPUTexture(device,&info);
        if (!z) { SDL_ReleaseGPUTexture(device,next); return false; }
        if (color) SDL_ReleaseGPUTexture(device,color);
        if (depth) SDL_ReleaseGPUTexture(device,depth);
        color=next;
        depth=z;
        width=w;
        height=h;
        return true;
    }
    bool lightingData(SDL_GPUCommandBuffer* cmd,const lighting::Map* map) {
        if (!map || map->words.empty()) return true;
        if (active==map && probes.revision==map->revision) return true;
        const auto size=map->words.size()*sizeof(Uint32);
        if (active!=map || !probes.revision || *probes.revision+1!=map->revision ||
            size>probes.capacity || (map->changes.size()==1 && map->changes[0].end-map->changes[0].start==map->words.size()))
            return probes.send(cmd,map->words.data(),size,SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ);
        return patch(cmd,probes,map->words.data(),map->changes);
    }
    template<class Ranges>
    bool patch(SDL_GPUCommandBuffer* cmd,Buffer& buffer,const Uint32* words,const Ranges& ranges) {
        for (auto r:ranges)
            if (r.start>=r.end || r.end>buffer.capacity/4) return SDL_SetError("Invalid buffer patch");
        buffer.revision.reset();
        auto* data=static_cast<Uint32*>(SDL_MapGPUTransferBuffer(device,buffer.transfer,true));
        if (!data) return false;
        for (auto r:ranges) std::memcpy(data+r.start,words+r.start,(r.end-r.start)*4);
        SDL_UnmapGPUTransferBuffer(device,buffer.transfer);
        return recordCopyPass(cmd,[&](auto* pass) {
            for (auto r:ranges) {
                SDL_GPUTransferBufferLocation src{buffer.transfer,Uint32(r.start*4)};
                SDL_GPUBufferRegion dst{buffer.gpu,src.offset,Uint32((r.end-r.start)*4)};
                SDL_UploadToGPUBuffer(pass,&src,&dst,false);
            }
        });
    }
    bool upload(SDL_GPUCommandBuffer* cmd,Buffer& buf,const Batch& batch,std::uint64_t revision,Uint32 offset=0) {
        if (buf.revision==revision) return true;
        staging.resize(batch.size());
        for (std::size_t i=0;i<batch.size();++i) {
            auto& out=staging[i];
            const auto& q=batch[i];
            out.face=offset+Uint32(i);
            out.depthScale=q.depthScale();
            for (int j=0;j<4;++j) {
                const auto& v=q.corners[j];
                out.p[j]=pack(v.position,v.u);
                out.v[j]=float(v.v);
            }
        }
        return buf.send(cmd,staging.data(),staging.size()*sizeof(Instance),SDL_GPU_BUFFERUSAGE_VERTEX);
    }
};
Perspective::Perspective(SDL_GPUDevice* device):state_(std::make_unique<State>(device)) {}
Perspective::~Perspective()=default;
Perspective::Uploads Perspective::uploads() const { return state_->totals; }
SDL_GPUTexture* Perspective::target() const { return state_->color; }
bool Perspective::render(const Camera& camera,const Catalog& catalog,std::uint64_t images,
                         const Batch& fixed,std::uint64_t geometry,const Batch& moving,
                         std::uint64_t motion,Tint tint) {
    auto& s=*state_;
    const auto valid=[](double n){return n>=1 && n<=16384 && n==std::floor(n);};
    if (!s.device || !valid(camera.width) || !valid(camera.height) || !(camera.focal>0))
        return SDL_SetError("Invalid perspective view");
    if (!s.prepare(Uint32(camera.width),Uint32(camera.height),catalog.overlayStart!=UINT32_MAX)) return false;
    auto totals=s.totals;
    const auto ok=detail::submitCommands(s.device,[&](auto* cmd){
        const Uint32 empty=0;
        const auto& data=catalog.rgba;
        const bool same=s.pixels.revision==images;
        if (!same || s.patchRevision!=catalog.patchRevision) {
            if (same && s.patchRevision+1==catalog.patchRevision && !catalog.patches.empty() &&
                data.size()<=s.pixels.capacity/4) {
                for (auto r:catalog.patches)
                    if (r.end>data.size()) return SDL_SetError("Invalid atlas patch");
                if (!s.patch(cmd,s.pixels,data.data(),catalog.patches)) return false;
            } else if (!s.pixels.send(cmd,data.empty()?&empty:data.data(),
                       std::max<std::size_t>(1,data.size())*4,SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ)) return false;
        }
        if (s.firstActor!=fixed.size()) s.actors.revision.reset();
        const auto select=[&](Buffer& tiles,const Batch& batch,bool changed) {
            if (!changed && tiles.revision==catalog.selectionRevision) return true;
            if (batch.empty()) return true;
            ++totals.bindings;
            totals.bindingBytes+=batch.size()*sizeof(Selection);
            return s.select(cmd,tiles,batch);
        };
        totals.catalogs+=!same;
        totals.geometry+=s.world.revision!=geometry && !fixed.empty();
        totals.moving+=s.actors.revision!=motion && !moving.empty();
        if (!select(s.worldTiles,fixed,s.world.revision!=geometry) ||
            !select(s.actorTiles,moving,s.actors.revision!=motion)) return false;
        if (!s.lightingData(cmd,tint.lighting) || !s.upload(cmd,s.world,fixed,geometry) ||
            !s.upload(cmd,s.actors,moving,motion,Uint32(fixed.size()))) return false;
        SDL_GPUColorTargetInfo targetInfo{};
        targetInfo.texture=s.color;
        targetInfo.clear_color={27.f/255,37.f/255,51.f/255,1};
        targetInfo.load_op=SDL_GPU_LOADOP_CLEAR;
        targetInfo.store_op=SDL_GPU_STOREOP_STORE;
        SDL_GPUDepthStencilTargetInfo z{};
        z.texture=s.depth;
        z.load_op=SDL_GPU_LOADOP_CLEAR;
        z.store_op=SDL_GPU_STOREOP_DONT_CARE;
        const View view{pack(camera.eye,Camera::nearDepth),pack(camera.forward),
                        pack(camera.right*(2*camera.focal/camera.width)),pack(camera.up*(2*camera.focal/camera.height)),
                        {tint.hover,tint.selected,tint.lighting?(tint.lighting->energyOnly?2u:1u):0u,catalog.overlayStart}};
        SDL_PushGPUVertexUniformData(cmd,0,&view,sizeof(view));
        return recordRenderPass(cmd,targetInfo,&z,[&](auto* pass) {
            SDL_BindGPUGraphicsPipeline(pass,s.program);
            SDL_GPUBuffer* buffers[]={s.pixels.gpu,tint.lighting && s.probes.gpu?s.probes.gpu:s.pixels.gpu};
            SDL_BindGPUFragmentStorageBuffers(pass,0,buffers,2);
            const auto draw=[&](Buffer& b,Buffer& tiles,const Batch& batch) {
                if (batch.empty()) return;
                const SDL_GPUBufferBinding binding[]={{b.gpu,0},{tiles.gpu,0}};
                SDL_BindGPUVertexBuffers(pass,0,binding,2);
                SDL_DrawGPUPrimitives(pass,6,Uint32(batch.size()),0,0);
            };
            draw(s.world,s.worldTiles,fixed);
            draw(s.actors,s.actorTiles,moving);
        });
    });
    if (ok) {
        s.totals=totals;
        s.firstActor=Uint32(fixed.size());
        s.active=tint.lighting;
        if (s.active) s.probes.revision=s.active->revision;
        s.worldTiles.revision=s.actorTiles.revision=catalog.selectionRevision;
        s.patchRevision=catalog.patchRevision;
        s.pixels.revision=images; s.world.revision=geometry; s.actors.revision=motion; }
    return ok;
}
}
