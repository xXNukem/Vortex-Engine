#include "vortex/gpu/planes.h"
#include "planes_shaders.h"
#include "horizontal_shaders.h"
#include "vortex/gpu/materials.h"
#include "upload_instances.h"
#include <algorithm>
#include <cmath>



namespace vortex::gpu {
namespace {
SDL_GPUShader* shader(SDL_GPUDevice* device, bool fragment, bool horizontal) {
    SDL_GPUShaderCreateInfo info{};
    info.entrypoint = fragment ? "fs" : "vs";
    info.stage = fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
    info.num_samplers = fragment;
    info.num_uniform_buffers = horizontal ? !fragment : fragment;
    auto bytes = [&](const auto& data) { info.code = data; info.code_size = sizeof(data)-1; };
#ifdef __APPLE__
    info.format = SDL_GPU_SHADERFORMAT_MSL;
    (horizontal ? bytes(horizontal_metal) : bytes(planes_metal));
#else
    if (SDL_GetGPUShaderFormats(device) & SDL_GPU_SHADERFORMAT_DXIL) {
        info.format = SDL_GPU_SHADERFORMAT_DXIL;
        if (fragment) (horizontal ? bytes(horizontal_fs_dxil) : bytes(planes_fs_dxil)); else (horizontal ? bytes(horizontal_vs_dxil) : bytes(planes_vs_dxil));
    } else {
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        if (fragment) (horizontal ? bytes(horizontal_fs_spv) : bytes(planes_fs_spv)); else (horizontal ? bytes(horizontal_vs_spv) : bytes(planes_vs_spv));
    }
#endif
    return SDL_CreateGPUShader(device, &info);
}
}
Planes::~Planes() {
    if (transfer_) SDL_ReleaseGPUTransferBuffer(device_,transfer_);
    if (instances_) SDL_ReleaseGPUBuffer(device_,instances_);
    if (pipeline_) SDL_ReleaseGPUGraphicsPipeline(device_,pipeline_);
}

bool Planes::initialize(SDL_GPUTextureFormat format) {
    return initializePipeline(format,false);
}

bool Planes::initializeHorizontalSpans(SDL_GPUTextureFormat format) {
    return initializePipeline(format,true);
}

bool Planes::initializePipeline(SDL_GPUTextureFormat format, bool horizontal) {
    if (pipeline_) return SDL_SetError("Plane pipeline already initialized");
    auto* vs = shader(device_,false,horizontal);
    if (!vs) return false;
    auto* fs = shader(device_,true,horizontal);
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
        static_assert(sizeof(HorizontalSpan)==80);
        SDL_GPUVertexBufferDescription buffer{0,sizeof(HorizontalSpan),SDL_GPU_VERTEXINPUTRATE_INSTANCE,0};
        SDL_GPUVertexAttribute attrs[]={{0,0,SDL_GPU_VERTEXELEMENTFORMAT_INT4,0},
            {1,0,SDL_GPU_VERTEXELEMENTFORMAT_UINT4,16},{2,0,SDL_GPU_VERTEXELEMENTFORMAT_UINT4,32},
            {3,0,SDL_GPU_VERTEXELEMENTFORMAT_INT4,48},{4,0,SDL_GPU_VERTEXELEMENTFORMAT_INT4,64}};
        if (horizontal) {
            p.vertex_input_state={&buffer,1,attrs,5};
            p.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
            p.depth_stencil_state={};
            p.target_info={&color,1,SDL_GPU_TEXTUREFORMAT_INVALID,false};
        }
        pipeline_ = SDL_CreateGPUGraphicsPipeline(device_,&p);
        SDL_ReleaseGPUShader(device_,fs);
    }
    SDL_ReleaseGPUShader(device_,vs);
    horizontal_=horizontal && pipeline_;
    return pipeline_ != nullptr;
}

void Planes::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const CameraPose& camera,
                  const planes::Projection& p, double period, SDL_GPUTextureSamplerBinding atlas,
                  PlaneTile floor, PlaneTile ceiling) const {
    if (horizontal_) return;
    if (!(period>0 && std::isfinite(period) && p.focal>0 && std::isfinite(p.focal))) return;
    // Reduce the camera origin in double before sending periodic coordinates to the shader.
    struct Frame { float screen[4], camera[4], heights[4]; PlaneTile floor, ceiling; float light[4],gain[4]; };
    const Frame frame{{p.width*0.5f,p.height*0.5f,float(p.focal),float(1/period)},
        {float(std::remainder(camera.x,period)/period),float(std::remainder(camera.y,period)/period),
         float(std::cos(camera.angle)),float(std::sin(camera.angle))},
        {float(p.eyeHeight),float(p.ceilingHeight-p.eyeHeight),float(std::min(1e-9/period,1e-9/256)),0},
        floor,ceiling,
        {p.light ? float(camera.x-p.light->x) : 0,p.light ? float(camera.y-p.light->y) : 0,
         p.light ? float(.5*p.light->cellSize) : 0,p.light ? float((.5+p.light->radius)*p.light->cellSize) : 0},
        {p.light ? float(p.light->base) : 255,p.light ? float(p.light->centerGain()) : 255,
         p.light ? float(p.light->neighborGain()) : 255,p.light ? 1.f : 0.f}};
    static_assert(sizeof(Frame)==112);
    SDL_PushGPUFragmentUniformData(cmd,0,&frame,sizeof(frame));
    SDL_BindGPUGraphicsPipeline(pass,pipeline_);
    SDL_BindGPUFragmentSamplers(pass,0,&atlas,1);
    SDL_DrawGPUPrimitives(pass,3,1,0,0);
}

bool Planes::prepareHorizontalSpans(int width, int height, const HorizontalSpan* spans,
                                    size_t count, const Materials& atlas) {
    spans_.clear();
    if (!horizontal_ || width<=0 || height<=0 || (!spans && count) ||
        count>UINT32_MAX/sizeof(HorizontalSpan)) return SDL_SetError("Invalid horizontal span batch");
    viewport_[0]=float(width);
    viewport_[1]=float(height);
    for (size_t i=0; i<count; ++i) {
        auto s=spans[i];
        if (s.end<s.begin || !atlas.contains(s.material) ||
            ((s.alternate.width || s.alternate.height) && !atlas.contains(s.alternate))) {
            spans_.clear();
            return SDL_SetError("Invalid horizontal span");
        }
        s.begin=std::max(0,s.begin);
        s.end=std::min(width,s.end);
        if (s.row>=0 && s.row<height && s.begin<s.end) spans_.push_back(s);
    }
    return true;
}

bool Planes::upload(SDL_GPUCommandBuffer* cmd) {
    return horizontal_ && detail::uploadInstances(device_,cmd,transfer_,instances_,capacity_,
        spans_.data(),Uint32(spans_.size()*sizeof(HorizontalSpan)));
}

void Planes::drawHorizontalSpans(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass,
                                 SDL_GPUTextureSamplerBinding atlas) const {
    if (spans_.empty()) return;
    SDL_GPUBufferBinding binding{instances_,0};
    SDL_PushGPUVertexUniformData(cmd,0,viewport_,sizeof(viewport_));
    SDL_BindGPUGraphicsPipeline(pass,pipeline_);
    SDL_BindGPUVertexBuffers(pass,0,&binding,1);
    SDL_BindGPUFragmentSamplers(pass,0,&atlas,1);
    SDL_DrawGPUPrimitives(pass,4,Uint32(spans_.size()),0,0);
}
}
