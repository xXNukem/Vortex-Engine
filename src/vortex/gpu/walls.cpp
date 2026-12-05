#include "vortex/gpu/walls.h"
#include "walls_shaders.h"
#include <algorithm>
#include <cmath>
#include <cstring>


namespace vortex::gpu {
namespace {
SDL_GPUShader* shader(SDL_GPUDevice* device, bool fragment) {
    SDL_GPUShaderCreateInfo info{};
    info.entrypoint = fragment ? "fs" : "vs";
    info.stage = fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
    info.num_samplers = fragment;
    info.num_uniform_buffers = !fragment;
    auto bytes = [&](const auto& data) { info.code = data; info.code_size = sizeof(data)-1; };
#ifdef __APPLE__
    info.format = SDL_GPU_SHADERFORMAT_MSL;
    bytes(walls_metal);
#else
    if (SDL_GetGPUShaderFormats(device) & SDL_GPU_SHADERFORMAT_DXIL) {
        info.format = SDL_GPU_SHADERFORMAT_DXIL;
        if (fragment) bytes(walls_fs_dxil); else bytes(walls_vs_dxil);
    } else {
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        if (fragment) bytes(walls_fs_spv); else bytes(walls_vs_spv);
    }
#endif
    return SDL_CreateGPUShader(device, &info);
}
}
Walls::~Walls() {
    if (pipeline_) SDL_ReleaseGPUGraphicsPipeline(device_,pipeline_);
    if (transfer_) SDL_ReleaseGPUTransferBuffer(device_,transfer_);
    if (instances_) SDL_ReleaseGPUBuffer(device_,instances_);
}

bool Walls::initialize(SDL_GPUTextureFormat format) {
    if (pipeline_) return SDL_SetError("Wall pipeline already initialized");
    auto* vs = shader(device_,false);
    if (!vs) return false;
    auto* fs = shader(device_,true);
    if (fs) {
        SDL_GPUVertexBufferDescription buffer{0,sizeof(Column),SDL_GPU_VERTEXINPUTRATE_INSTANCE,0};
        SDL_GPUVertexAttribute attrs[] = {{0,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,0},
            {1,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,16},{2,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,32}};
        SDL_GPUColorTargetDescription color{};
        color.format = format;
        SDL_GPUGraphicsPipelineCreateInfo p{};
        p.vertex_shader = vs;
        p.fragment_shader = fs;
        p.vertex_input_state = {&buffer,1,attrs,3};
        p.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
        p.depth_stencil_state.enable_depth_test = p.depth_stencil_state.enable_depth_write = true;
        p.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER;
        p.target_info = {&color,1,SDL_GPU_TEXTUREFORMAT_D32_FLOAT,true};
        pipeline_ = SDL_CreateGPUGraphicsPipeline(device_,&p);
        SDL_ReleaseGPUShader(device_,fs);
    }
    SDL_ReleaseGPUShader(device_,vs);
    return pipeline_ != nullptr;
}

bool Walls::prepare(const first_person::View& view, ResolveWall resolve, const void* context) {
    return prepare(view,resolve,context,nullptr);
}

bool Walls::prepare(const first_person::View& view, ResolveWall resolve, const void* context,
                    std::vector<double>* spriteColumnDepth) {
    columns_.clear();
    int w = view.projection.width, h = view.projection.height;
    if (!resolve || w <= 0 || h <= 0 || size_t(w) > UINT32_MAX/sizeof(Column))
        return SDL_SetError("Invalid wall view");
    columns_.reserve(w);
    viewport_[0] = float(w);
    viewport_[1] = float(h);
    if (spriteColumnDepth) spriteColumnDepth->assign(w, INFINITY);
    struct State { std::vector<double>* depths; Walls& walls; ResolveWall resolve; const void* context; int height; };
    State state{spriteColumnDepth,*this,resolve,context,h};
    return first_person::visitWallColumns(view, [](void* data,int x,const RayHit& hit,const ProjectedColumn& p) {
        auto& s = *static_cast<State*>(data);
        if (s.depths) (*s.depths)[x] = hit.distance;
        auto boundary = [&](double y) { return float(std::ceil(std::clamp(y,0.,double(s.height))-0.5)); };
        float first = boundary(p.unclippedTop), end = boundary(p.unclippedBottom);
        if (first >= end) return true;
        auto t = s.resolve(s.context,hit);
        if (t.x < 0 || t.firstRow < 0 || t.rows <= 0) return SDL_SetError("Invalid wall texel range");
        s.walls.columns_.push_back({float(x),first,end,float(1/(1+hit.distance)),float(p.unclippedTop),
            float(t.rows/(p.unclippedBottom-p.unclippedTop)),float(distanceShade(p.depth)),
            float(t.x),float(t.firstRow),float(t.rows)});
        return true;
    }, &state);
}

size_t Walls::uploadBytes() const { return columns_.size()*sizeof(Column); }

bool Walls::upload(SDL_GPUCommandBuffer* cmd) {
    auto bytes = Uint32(uploadBytes());
    if (!bytes) return true;
    if (bytes > capacity_) {
        Uint32 capacity = bytes;
        SDL_GPUTransferBufferCreateInfo t{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,capacity};
        auto* transfer = SDL_CreateGPUTransferBuffer(device_,&t);
        if (!transfer) return false;
        SDL_GPUBufferCreateInfo b{SDL_GPU_BUFFERUSAGE_VERTEX,capacity};
        auto* buffer = SDL_CreateGPUBuffer(device_,&b);
        if (!buffer) {
            SDL_ReleaseGPUTransferBuffer(device_,transfer);
            return false;
        }
        if (transfer_) SDL_ReleaseGPUTransferBuffer(device_,transfer_);
        if (instances_) SDL_ReleaseGPUBuffer(device_,instances_);
        transfer_ = transfer;
        instances_ = buffer;
        capacity_ = capacity;
    }
    auto* ptr = SDL_MapGPUTransferBuffer(device_,transfer_,true);
    if (!ptr) return false;
    std::memcpy(ptr,columns_.data(),bytes);
    SDL_UnmapGPUTransferBuffer(device_,transfer_);
    auto* pass = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation source{transfer_,0};
    SDL_GPUBufferRegion dest{instances_,0,bytes};
    SDL_UploadToGPUBuffer(pass,&source,&dest,true);
    SDL_EndGPUCopyPass(pass);
    return true;
}

void Walls::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTextureSamplerBinding atlas) const {
    if (columns_.empty()) return;
    SDL_GPUBufferBinding binding{instances_,0};
    SDL_PushGPUVertexUniformData(cmd,0,viewport_,sizeof(viewport_));
    SDL_BindGPUGraphicsPipeline(pass,pipeline_);
    SDL_BindGPUVertexBuffers(pass,0,&binding,1);
    SDL_BindGPUFragmentSamplers(pass,0,&atlas,1);
    SDL_DrawGPUPrimitives(pass,4,Uint32(columns_.size()),0,0);
}
}
