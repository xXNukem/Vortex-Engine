#include <limits>
#include "vortex/gpu/walls.h"
#include "walls_shaders.h"
#include "upload_instances.h"
#include "prepared_shaders.h"
#include "vortex/gpu/materials.h"
#include <algorithm>
#include <cmath>
#include <cstring>


namespace vortex::gpu {
namespace {
SDL_GPUShader* shader(SDL_GPUDevice* device, bool fragment, bool prepared) {
    SDL_GPUShaderCreateInfo info{};
    info.entrypoint = fragment ? "fs" : "vs";
    info.stage = fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
    info.num_samplers = fragment;
    info.num_uniform_buffers = !fragment;
    auto bytes = [&](const auto& data) { info.code = data; info.code_size = sizeof(data)-1; };
#ifdef __APPLE__
    info.format = SDL_GPU_SHADERFORMAT_MSL;
    (prepared ? bytes(prepared_metal) : bytes(walls_metal));
#else
    if (SDL_GetGPUShaderFormats(device) & SDL_GPU_SHADERFORMAT_DXIL) {
        info.format = SDL_GPU_SHADERFORMAT_DXIL;
        if (fragment) (prepared ? bytes(prepared_fs_dxil) : bytes(walls_fs_dxil)); else (prepared ? bytes(prepared_vs_dxil) : bytes(walls_vs_dxil));
    } else {
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        if (fragment) (prepared ? bytes(prepared_fs_spv) : bytes(walls_fs_spv)); else (prepared ? bytes(prepared_vs_spv) : bytes(walls_vs_spv));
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
    return initializePipeline(format,false);
}

bool Walls::initializeVerticalSpans(SDL_GPUTextureFormat format) {
    return initializePipeline(format,true);
}

bool Walls::initializePipeline(SDL_GPUTextureFormat format, bool prepared) {
    if (pipeline_) return SDL_SetError("Wall pipeline already initialized");
    auto* vs = shader(device_,false,prepared);
    if (!vs) return false;
    auto* fs = shader(device_,true,prepared);
    if (fs) {
        SDL_GPUVertexBufferDescription buffer{0,sizeof(Column),SDL_GPU_VERTEXINPUTRATE_INSTANCE,0};
        SDL_GPUVertexAttribute attrs[] = {{0,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,0},
            {1,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,16},{2,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,32}};
        SDL_GPUColorTargetDescription color{};
        color.format = format;
        SDL_GPUGraphicsPipelineCreateInfo p{};
        p.vertex_shader = vs;
        p.fragment_shader = fs;
        p.vertex_input_state = {&buffer,1,attrs,3};
        SDL_GPUVertexAttribute spanAttrs[] = {{0,0,SDL_GPU_VERTEXELEMENTFORMAT_UINT4,0},
                                              {1,0,SDL_GPU_VERTEXELEMENTFORMAT_UINT4,16}};
        if (prepared) {
            buffer.pitch=sizeof(SpanInstance);
            p.vertex_input_state={&buffer,1,spanAttrs,2};
        }
        p.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
        p.depth_stencil_state.enable_depth_test = p.depth_stencil_state.enable_depth_write = true;
        p.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER;
        p.target_info = {&color,1,SDL_GPU_TEXTUREFORMAT_D32_FLOAT,true};
        if (prepared) {
            p.depth_stencil_state={};
            p.target_info={&color,1,SDL_GPU_TEXTUREFORMAT_INVALID,false};
        }
        pipeline_ = SDL_CreateGPUGraphicsPipeline(device_,&p);
        SDL_ReleaseGPUShader(device_,fs);
    }
    SDL_ReleaseGPUShader(device_,vs);
    prepared_=prepared && pipeline_;
    return pipeline_ != nullptr;
}

// The fragment pipeline uses binary32. Keep its continuous column except
// where a centre would cross a different texel boundary than the CPU sampler.
void Walls::appendColumn(Column column,const ProjectedColumn& projected) {
    if (column.rows<=1) { columns_.push_back(column); return; }
    auto& cache=sampling_[int(column.x)];
    const double height=projected.unclippedBottom-projected.unclippedTop;
    const int first=int(column.first),end=int(column.end),rows=int(column.rows);
    if (cache.top!=projected.unclippedTop || cache.height!=height ||
        cache.first!=first || cache.end!=end || cache.rows!=rows) {
        cache.rows=0;
        cache.exceptions.clear();
        const auto check=[&](int y) {
            const float sample=((float(y)+.5f)-column.top)*column.rowsPerPixel;
            const int encoded=int(std::clamp(sample,0.f,float(rows-1)));
            const int exact=wallTextureRow(y,projected.unclippedTop,height,rows);
            if (encoded!=exact) cache.exceptions.push_back({y,exact});
        };
        // With less than a quarter pixel of possible binary32 error the
        // nearest pixel centre is the only candidate at each texel boundary.
        // Fall back to the full visible range for extreme projections.
        const double uncertainty=8*std::numeric_limits<float>::epsilon()*
            (std::abs(projected.unclippedTop)+height+end+1);
        if (rows<end-first && uncertainty<.25) {
            for (int row=1;row<rows;++row) {
                const double boundary=projected.unclippedTop+height*row/rows;
                if (boundary>=first && boundary<end) check(int(std::floor(boundary)));
            }
        } else {
            for (int y=first;y<end;++y) check(y);
        }
        cache.top=projected.unclippedTop; cache.height=height;
        cache.first=first; cache.end=end; cache.rows=rows;
    }
    for (const auto& boundary:cache.exceptions) {
        if (column.first<boundary.y) {
            auto before=column;
            before.end=float(boundary.y);
            columns_.push_back(before);
        }
        auto pixel=column;
        pixel.first=float(boundary.y);
        pixel.end=float(boundary.y+1);
        pixel.rowsPerPixel=0;
        pixel.texY+=float(boundary.row);
        pixel.rows=1;
        columns_.push_back(pixel);
        column.first=pixel.end;
    }
    if (column.first<column.end) columns_.push_back(column);
}

bool Walls::prepare(const first_person::View& view, ResolveWall resolve, const void* context) {
    return prepare(view,resolve,context,nullptr);
}

bool Walls::prepare(const first_person::View& view, ResolveWall resolve, const void* context,
                    std::vector<double>* spriteColumnDepth) {
    if (prepared_) return SDL_SetError("Expected standard wall pipeline");
    columns_.clear();
    int w = view.projection.width, h = view.projection.height;
    if (!resolve || w <= 0 || h <= 0 || size_t(w) > UINT32_MAX/sizeof(Column))
        return SDL_SetError("Invalid wall view");
    columns_.reserve(w);
    sampling_.resize(w);
    viewport_[0] = float(w);
    viewport_[1] = float(h);
    if (spriteColumnDepth) spriteColumnDepth->assign(w, INFINITY);
    struct State { std::vector<double>* depths; Walls& walls; ResolveWall resolve; const void* context; int height; const first_person::View& view; };
    State state{spriteColumnDepth,*this,resolve,context,h,view};
    return first_person::visitWallColumns(view, [](void* data,int x,const RayHit& hit,const ProjectedColumn& p) {
        auto& s = *static_cast<State*>(data);
        if (s.depths) (*s.depths)[x] = hit.distance;
        auto boundary = [&](double y) { return float(std::ceil(std::clamp(y,0.,double(s.height))-0.5)); };
        float first = boundary(p.unclippedTop), end = boundary(p.unclippedBottom);
        if (first >= end) return true;
        auto t = s.resolve(s.context,hit);
        if (t.x < 0 || t.firstRow < 0 || t.rows <= 0) return SDL_SetError("Invalid wall texel range");
        const double shade=distanceShade(p.depth,s.view.wallAttenuation);
        const int lightScale=wallLightScale(shade,first_person::wallLightGain(s.view,x,hit));
        s.walls.appendColumn({float(x),first,end,float(1/(1+hit.distance)),float(p.unclippedTop),
            float(t.rows/(p.unclippedBottom-p.unclippedTop)),float(shade),
            float(t.x),float(t.firstRow),float(t.rows),float(lightScale)},p);
        return true;
    }, &state);
}

bool Walls::prepareVerticalSpans(int width, int height, const first_person::ColumnSpans* columns,
                                 const first_person::VerticalSpan* spans, size_t count,
                                 const Materials& atlas) {
    spans_.clear();
    auto invalid = [&] { spans_.clear(); return SDL_SetError("Invalid prepared wall spans"); };
    if (!prepared_ || width<=0 || height<=0 || !columns || (!spans && count)) return invalid();
    viewport_[0]=float(width);
    viewport_[1]=float(height);
    for (int x=0; x<width; ++x) {
        const auto range=columns[x];
        if (range.first>count || range.count>count-range.first) return invalid();
        for (size_t i=range.first; i<size_t(range.first)+range.count; ++i) {
            const auto& s=spans[i];
            if (s.end<s.begin || s.divisor<=0) return invalid();
            int begin=std::max(0,s.begin);
            const int end=std::min(height,s.end);
            if (begin>=end) continue;
            auto numerator=[&](int y) { return s.phase+(Sint64(y)-s.origin)*s.step; };
            const auto first=numerator(begin), last=numerator(end-1);
            if (std::min(first,last)<0 || s.offset>=atlas.sampleCount() ||
                Uint64(std::max(first,last)/s.divisor)>=atlas.sampleCount()-s.offset) return invalid();
            const Uint32 step=Uint32(s.step<0 ? -Sint64(s.step) : s.step);
            while (begin<end) {
                const auto n=numerator(begin);
                Uint32 phase=Uint32(n%s.divisor);
                if (s.step<0) phase=Uint32(s.divisor)-1-phase;
                // Rebase before the 32-bit fragment numerator would wrap.
                const Uint64 limit=step ? 1+Uint64((UINT32_MAX-phase)/step) : Uint64(end-begin);
                const int next=begin+int(std::min<Uint64>(end-begin,limit));
                if (spans_.size()>=UINT32_MAX/sizeof(SpanInstance)) return invalid();
                spans_.push_back({Uint32(x),Uint32(begin),Uint32(next),Uint32(s.step<0),
                                  s.offset+Uint32(n/s.divisor),phase,step,Uint32(s.divisor)});
                begin=next;
            }
        }
    }
    return true;
}

size_t Walls::uploadBytes() const {
    return prepared_ ? spans_.size()*sizeof(SpanInstance) : columns_.size()*sizeof(Column);
}

bool Walls::upload(SDL_GPUCommandBuffer* cmd) {
    if (uploadBytes()>UINT32_MAX) return SDL_SetError("Wall instance buffer exceeds device range");
    auto bytes = Uint32(uploadBytes());
    const void* data=prepared_ ? static_cast<const void*>(spans_.data()) : columns_.data();
    return detail::uploadInstances(device_,cmd,transfer_,instances_,capacity_,data,bytes);
}

void Walls::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTextureSamplerBinding atlas) const {
    const auto count=prepared_ ? spans_.size() : columns_.size();
    if (!count) return;
    SDL_GPUBufferBinding binding{instances_,0};
    SDL_PushGPUVertexUniformData(cmd,0,viewport_,sizeof(viewport_));
    SDL_BindGPUGraphicsPipeline(pass,pipeline_);
    SDL_BindGPUVertexBuffers(pass,0,&binding,1);
    SDL_BindGPUFragmentSamplers(pass,0,&atlas,1);
    SDL_DrawGPUPrimitives(pass,4,Uint32(count),0,0);
}
}
