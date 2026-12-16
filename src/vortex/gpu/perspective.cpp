#include <vortex/gpu/perspective.h>
#include <vortex/gpu/render_pass.h>
#include "perspective_shaders.h"
#include "shader_setup.h"
#include "submit_commands.h"
#include "upload_instances.h"

namespace vortex::gpu {
namespace {
using namespace perspective;
using Row=std::array<float,4>;
Row pack(Vector v,double extra=0) { return {float(v.x),float(v.y),float(v.z),float(extra)}; }
struct Instance { Row p[4],v; Tile tile; Uint32 tag; float depthScale; };
struct View { Row eye,forward,right,up; Uint32 tags[4]; };
constexpr auto format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
SDL_GPUShader* shader(SDL_GPUDevice* device,bool fragment) {
    SDL_GPUShaderCreateInfo info{};
    info.num_uniform_buffers=!fragment;
    info.num_storage_buffers=fragment;
#ifdef __APPLE__
    return detail::createShader(device,fragment,info,perspective_hlsl);
#else
    return detail::createShader(device,fragment,info,perspective_vs_dxil,perspective_fs_dxil,
                                perspective_vs_spv,perspective_fs_spv);
#endif
}
SDL_GPUGraphicsPipeline* pipeline(SDL_GPUDevice* device) {
    auto* vs=shader(device,false);
    if (!vs) return nullptr;
    auto* fs=shader(device,true);
    SDL_GPUGraphicsPipeline* result=nullptr;
    if (fs) {
        SDL_GPUColorTargetDescription color{};
        color.format=format;
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader=vs;
        info.fragment_shader=fs;
        SDL_GPUVertexBufferDescription buffer{0,sizeof(Instance),SDL_GPU_VERTEXINPUTRATE_INSTANCE,0};
        SDL_GPUVertexAttribute attributes[7]{};
        for (Uint32 i=0;i<6;++i)
            attributes[i]={i,0,i==5?SDL_GPU_VERTEXELEMENTFORMAT_UINT4:SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,i*16};
        attributes[6]={6,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT,offsetof(Instance,depthScale)};
        info.vertex_input_state={&buffer,1,attributes,7};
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
    Buffer pixels,world,actors;
    SDL_GPUTexture *color{},*depth{};
    SDL_GPUGraphicsPipeline* program{};
    Uint32 width{},height{};
    std::vector<Instance> staging;
    explicit State(SDL_GPUDevice* d):device(d),pixels{d},world{d},actors{d} {}
    ~State() {
        if (color) SDL_ReleaseGPUTexture(device,color);
        if (depth) SDL_ReleaseGPUTexture(device,depth);
        if (program) SDL_ReleaseGPUGraphicsPipeline(device,program);
    }
    bool prepare(Uint32 w,Uint32 h) {
        if (!program) program=pipeline(device);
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
    bool upload(SDL_GPUCommandBuffer* cmd,Buffer& buf,const Batch& batch,std::uint64_t revision) {
        if (buf.revision==revision) return true;
        staging.resize(batch.size());
        for (std::size_t i=0;i<batch.size();++i) {
            auto& out=staging[i];
            const auto& q=batch[i];
            out.tile=q.tile;
            out.tag=q.tag;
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
SDL_GPUTexture* Perspective::target() const { return state_->color; }
bool Perspective::render(const Camera& camera,const Catalog& catalog,std::uint64_t images,
                         const Batch& fixed,std::uint64_t geometry,const Batch& moving,
                         std::uint64_t motion,Tint tint) {
    auto& s=*state_;
    const auto valid=[](double n){return n>=1 && n<=16384 && n==std::floor(n);};
    if (!s.device || !valid(camera.width) || !valid(camera.height) || !(camera.focal>0))
        return SDL_SetError("Invalid perspective view");
    if (!s.prepare(Uint32(camera.width),Uint32(camera.height))) return false;
    const auto ok=detail::submitCommands(s.device,[&](auto* cmd){
        const Uint32 empty=0;
        const auto& data=catalog.rgba;
        if (s.pixels.revision!=images && !s.pixels.send(cmd,data.empty()?&empty:data.data(),
                std::max<std::size_t>(1,data.size())*4,SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ)) return false;
        if (!s.upload(cmd,s.world,fixed,geometry) || !s.upload(cmd,s.actors,moving,motion)) return false;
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
                        {tint.hover,tint.selected,0,0}};
        SDL_PushGPUVertexUniformData(cmd,0,&view,sizeof(view));
        return recordRenderPass(cmd,targetInfo,&z,[&](auto* pass) {
            SDL_BindGPUGraphicsPipeline(pass,s.program);
            SDL_BindGPUFragmentStorageBuffers(pass,0,&s.pixels.gpu,1);
            const auto draw=[&](Buffer& b,const Batch& batch) {
                if (batch.empty()) return;
                const SDL_GPUBufferBinding binding{b.gpu,0};
                SDL_BindGPUVertexBuffers(pass,0,&binding,1);
                SDL_DrawGPUPrimitives(pass,6,Uint32(batch.size()),0,0);
            };
            draw(s.world,fixed);
            draw(s.actors,moving);
        });
    });
    if (ok) { s.pixels.revision=images; s.world.revision=geometry; s.actors.revision=motion; }
    return ok;
}
}
