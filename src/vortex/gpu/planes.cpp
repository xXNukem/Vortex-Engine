#include <vortex/gpu/planes.h>

#include "horizontal_shaders.h"
#include "planes_shaders.h"
#include "lit_planes_shaders.h"
#include <vortex/render/first_person/ray_lighting.h>
#include "shader_setup.h"
#include "upload_instances.h"

#include <vortex/gpu/materials.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>

namespace vortex::gpu {
namespace {
SDL_GPUShader* shader(SDL_GPUDevice* device, bool fragment, bool horizontal, bool lit) {
    SDL_GPUShaderCreateInfo info{};
    info.num_samplers = fragment;
    info.num_storage_buffers = horizontal && fragment;
    info.num_uniform_buffers = !horizontal || !fragment;
    if (lit) {
        info.num_storage_buffers = fragment;
#ifdef __APPLE__
        return detail::createShader(device, fragment, info, lit_planes_metal);
#else
        return detail::createShader(device, fragment, info, lit_planes_vs_dxil, lit_planes_fs_dxil,
                                    lit_planes_vs_spv, lit_planes_fs_spv);
#endif
    }
#ifdef __APPLE__
    if (horizontal) return detail::createShader(device, fragment, info, horizontal_metal);
    return detail::createShader(device, fragment, info, planes_metal);
#else
    if (horizontal) {
        return detail::createShader(device, fragment, info, horizontal_vs_dxil, horizontal_fs_dxil,
                                    horizontal_vs_spv, horizontal_fs_spv);
    }
    return detail::createShader(device, fragment, info, planes_vs_dxil, planes_fs_dxil,
                                planes_vs_spv, planes_fs_spv);
#endif
}
}
Planes::~Planes() {
    if (skyTransfer_) SDL_ReleaseGPUTransferBuffer(device_,skyTransfer_);
    if (skyBuffer_) SDL_ReleaseGPUBuffer(device_,skyBuffer_);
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

bool Planes::initializePipeline(SDL_GPUTextureFormat format, bool horizontal, bool lit) {
    if (pipeline_) return SDL_SetError("Plane pipeline already initialized");
    auto* vs = shader(device_,false,horizontal,lit);
    if (!vs) return false;
    auto* fs = shader(device_,true,horizontal,lit);
    if (fs) {
        SDL_GPUColorTargetDescription color{};
        color.format = format;
        SDL_GPUGraphicsPipelineCreateInfo p{};
        p.vertex_shader = vs;
        p.fragment_shader = fs;
        p.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
        if (!horizontal) {
            p.depth_stencil_state.enable_depth_test = true;
            p.depth_stencil_state.enable_depth_write = true;
            p.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER;
        }
        p.target_info = detail::colorTarget(&color, !horizontal);
        static_assert(sizeof(HorizontalSpan)==88);
        SDL_GPUVertexBufferDescription buffer{0,sizeof(HorizontalSpan),SDL_GPU_VERTEXINPUTRATE_INSTANCE,0};
        SDL_GPUVertexAttribute attrs[]={{0,0,SDL_GPU_VERTEXELEMENTFORMAT_INT4,0},
            {1,0,SDL_GPU_VERTEXELEMENTFORMAT_UINT4,16},{2,0,SDL_GPU_VERTEXELEMENTFORMAT_UINT4,32},
            {3,0,SDL_GPU_VERTEXELEMENTFORMAT_INT4,48},{4,0,SDL_GPU_VERTEXELEMENTFORMAT_INT4,64},
            {5,0,SDL_GPU_VERTEXELEMENTFORMAT_UINT2,80}};
        if (horizontal) {
            p.vertex_input_state={&buffer,1,attrs,6};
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
    record(cmd,pass,camera,p,period,atlas,floor,ceiling,nullptr);
}

void Planes::record(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const CameraPose& camera,
                    const planes::Projection& p, double period, SDL_GPUTextureSamplerBinding atlas,
                    PlaneTile floor, PlaneTile ceiling, const std::vector<Group>* groups) const {
    if (horizontal_) return;
    if (!(period>0 && std::isfinite(period) && p.focal>0 && std::isfinite(p.focal))) return;
    // Reduce the camera origin in double before sending periodic coordinates to the shader.
    struct Frame {
        float screen[4], camera[4], heights[4];
        PlaneTile floor, ceiling;
        float grid[4]{}, extent[4]{};
    };
    Frame frame{{p.width*0.5f,p.height*0.5f,float(p.focal),float(period)},
        {float(std::remainder(camera.x,period)),float(std::remainder(camera.y,period)),
         float(std::cos(camera.angle)),float(std::sin(camera.angle))},
        {float(p.eyeHeight),float(p.ceilingHeight-p.eyeHeight),float(std::min(1e-9/period,1e-9/256)),0},
        floor,ceiling};
    const Uint32 frameBytes = probes_ ? sizeof(Frame) : 80;
    if (probes_) {
        const auto g = p.radiance->grid();
        frame.grid[0] = float(camera.x - g.origin.x);
        frame.grid[1] = float(camera.y - g.origin.y);
        frame.grid[2] = float(1 / g.pitch);
        frame.grid[3] = p.radiance->exposure() ? 1.f : 0.f;
        frame.extent[0] = float(g.width);
        frame.extent[1] = float(g.height);
        frame.extent[2] = float(p.radiance->planeEmission(false));
        frame.extent[3] = float(p.radiance->planeEmission(true));
    }
    if (!groups) SDL_PushGPUFragmentUniformData(cmd,0,&frame,frameBytes);
    SDL_BindGPUGraphicsPipeline(pass,pipeline_);
    SDL_BindGPUFragmentSamplers(pass,0,&atlas,1);
    if (probes_) SDL_BindGPUFragmentStorageBuffers(pass,0,&probes_,1);

    // Keep projection and material sampling on the GPU. Only the half-open
    // lighting intervals need double precision. A batch fits in 2 KiB and
    // does not change atlas identity or require a per-pixel upload.
    struct Batch {
        float pixel[4];
        Span spans[120];
    } batch{};
    static_assert(sizeof(Batch)==1936);
    if (!groups && !p.lighting()) {
        SDL_PushGPUVertexUniformData(cmd,0,&batch,sizeof(batch));
        SDL_DrawGPUPrimitives(pass,3,1,0,0);
        return;
    }
    batch.pixel[0]=2.f/p.width;
    batch.pixel[1]=2.f/p.height;
    Uint32 count=0;
    const auto flush=[&] {
        if (!count) return;
        SDL_PushGPUVertexUniformData(cmd,0,&batch,sizeof(batch));
        SDL_DrawGPUPrimitives(pass,4,count,0,0);
        count=0;
    };
    const auto emit=[&](Span span) {
        batch.spans[count++]=span;
        if (count==std::size(batch.spans)) flush();
    };
    if (groups) {
        for (const auto& group:*groups) {
            if (group.spans.empty()) continue;
            frame.floor=frame.ceiling=group.tile;
            frame.heights[0]=float(group.elevation>0 ? group.elevation : p.eyeHeight);
            frame.heights[1]=float(group.elevation>0 ? group.elevation : p.ceilingHeight-p.eyeHeight);
            SDL_PushGPUFragmentUniformData(cmd,0,&frame,frameBytes);
            for (auto span:group.spans) emit(span);
            flush();
        }
        return;
    }
    for (int y=0;y<p.height;++y) {
        const auto row=planes::projectRow(camera,p,y);
        if (!row) continue;
        const auto& tile=row->ceiling ? ceiling : floor;
        if (!tile.width || !tile.height) continue;
        planes::visitLightSpans(*row,0,p.width,p.lighting(),[&](int first,int end,unsigned gain) {
            emit({Uint32(first),Uint32(end),Uint32(y),gain});
        });
    }
    flush();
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
        s.begin = std::max<Sint32>(0, s.begin);
        s.end = std::min<Sint32>(width, s.end);
        if (s.row>=0 && s.row<height && s.begin<s.end) spans_.push_back(s);
    }
    return true;
}

// The leading word selects mapped U. Standalone spans keep their authored UV.
bool Planes::uploadSky(SDL_GPUCommandBuffer* cmd,const std::vector<std::int32_t>& columns) {
    if (columns.size()>=UINT32_MAX/4) return SDL_SetError("Sky map exceeds transfer limit");
    skyData_.clear();
    skyData_.push_back(!columns.empty());
    skyData_.insert(skyData_.end(),columns.begin(),columns.end());
    return detail::uploadInstances(device_,cmd,skyTransfer_,skyBuffer_,skyCapacity_,
        skyData_.data(),Uint32(skyData_.size()*4),SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ);
}

bool Planes::upload(SDL_GPUCommandBuffer* cmd) {
    // Standalone callers can cancel their command. Re-record the disabled
    // mode on retry, even if the buffer allocation survived.
    return horizontal_ && uploadSky(cmd,{}) && uploadSpans(cmd);
}

bool Planes::uploadSpans(SDL_GPUCommandBuffer* cmd) {
    return detail::uploadInstances(device_,cmd,transfer_,instances_,capacity_,
        spans_.data(),Uint32(spans_.size()*sizeof(HorizontalSpan)));
}

void Planes::drawHorizontalSpans(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass,
                                 SDL_GPUTextureSamplerBinding atlas) const {
    detail::drawInstances(cmd, pass, pipeline_, instances_, viewport_, atlas, spans_.size(),skyBuffer_);
}
}
