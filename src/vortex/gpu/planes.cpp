#include "vortex/gpu/planes.h"
#include "planes_shaders.h"
#include <algorithm>
#include <cmath>



namespace vortex::gpu {
namespace {
SDL_GPUShader* shader(SDL_GPUDevice* device, bool fragment) {
    SDL_GPUShaderCreateInfo info{};
    info.entrypoint = fragment ? "fs" : "vs";
    info.stage = fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
    info.num_samplers = fragment;
    info.num_uniform_buffers = fragment;
    auto bytes = [&](const auto& data) { info.code = data; info.code_size = sizeof(data)-1; };
#ifdef __APPLE__
    info.format = SDL_GPU_SHADERFORMAT_MSL;
    bytes(planes_metal);
#else
    if (SDL_GetGPUShaderFormats(device) & SDL_GPU_SHADERFORMAT_DXIL) {
        info.format = SDL_GPU_SHADERFORMAT_DXIL;
        if (fragment) bytes(planes_fs_dxil); else bytes(planes_vs_dxil);
    } else {
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        if (fragment) bytes(planes_fs_spv); else bytes(planes_vs_spv);
    }
#endif
    return SDL_CreateGPUShader(device, &info);
}
}
Planes::~Planes() {
    if (pipeline_) SDL_ReleaseGPUGraphicsPipeline(device_,pipeline_);
}

bool Planes::initialize(SDL_GPUTextureFormat format) {
    if (pipeline_) return SDL_SetError("Plane pipeline already initialized");
    auto* vs = shader(device_,false);
    if (!vs) return false;
    auto* fs = shader(device_,true);
    if (fs) {
        SDL_GPUColorTargetDescription color{};
        color.format = format;
        SDL_GPUGraphicsPipelineCreateInfo p{};
        p.vertex_shader = vs;
        p.fragment_shader = fs;
        p.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        p.depth_stencil_state.enable_depth_test = p.depth_stencil_state.enable_depth_write = true;
        p.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER;
        p.target_info = {&color,1,SDL_GPU_TEXTUREFORMAT_D32_FLOAT,true};
        pipeline_ = SDL_CreateGPUGraphicsPipeline(device_,&p);
        SDL_ReleaseGPUShader(device_,fs);
    }
    SDL_ReleaseGPUShader(device_,vs);
    return pipeline_ != nullptr;
}

void Planes::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const CameraPose& camera,
                  const planes::Projection& p, double period, SDL_GPUTextureSamplerBinding atlas,
                  PlaneTile floor, PlaneTile ceiling) const {
    if (!(period>0 && std::isfinite(period) && p.focal>0 && std::isfinite(p.focal))) return;
    // Reduce the camera origin in double before sending periodic coordinates to the shader.
    struct Frame { float screen[4], camera[4], heights[4]; PlaneTile floor, ceiling; };
    const Frame frame{{p.width*0.5f,p.height*0.5f,float(p.focal),float(1/period)},
        {float(std::remainder(camera.x,period)/period),float(std::remainder(camera.y,period)/period),
         float(std::cos(camera.angle)),float(std::sin(camera.angle))},
        {float(p.eyeHeight),float(p.ceilingHeight-p.eyeHeight),float(std::min(1e-9/period,1e-9/256)),0},
        floor,ceiling};
    static_assert(sizeof(Frame)==80);
    SDL_PushGPUFragmentUniformData(cmd,0,&frame,sizeof(frame));
    SDL_BindGPUGraphicsPipeline(pass,pipeline_);
    SDL_BindGPUFragmentSamplers(pass,0,&atlas,1);
    SDL_DrawGPUPrimitives(pass,3,1,0,0);
}
}
