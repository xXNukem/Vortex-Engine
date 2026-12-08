#include <vortex/gpu/copy_pass.h>
#include "vortex/gpu/render_pass.h"
#include "vortex/gpu/postprocess.h"
#include "postprocess_shaders.h"
#include <algorithm>
#include <cmath>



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
    bytes(postprocess_hlsl);
#else
    if (SDL_GetGPUShaderFormats(device) & SDL_GPU_SHADERFORMAT_DXIL) {
        info.format = SDL_GPU_SHADERFORMAT_DXIL;
        if (fragment) bytes(postprocess_fs_dxil); else bytes(postprocess_vs_dxil);
    } else {
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        if (fragment) bytes(postprocess_fs_spv); else bytes(postprocess_vs_spv);
    }
#endif
    return SDL_CreateGPUShader(device, &info);
}
}

Postprocess::~Postprocess() {
    if (boundaries_) SDL_ReleaseGPUBuffer(device_,boundaries_);
    if (scene_) SDL_ReleaseGPUTexture(device_,scene_);
    if (pipeline_) SDL_ReleaseGPUGraphicsPipeline(device_,pipeline_);
    if (sampler_) SDL_ReleaseGPUSampler(device_,sampler_);
}

// At a half texel, algebraically equivalent expressions can fall on opposite
// sides of lround after binary64 rounding. Cache only these ambiguous samples
// using the exact operation order of the CPU pass, once per configuration.
bool Postprocess::cacheBoundaries(int width,int height,FisheyeEffect::Settings settings,double extent) {
    struct Entry { Uint32 pixel,source; };
    std::vector<Entry> entries;
    const double cx=(width-1)*0.5,cy=(height-1)*0.5;
    const double aspect=settings.pixelAspect,strength=settings.strength;
    const double tolerance=std::max(width,height)*2e-14;
    for(int y=0;y<height;++y) {
        const double dy=y-cy;
        for(int x=0;x<width;++x) {
            const double dx=x-cx;
            const double radius=(dx*dx*aspect*aspect+dy*dy)/extent;
            const double scale=1.0-strength*(1.0-std::min(radius,1.0));
            const double sx=cx+dx*scale,sy=cy+dy*scale;
            if (std::abs(sx-std::floor(sx)-0.5)>tolerance &&
                std::abs(sy-std::floor(sy)-0.5)>tolerance) continue;
            entries.push_back({Uint32(y*width+x),Uint32(std::lround(sy)*width+std::lround(sx))});
        }
    }
    const Uint32 count=Uint32(entries.size());
    if (!count && boundaries_) { frame_.count=0; return true; }
    SDL_GPUBufferCreateInfo info{};
    info.usage=SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    info.size=Uint32(std::max<size_t>(1,count)*sizeof(Entry));
    auto* buffer=SDL_CreateGPUBuffer(device_,&info);
    if (!buffer) return false;
    if (count) {
        SDL_GPUTransferBufferCreateInfo upload{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,info.size};
        auto* transfer=SDL_CreateGPUTransferBuffer(device_,&upload);
        auto* data=transfer ? SDL_MapGPUTransferBuffer(device_,transfer,false) : nullptr;
        bool ok=false;
        if (data) {
            SDL_memcpy(data,entries.data(),info.size);
            SDL_UnmapGPUTransferBuffer(device_,transfer);
            if (auto* cmd=SDL_AcquireGPUCommandBuffer(device_)) {
                SDL_GPUTransferBufferLocation src{transfer,0};
                SDL_GPUBufferRegion dst{buffer,0,info.size};
                ok=vortex::gpu::recordCopyPass(cmd, [&](SDL_GPUCopyPass* copy) {
                    SDL_UploadToGPUBuffer(copy,&src,&dst,false);
                });
                if (ok) ok=SDL_SubmitGPUCommandBuffer(cmd);
                else SDL_CancelGPUCommandBuffer(cmd);
            }
        }
        if (transfer) SDL_ReleaseGPUTransferBuffer(device_,transfer);
        if (!ok) { SDL_ReleaseGPUBuffer(device_,buffer); return false; }
    }
    if (boundaries_) SDL_ReleaseGPUBuffer(device_,boundaries_);
    boundaries_=buffer;
    frame_.count=count;
    return true;
}

bool Postprocess::prepare(SDL_GPUTextureFormat format,int width,int height,FisheyeEffect::Settings settings) {
    const double cx=(width-1)*0.5, cy=(height-1)*0.5;
    const double a=settings.pixelAspect, strength=settings.strength;
    const double extent=cx*cx*a*a+cy*cy;
    if (width<2 || height<2 || !(a>0 && strength>=0 && strength<=1 && std::isfinite(extent)))
        return SDL_SetError("Invalid fisheye geometry or strength");
    active_=strength!=0;
    if (!active_) return true;
    if (!pipeline_ || format!=format_) {
        auto* vs=shader(device_,false);
        if (!vs) return false;
        auto* fs=shader(device_,true);
        SDL_GPUGraphicsPipeline* next=nullptr;
        if (fs) {
            SDL_GPUColorTargetDescription color{};
            color.format=format;
            SDL_GPUGraphicsPipelineCreateInfo info{};
            info.vertex_shader=vs;
            info.fragment_shader=fs;
            info.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            info.target_info.color_target_descriptions=&color;
            info.target_info.num_color_targets=1;
            next=SDL_CreateGPUGraphicsPipeline(device_,&info);
            SDL_ReleaseGPUShader(device_,fs);
        }
        SDL_ReleaseGPUShader(device_,vs);
        if (!next) return false;
        if (pipeline_) SDL_ReleaseGPUGraphicsPipeline(device_,pipeline_);
        pipeline_=next;
        format_=format;
        width_=0;
    }
    if (!sampler_) {
        SDL_GPUSamplerCreateInfo info{};
        sampler_=SDL_CreateGPUSampler(device_,&info);
        if (!sampler_) return false;
    }
    if (width_!=width || height_!=height) {
        SDL_GPUTextureCreateInfo info{};
        info.type=SDL_GPU_TEXTURETYPE_2D;
        info.format=format;
        info.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width=width;
        info.height=height;
        info.layer_count_or_depth=info.num_levels=1;
        auto* next=SDL_CreateGPUTexture(device_,&info);
        if (!next) return false;
        if (scene_) SDL_ReleaseGPUTexture(device_,scene_);
        scene_=next;
        width_=width;
        height_=height;
    }
    if (frame_.width==Uint32(width) && frame_.height==Uint32(height) &&
        cached_.strength==strength && cached_.pixelAspect==a) return true;
    if (!cacheBoundaries(width,height,settings,extent)) return false;
    cached_=settings;
    const double x=(a/extent)*a*strength, y=strength/extent;
    // Q96 coefficients. Keep products integer all the way to nearest texel:
    // Metal fast-math can discard compensated floating-point residuals.
    auto encode=[](double value,Uint32 (&words)[4]) {
        for (int i=3;i>=0;--i) {
            words[i]=Uint32(value);
            value=std::ldexp(value-words[i],32);
        }
    };
    encode(x,frame_.x);
    encode(y,frame_.y);
    frame_.width=width;
    frame_.height=height;
    return true;
}

void Postprocess::composite(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* output) const {
    (void)tryComposite(cmd,output);
}

bool Postprocess::tryComposite(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* output) const {
    if (!active_) return true;
    SDL_GPUColorTargetInfo target{};
    target.texture=output;
    target.load_op=SDL_GPU_LOADOP_DONT_CARE;
    target.store_op=SDL_GPU_STOREOP_STORE;
    return recordRenderPass(cmd,target,nullptr,[&](SDL_GPURenderPass* pass) {
        SDL_BindGPUGraphicsPipeline(pass,pipeline_);
        SDL_GPUTextureSamplerBinding source{scene_,sampler_};
        SDL_BindGPUFragmentSamplers(pass,0,&source,1);
        SDL_BindGPUFragmentStorageBuffers(pass,0,&boundaries_,1);
        SDL_PushGPUFragmentUniformData(cmd,0,&frame_,sizeof(frame_));
        SDL_DrawGPUPrimitives(pass,3,1,0,0);
    });
}
}
