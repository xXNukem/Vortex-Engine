#include <vortex/gpu/walls.h>

#include "../render/first_person/walls/masked_walls.h"
#include "prepared_shaders.h"
#include "shader_setup.h"
#include "upload_instances.h"
#include "walls_shaders.h"
#include "lit_walls_shaders.h"
#include <vortex/render/first_person/ray_lighting.h>

#include <vortex/gpu/materials.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace vortex::gpu {
namespace {
SDL_GPUShader* shader(SDL_GPUDevice* device, bool fragment, bool prepared, bool lit) {
    SDL_GPUShaderCreateInfo info{};
    info.num_samplers = fragment;
    info.num_uniform_buffers = !fragment;
    if (lit) {
        info.num_storage_buffers = fragment;
#ifdef __APPLE__
        return detail::createShader(device, fragment, info, lit_walls_metal);
#else
        return detail::createShader(device, fragment, info, lit_walls_vs_dxil, lit_walls_fs_dxil,
                                    lit_walls_vs_spv, lit_walls_fs_spv);
#endif
    }
#ifdef __APPLE__
    if (prepared) return detail::createShader(device, fragment, info, prepared_metal);
    return detail::createShader(device, fragment, info, walls_metal);
#else
    if (prepared) {
        return detail::createShader(device, fragment, info, prepared_vs_dxil, prepared_fs_dxil,
                                    prepared_vs_spv, prepared_fs_spv);
    }
    return detail::createShader(device, fragment, info, walls_vs_dxil, walls_fs_dxil,
                                walls_vs_spv, walls_fs_spv);
#endif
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

bool Walls::initializePipeline(SDL_GPUTextureFormat format, bool prepared, bool lit) {
    if (pipeline_) return SDL_SetError("Wall pipeline already initialized");
    auto* vs = shader(device_,false,prepared,lit);
    if (!vs) return false;
    auto* fs = shader(device_,true,prepared,lit);
    if (fs) {
        SDL_GPUVertexBufferDescription buffer{0,sizeof(Column),SDL_GPU_VERTEXINPUTRATE_INSTANCE,0};
        SDL_GPUVertexAttribute attrs[] = {{0,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,0},
            {1,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,16},{2,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,32},
            {3,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,sizeof(Column)}};
        SDL_GPUColorTargetDescription color{};
        color.format = format;
        SDL_GPUGraphicsPipelineCreateInfo p{};
        p.vertex_shader = vs;
        p.fragment_shader = fs;
        lit_ = lit;
        if (lit) buffer.pitch = sizeof(LitColumn);
        p.vertex_input_state = {&buffer,1,attrs,lit ? 4u : 3u};
        SDL_GPUVertexAttribute spanAttrs[] = {{0,0,SDL_GPU_VERTEXELEMENTFORMAT_UINT4,0},
                                              {1,0,SDL_GPU_VERTEXELEMENTFORMAT_UINT4,16},
                                              {2,0,SDL_GPU_VERTEXELEMENTFORMAT_UINT2,32}};
        if (prepared) {
            buffer.pitch=sizeof(SpanInstance);
            p.vertex_input_state={&buffer,1,spanAttrs,3};
        }
        p.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
        if (!prepared) {
            p.depth_stencil_state.enable_depth_test = true;
            p.depth_stencil_state.enable_depth_write = true;
            p.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER;
        }
        p.target_info = detail::colorTarget(&color, !prepared);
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
        cache.first!=first || cache.end!=end || cache.rows!=rows || cache.centerOut!=projected.centerOut) {
        cache.rows=0;
        cache.exceptions.clear();
        const auto check=[&](int y) {
            const float sample=((float(y)+.5f)-column.top)*column.rowsPerPixel;
            const int encoded=int(std::clamp(sample,0.f,float(rows-1)));
            const int exact=projectedTextureRow(y,projected,rows);
            if (encoded!=exact) cache.exceptions.push_back({y,exact});
        };
        // With less than a quarter pixel of possible binary32 error the
        // nearest pixel centre is the only candidate at each texel boundary.
        // Scan the visible range for extreme projections or a split phase.
        const double uncertainty=8*std::numeric_limits<float>::epsilon()*
            (std::abs(projected.unclippedTop)+height+end+1);
        if (!projected.centerOut && rows<end-first && uncertainty<.25) {
            for (int row=1;row<rows;++row) {
                const double boundary=projected.unclippedTop+height*row/rows;
                if (boundary>=first && boundary<end) check(int(std::floor(boundary)));
            }
        } else {
            for (int y=first;y<end;++y) check(y);
        }
        cache.top=projected.unclippedTop; cache.height=height;
        cache.first=first; cache.end=end; cache.rows=rows;
        cache.centerOut=projected.centerOut;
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
    if (lit_ != bool(view.radiance)) return SDL_SetError("Use SceneRenderer for spatial lighting");
    litColumns_.clear();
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
        const auto first = float(wall_detail::coverageEdge(p.unclippedTop, s.height));
        const auto end = float(wall_detail::coverageEdge(p.unclippedBottom, s.height));
        if (first >= end) return true;
        return s.walls.appendWall(s.view, x, hit, p, s.resolve(s.context, hit), int(first), int(end));
    }, &state);
}

bool Walls::appendWall(const first_person::View& view, int x, const RayHit& hit,
                       const ProjectedColumn& p, WallTexels t, int begin, int end) {
    if (t.x < 0 || t.firstRow < 0 || t.rows <= 0) return SDL_SetError("Invalid wall texel range");
    const double shade = distanceShade(p.depth, view.wallAttenuation);
    const int lightScale = wallLightScale(shade, first_person::wallLightGain(view, x, hit));
    const auto first = columns_.size();
    appendColumn({float(x), float(begin), float(end), float(1 / (1 + hit.distance)), float(p.unclippedTop),
                  float(t.rows / (p.unclippedBottom - p.unclippedTop)), float(shade),
                  float(t.x), float(t.firstRow), float(t.rows), float(lightScale)}, p);
    if (lit_) {
        const auto coord = view.radiance->wall(view.scene, hit);
        // The inverse projected height is positive. Its sign selects the response.
        const auto scale = float((view.radiance->exposure() ? -1. : 1.) /
                                 (p.unclippedBottom - p.unclippedTop));
        for (auto k = first; k < columns_.size(); ++k)
            litColumns_.push_back({columns_[k],float(coord.face),float(coord.u),scale});
    }
    return true;
}

bool Walls::prepare(const first_person::View& view, ResolveWall resolve, const void* context,
                    std::vector<double>& opaque, const first_person::SceneStyle& style,
                    std::vector<WallDepthRun>& coverage) {
    coverage.clear();
    if (!prepare(view, resolve, context, &opaque)) return false;
    const auto opaqueCount = columns_.size();
    const auto emit = [&](int x, const RayHit& hit, const ProjectedColumn& p,
                          const first_person::WallSample& sample, const std::vector<first_person::VerticalSpan>& runs) {
        const auto texels = resolve(context, hit);
        if (sample.texture && texels.rows != sample.texture->height) return false;
        for (const auto& run : runs) {
            if (!appendWall(view, x, hit, p, texels, run.begin, run.end)) return false;
            coverage.push_back({x, run.begin, run.end, hit.distance});
        }
        return true;
    };
    if (!wall_detail::visitMasked(view, style, opaque, 0, view.projection.width, emit))
        return SDL_SetError("Invalid masked wall material or atlas column");

    // Visible runs are strictly nearer in double precision. Draw them first
    // so a D32 rounding tie cannot give the opaque background precedence.
    if (!coverage.empty()) std::rotate(columns_.begin(), columns_.begin() + opaqueCount, columns_.end());
    return true;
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
            if (!first_person::span_detail::samplesFit(s, begin, end, atlas.sampleCount())) return invalid();
            const Uint32 step=Uint32(s.step<0 ? -Sint64(s.step) : s.step);
            while (begin<end) {
                const auto n = first_person::spanNumerator(s, begin);
                Uint32 phase=Uint32(n%s.divisor);
                if (s.step<0) phase=Uint32(s.divisor)-1-phase;
                // Rebase before the 32-bit fragment numerator would wrap.
                const Uint64 limit=step ? 1+Uint64((UINT32_MAX-phase)/step) : Uint64(end-begin);
                const int next=begin+int(std::min<Uint64>(end-begin,limit));
                if (spans_.size()>=UINT32_MAX/sizeof(SpanInstance)) return invalid();
                spans_.push_back({Uint32(x),Uint32(begin),Uint32(next),Uint32(s.step<0),
                                  s.offset+Uint32(n/s.divisor),phase,step,Uint32(s.divisor),s.light});
                begin=next;
            }
        }
    }
    return true;
}

size_t Walls::uploadBytes() const {
    if (lit_) return litColumns_.size()*sizeof(LitColumn);
    return prepared_ ? spans_.size()*sizeof(SpanInstance) : columns_.size()*sizeof(Column);
}

bool Walls::upload(SDL_GPUCommandBuffer* cmd) {
    const auto bytes = uploadBytes();
    if (bytes > UINT32_MAX) return SDL_SetError("Wall instance buffer exceeds device range");
    const void* data=prepared_ ? static_cast<const void*>(spans_.data()) : columns_.data();
    if (lit_) data = litColumns_.data();
    return detail::uploadInstances(device_, cmd, transfer_, instances_, capacity_, data, Uint32(bytes));
}

void Walls::draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, SDL_GPUTextureSamplerBinding atlas) const {
    const auto count=prepared_ ? spans_.size() : columns_.size();
    detail::drawInstances(cmd, pass, pipeline_, instances_, viewport_, atlas, count, probes_);
}
}
