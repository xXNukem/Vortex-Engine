#include <vortex/gpu/surface_effects.h>

#include "../effects/stamp_masks.h"
#include "paint_shaders.h"
#include "lit_paint_shaders.h"
#include <vortex/gpu/walls.h>
#include <vortex/render/first_person/ray_lighting.h>
#include "shader_setup.h"

#include <SDL3/SDL_timer.h>
#include <vortex/gpu/copy_pass.h>
#include <vortex/gpu/diagnostics.h>
#include <vortex/render/first_person/decals/decal_projection.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace vortex::gpu {
namespace {
using decals::mask_detail::maskSize;
using decals::mask_detail::masks;

struct Instance {
    float box[4],origin[4],u[4],v[4],normal[4];
    Uint32 meta[4];
};
struct Pair { Uint32 x,y; };
struct Column {float z,top,bottom,pad;};
struct Frame {float screen[4],camera[4],projection[4],vertical[4],grid[4]{},extent[4]{};};
struct Chunk {Uint32 start,count;};
struct Range {Uint32 first,count;bool legacy;};

// Byte identity matters here, including the exact float representations
// that the shaders receive. A changed array is uploaded as a whole.
template<class T>
std::size_t changedBytes(const std::vector<T>& current, const std::vector<T>& previous) {
    static_assert(std::is_trivially_copyable_v<T>);
    const auto size = current.size() * sizeof(T);
    if (!size || current.size() != previous.size()) return size;
    return std::memcmp(current.data(), previous.data(), size) == 0 ? 0 : size;
}

std::size_t patchBytes(const std::vector<Chunk>& patches) {
    std::size_t bytes = 0;
    for (auto patch : patches) bytes += sizeof(Pair) * patch.count;
    return bytes;
}

SDL_GPUShader* makeShader(SDL_GPUDevice* device, bool fragment, bool lit) {
    SDL_GPUShaderCreateInfo info{};
    info.num_storage_buffers = fragment ? (lit ? 5 : 4) : 0;
    info.num_uniform_buffers = 1;
#ifdef __APPLE__
    if (lit) return detail::createShader(device, fragment, info, lit_paint_metal);
    return detail::createShader(device, fragment, info, paint_hlsl);
#else
    if (lit) return detail::createShader(device,fragment,info,lit_paint_vs_dxil,lit_paint_fs_dxil,
                                          lit_paint_vs_spv,lit_paint_fs_spv);
    return detail::createShader(device, fragment, info, paint_vs_dxil, paint_fs_dxil,
                                paint_vs_spv, paint_fs_spv);
#endif
}

// U, V and W are affine functions of integer screen x,y. The exact-side
// test uses 64-bit fixed coefficients only near a texel boundary.
struct TexelMap {Pair coefficients[9];};
TexelMap texelMap(const effects::Decal& d, decals::projection::Axes axes, const first_person::View& view,
                  unsigned n) {
    auto& p=view.projection;
    bool wall=d.surface==effects::Surface::Wall;
    double fx=wall?p.forwardX:std::cos(view.camera.angle);
    double fy=wall?p.forwardY:std::sin(view.camera.angle);
    double sideStep=wall?2*p.plane/p.width:1/view.planeAndSpriteFocal;
    double side0=(.5-p.width*.5)*sideStep;
    double rx=fx+fy*side0,ry=fy-fx*side0;
    double halfY=.5-p.height*.5;
    double sign=d.surface==effects::Surface::Ceiling?-1.:1.;
    double den[3]{0,sign,sign*halfY};
    double factor=(sign<0?view.wallHeight-p.eyeHeight:p.eyeHeight)*view.planeAndSpriteFocal;
    if(wall) {
        den[0]=-sideStep*(fy*d.normal.x-fx*d.normal.y);
        den[1]=0;den[2]=-(rx*d.normal.x+ry*d.normal.y);
        factor=(view.camera.x-d.point.x)*d.normal.x+(view.camera.y-d.point.y)*d.normal.y;
    }
    double v[9];
    auto axis=[&](int i,effects::Vec3 a,double extent) {
        double base=.5+((view.camera.x-d.point.x)*a.x+(view.camera.y-d.point.y)*a.y+
                              (p.eyeHeight-d.point.z)*a.z)/extent;
        v[i]=n*(base*den[0]+factor*sideStep*(fy*a.x-fx*a.y)/extent);
        v[i+1]=n*(base*den[1]-(wall?factor*a.z/(p.focal*extent):0));
        v[i+2]=n*(base*den[2]+factor*(rx*a.x+ry*a.y-(wall?halfY*a.z/p.focal:0))/extent);
    };
    axis(0,axes.u,d.width);axis(3,axes.v,d.height);
    std::copy_n(den,3,v+6);
    double maximum=1;
    for(int k=0;k<9;++k) maximum=std::max(maximum,std::abs(v[k])*(k%3==0?p.width:k%3==1?p.height:1)*(k>=6?n:1));
    int exp=0;std::frexp(maximum,&exp);
    TexelMap m;
    for(int k=0;k<9;++k) {
        Uint64 bits=Uint64(std::llround(std::ldexp(v[k],58-exp)));
        m.coefficients[k]={Uint32(bits),Uint32(bits>>32)};
    }
    return m;
}

struct Buffer {
    SDL_GPUBuffer* handle{};
    Uint32 capacity{};
    bool reserve(SDL_GPUDevice* gpu,SDL_GPUCopyPass* copy,Uint32 size,SDL_GPUBufferUsageFlags usage,bool preserve) {
        if(size<=capacity) return true;
        Uint32 next=std::max(size,capacity<=UINT32_MAX/2?2*capacity:capacity);
        // Leave room for adjacent newly stamped tiles on the first deposition
        // after a level load, without copying the entire resident bank.
        if(preserve && size<=(1u<<30)) {
            const Uint32 needed = size + std::min<Uint32>(size / 16, 256u * 1024);
            next=8192;
            while(next<needed) next*=2;
        }
        SDL_GPUBufferCreateInfo info{usage, next, 0};
        auto* b=SDL_CreateGPUBuffer(gpu,&info);
        if(!b) return false;
        if(handle) {
            if(preserve) {
                SDL_GPUBufferLocation src{handle,0},dst{b,0};
                SDL_CopyGPUBufferToBuffer(copy,&src,&dst,capacity,false);
            }
            SDL_ReleaseGPUBuffer(gpu,handle);
        }
        handle=b;capacity=next;
        return true;
    }
    void release(SDL_GPUDevice* gpu) {
        if(handle) SDL_ReleaseGPUBuffer(gpu,handle);
        *this={};
    }
};
}

struct SurfaceEffects::State {
    SDL_GPUDevice* gpu;
    SDL_GPUGraphicsPipeline* pipeline[4]{};
    Buffer ink,palette,vertices,columns,maps;
    std::vector<TexelMap> mapData,lastMaps;
    SDL_GPUTransferBuffer* transfer{};
    Uint32 transferSize{};
    struct Tile {std::shared_ptr<effects::StainLayer> layer; Uint32 base; Uint64 revision;};
    std::unordered_map<const effects::StainLayer*,Tile> slots;
    std::unordered_map<unsigned,Uint32> individual;
    std::vector<Pair> samples,colors;
    std::vector<Chunk> changes;
    std::vector<Instance> instances,lastInstances;
    std::vector<Range> batches;
    std::vector<Column> depths,lastDepths;
    Frame frame{};
    SurfaceEffectStats statistics{};
    std::vector<Chunk> paletteChanges;
    std::vector<Uint32> visibleIndices;
    struct Geometry {
        effects::Vec3 point,normal;
        double width,height,rotation;
        const effects::StainLayer* layer;
        Uint32 material,variation,shape,surface,visible;
        int left,top,right,bottom;
        bool operator==(const Geometry& o) const {
            return point.x==o.point.x && point.y==o.point.y && point.z==o.point.z &&
                normal.x==o.normal.x && normal.y==o.normal.y && normal.z==o.normal.z &&
                width==o.width && height==o.height && rotation==o.rotation && layer==o.layer &&
                material==o.material && variation==o.variation && shape==o.shape && surface==o.surface &&
                visible==o.visible && left==o.left && top==o.top && right==o.right && bottom==o.bottom;
        }
    };
    static Geometry geometry(const effects::Decal& d) {
        auto* l=d.stain.get();
        return {d.point,d.normal,d.width,d.height,d.rotation,l,d.material,d.variation,Uint32(d.shape),
            Uint32(d.surface),d.visible,l?l->left:0,l?l->top:0,l?l->right:0,l?l->bottom:0};
    }
    std::vector<Geometry> geometryCache;
    std::array<double,13> viewKey{};
    std::vector<double> depthCache;
    bool cached{};

    void changed(Uint32 start,Uint32 count) {
        if(!changes.empty() && changes.back().start+changes.back().count==start) changes.back().count+=count;
        else changes.push_back({start,count});
    }
    Uint32 source(const effects::Decal& mark) {
        if(!mark.stain) {
            const auto key = decals::mask_detail::maskIndex(mark.variation, static_cast<unsigned>(mark.shape));
            auto it=individual.find(key);
            if(it!=individual.end()) return it->second;
            Uint64 start=SDL_GetTicksNS();
            auto base=Uint32(samples.size());
            for(auto p:masks()[key]) samples.push_back({0,Uint32(p.coverage)|(Uint32(p.contrast)<<8)});
            changed(base,maskSize*maskSize);
            individual.emplace(key,base);
            statistics.paintUpdateNS+=SDL_GetTicksNS()-start;
            return base;
        }
        auto [it,fresh]=slots.try_emplace(mark.stain.get(),Tile{mark.stain,Uint32(samples.size()),0});
        auto& t=it->second;
        if(!fresh && t.revision==mark.stain->revision) return t.base;
        Uint64 start=SDL_GetTicksNS();
        const auto& src=mark.stain->texels;
        if(fresh) samples.resize(samples.size()+src.size());
        for(Uint32 i=0;i<src.size();++i) {
            Pair value{src[i].material,Uint32(src[i].coverage)|(Uint32(src[i].shade)<<8)};
            auto& prev=samples[t.base+i];
            if(fresh || prev.x!=value.x || prev.y!=value.y) {
                prev=value;changed(t.base+i,1);
            }
        }
        statistics.paintUpdateNS+=SDL_GetTicksNS()-start;
        t.revision=mark.stain->revision;
        return t.base;
    }
    void releaseBuffers() {
        for (auto* buffer : {&ink, &palette, &vertices, &columns, &maps}) buffer->release(gpu);
        if (transfer) SDL_ReleaseGPUTransferBuffer(gpu, transfer);
        transfer = nullptr;
        transferSize = 0;
    }

    ~State() {
        for (auto* p : pipeline)
            if (p) SDL_ReleaseGPUGraphicsPipeline(gpu, p);
        releaseBuffers();
    }
};
SurfaceEffects::SurfaceEffects(SDL_GPUDevice* gpu):state_(std::make_unique<State>()) {state_->gpu=gpu;}
SurfaceEffects::~SurfaceEffects()=default;
void SurfaceEffects::clear() {
    auto& s=*state_;
    s.cached = false;
    s.colors.clear();
    s.paletteChanges.clear();
    s.geometryCache.clear();
    s.visibleIndices.clear();
    s.slots.clear();
    s.individual.clear();
    std::vector<Pair>().swap(s.samples);
    s.changes.clear();
    s.lastInstances.clear();
    s.lastDepths.clear();
    s.lastMaps.clear();
    s.instances.clear();
    s.batches.clear();
    s.releaseBuffers();
    s.statistics = {};
}
bool SurfaceEffects::initialize(SDL_GPUTextureFormat format) {
    return initializePipelines(format,false);
}

bool SurfaceEffects::initializePipelines(SDL_GPUTextureFormat format, bool lit) {
    auto& s=*state_;
    auto* pair=s.pipeline+(lit?2:0);
    if(pair[0]) return SDL_SetError("Surface effects already initialized");
    auto* vs=makeShader(s.gpu,false,lit);
    if(!vs) return false;
    auto* fs=makeShader(s.gpu,true,lit);
    if(fs) {
        SDL_GPUVertexBufferDescription buf{0,sizeof(Instance),SDL_GPU_VERTEXINPUTRATE_INSTANCE,0};
        SDL_GPUVertexAttribute attrs[6]{};
        for(unsigned i=0;i<6;++i) attrs[i]={i,0,i==5?SDL_GPU_VERTEXELEMENTFORMAT_UINT4:SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,i*16};
        SDL_GPUColorTargetDescription color{};
        color.format=format;
        auto& blend=color.blend_state;
        blend.enable_blend=true;
        blend.dst_color_blendfactor=SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        blend.src_alpha_blendfactor=SDL_GPU_BLENDFACTOR_ZERO;
        blend.dst_alpha_blendfactor=SDL_GPU_BLENDFACTOR_ONE;
        blend.alpha_blend_op=blend.color_blend_op=SDL_GPU_BLENDOP_ADD;
        SDL_GPUGraphicsPipelineCreateInfo p{};
        p.vertex_shader=vs;p.fragment_shader=fs;
        p.vertex_input_state={&buf,1,attrs,6};
        p.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
        p.target_info = detail::colorTarget(&color, true);
        for(int i=0;i<2;++i) {
            blend.src_color_blendfactor=i?SDL_GPU_BLENDFACTOR_SRC_ALPHA:SDL_GPU_BLENDFACTOR_ONE;
            pair[i]=SDL_CreateGPUGraphicsPipeline(s.gpu,&p);
            if(!pair[i]) break;
        }
        SDL_ReleaseGPUShader(s.gpu,fs);
    }
    SDL_ReleaseGPUShader(s.gpu,vs);
    if(pair[1]) { (void)masks(); return true; }
    if(pair[0]) SDL_ReleaseGPUGraphicsPipeline(s.gpu,pair[0]);
    pair[0]=nullptr;return false;
}

bool SurfaceEffects::prepare(const first_person::View& view,const std::vector<effects::Decal>& marks,
        const std::vector<decals::Material>& materials,const std::vector<double>& depth) {
    auto& s=*state_;
    auto& p=view.projection;
    s.statistics={};
    if(!s.pipeline[1] || depth.size()!=size_t(p.width)) return SDL_SetError("Invalid surface effects view");
    // A paint publication grows by appending tiles. A shorter or replaced
    // publication starts a new lifetime, even without an intervening empty frame.
    if(!s.slots.empty()) {
        if(marks.size()<s.geometryCache.size()) clear();
        else if(marks.size()!=s.geometryCache.size() || !s.cached) {
            for(size_t i=0;i<s.geometryCache.size();++i)
                if(s.geometryCache[i].layer!=marks[i].stain.get()) { clear(); break; }
        }
    }
    if(marks.empty() || materials.empty()) {s.instances.clear();s.batches.clear();s.cached=false;return true;}
    auto pack=[](Rgb c){return Uint32(c.r)|(Uint32(c.g)<<8)|(Uint32(c.b)<<16);};
    bool resized=materials.size()!=s.colors.size();
    if(resized) {s.paletteChanges.clear();s.colors.resize(materials.size());s.paletteChanges.push_back({0,Uint32(materials.size())});}
    for(size_t i=0;i<materials.size();++i) {
        Pair pair{pack(materials[i].primary)|(Uint32(materials[i].opacity)<<24),pack(materials[i].secondary)};
        if(s.colors[i].x!=pair.x || s.colors[i].y!=pair.y) {s.colors[i]=pair;
            if(!resized) s.paletteChanges.push_back({Uint32(i),1});}
    }
    std::array<double,13> key{double(p.width),double(p.height),view.camera.x,view.camera.y,view.camera.angle,
        p.forwardX,p.forwardY,p.plane,p.focal,p.eyeHeight,view.wallHeight,view.planeAndSpriteFocal,double(materials.size())};
    bool reuse=s.cached && key==s.viewKey && marks.size()==s.geometryCache.size();
    if(marks.size()==s.geometryCache.size() && s.cached) {
        for(size_t i=0;i<marks.size();++i) {
            if(s.geometryCache[i].layer!=marks[i].stain.get()) {
                clear();
                return prepare(view,marks,materials,depth);
            }
            if(reuse && !(State::geometry(marks[i])==s.geometryCache[i])) reuse=false;
        }
    }
    if(reuse) {
        for(auto index:s.visibleIndices) if(marks[index].stain) s.source(marks[index]);
        s.statistics.visible=s.instances.size();
        if(s.depthCache==depth) {
            if (!view.radiance && !s.instances.empty()) s.depths.resize(depth.size());
            return true;
        }
    } else {
        s.instances.clear();s.mapData.clear();s.batches.clear();s.visibleIndices.clear();
        s.cached = false;
        s.geometryCache.resize(marks.size());
        s.viewKey = key;
        for(size_t index=0;index<marks.size();++index) {
            const auto& d=marks[index];
            s.geometryCache[index]=State::geometry(d);
            const auto surface=decals::projection::projectSurface(d,view,materials.size());
            if (!surface) continue;
            const auto& a=surface->basis;
            const auto& box=surface->box;
            if (s.samples.size() > UINT32_MAX / sizeof(Pair) - maskSize * maskSize)
                return SDL_SetError("Paint storage exhausted");
            Uint32 base=s.source(d);
            const unsigned resolution = d.stain ? effects::StainLayer::resolution : maskSize;
            double plane=(d.point.x-view.camera.x)*d.normal.x+(d.point.y-view.camera.y)*d.normal.y;
            Instance inst{{float(box.x0),float(box.y0),float(box.x1),float(box.y1)},
                {float(d.point.x-view.camera.x),float(d.point.y-view.camera.y),float(d.point.z),float(s.instances.size())},
                {float(a.u.x/d.width),float(a.u.y/d.width),float(a.u.z/d.width),0},
                {float(a.v.x/d.height),float(a.v.y/d.height),float(a.v.z/d.height),0},
                {float(d.normal.x),float(d.normal.y),0,float(plane)},
                {base,Uint32(d.surface),resolution,d.material}};
            if(s.batches.empty() || s.batches.back().legacy!=!d.stain)
                s.batches.push_back({Uint32(s.instances.size()),0,!d.stain});
            s.mapData.push_back(texelMap(d, a, view, resolution));
            s.visibleIndices.push_back(Uint32(index));
            ++s.batches.back().count;s.instances.push_back(inst);
        }
        s.cached = true;
    }
    s.depthCache=depth;
    if(s.instances.empty()) return true;
    s.frame={{float(p.width),float(p.height),float(materials.size()),0},
        {float(view.camera.x),float(view.camera.y),float(p.forwardX),float(p.forwardY)},
        {float(p.plane),float(p.focal),float(view.planeAndSpriteFocal),0},
        {float(p.eyeHeight),float(view.wallHeight),float(std::cos(view.camera.angle)),float(std::sin(view.camera.angle))}};
    s.depths.resize(p.width);
    for(int x=0;x<p.width;++x) {
        if (!std::isfinite(depth[x])) {
            s.depths[x] = {INFINITY, 0, 0, 0};
            continue;
        }
        auto rect=projectWall(p.height,p.focal,p.eyeHeight,view.wallHeight,depth[x]);
        s.depths[x] = {float(depth[x]), float(wall_detail::coverageEdge(rect.unclippedTop, p.height)),
                       float(wall_detail::coverageEdge(rect.unclippedBottom, p.height)), 0};
    }
    s.statistics.visible=s.instances.size();
    return true;
}

// Reuse the winning wall sample. RGB changes leave columns and ink resident.
bool SurfaceEffects::lightReceivers(const first_person::View& view, const Walls& walls, SDL_GPUTextureFormat format) {
    auto& s=*state_;
    if (s.instances.empty()) return true;
    if (!s.pipeline[3] && !initializePipelines(format,true)) return false;
    const auto g=view.radiance->grid();
    s.frame.grid[0]=float(view.camera.x-g.origin.x);
    s.frame.grid[1]=float(view.camera.y-g.origin.y);
    s.frame.grid[2]=float(1/g.pitch);
    s.frame.grid[3]=view.radiance->exposure()?1.f:0.f;
    s.frame.extent[0]=float(g.width);
    s.frame.extent[1]=float(g.height);
    // A cached view can already contain the receiver row from the last draw.
    // Its offset is the number of depth columns, independent of stored rows.
    const auto width=s.depthCache.size();
    s.depths.resize(2*width);
    for (const auto& c:walls.litColumns_)
        s.depths[width+std::size_t(c.base.x)]={c.face,c.u,c.base.top,std::abs(c.inverseHeight)};
    return true;
}

bool SurfaceEffects::upload(SDL_GPUCommandBuffer* cmd) {
    auto& s=*state_;
    if(s.instances.empty()) return true;
    const auto dirty = patchBytes(s.changes);
    const auto pal = patchBytes(s.paletteChanges);
    const auto verts = changedBytes(s.instances, s.lastInstances);
    const auto cols = changedBytes(s.depths, s.lastDepths);
    const auto maps = changedBytes(s.mapData, s.lastMaps);
    const auto frameBytes = verts + cols + maps;
    const auto total = dirty + pal + frameBytes;
    // stats() reports the live device capacities, including any growth below.
    s.statistics.tileBytes = dirty;
    s.statistics.paletteBytes = pal;
    s.statistics.frameBytes = frameBytes;
    if(!total) return true;
    traceOperation("upload paint buffers",s.gpu);
    if(total>UINT32_MAX) return SDL_SetError("Effect upload too large");
    if(total>s.transferSize) {
        SDL_GPUTransferBufferCreateInfo ci{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, Uint32(total), 0};
        auto* next=SDL_CreateGPUTransferBuffer(s.gpu,&ci);
        if(!next) return false;
        if(s.transfer) SDL_ReleaseGPUTransferBuffer(s.gpu,s.transfer);
        s.transfer=next;s.transferSize=ci.size;
    }
    auto* data=static_cast<Uint8*>(SDL_MapGPUTransferBuffer(s.gpu,s.transfer,true));
    if(!data) return false;
    size_t offset=0;
    auto append=[&](const void* src,size_t size){std::memcpy(data+offset,src,size);offset+=size;};
    for(auto c:s.changes) append(s.samples.data()+c.start,sizeof(Pair)*c.count);
    for(auto c:s.paletteChanges) append(s.colors.data()+c.start,sizeof(Pair)*c.count);
    append(s.instances.data(),verts);append(s.depths.data(),cols);append(s.mapData.data(),maps);
    SDL_UnmapGPUTransferBuffer(s.gpu,s.transfer);
    bool ok=false;
    if (!vortex::gpu::recordCopyPass(cmd, [&](SDL_GPUCopyPass* copy) {
        auto storage=SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
        ok=s.ink.reserve(s.gpu,copy,Uint32(s.samples.size()*sizeof(Pair)),storage,true) &&
            s.palette.reserve(s.gpu,copy,Uint32(s.colors.size()*sizeof(Pair)),storage,false) &&
            s.vertices.reserve(s.gpu,copy,Uint32(verts),SDL_GPU_BUFFERUSAGE_VERTEX,false) &&
            s.columns.reserve(s.gpu,copy,Uint32(cols),storage,false) &&
            s.maps.reserve(s.gpu,copy,Uint32(maps),storage,false);
        if(ok) {
            Uint32 off=0;
            auto send=[&](Buffer& b,Uint32 dst,Uint32 bytes,bool cycle){
                SDL_GPUTransferBufferLocation src{s.transfer,off};
                SDL_GPUBufferRegion region{b.handle,dst,bytes};
                SDL_UploadToGPUBuffer(copy,&src,&region,cycle);
                off+=bytes;
            };
            for(auto c:s.changes) send(s.ink,c.start*sizeof(Pair),c.count*sizeof(Pair),false);
            for(auto c:s.paletteChanges) send(s.palette,c.start*sizeof(Pair),c.count*sizeof(Pair),false);
            if(verts) {send(s.vertices,0,Uint32(verts),true);s.lastInstances=s.instances;}
            if(cols) {send(s.columns,0,Uint32(cols),true);s.lastDepths=s.depths;}
            if(maps) {send(s.maps,0,Uint32(maps),true);s.lastMaps=s.mapData;}
            s.paletteChanges.clear();s.changes.clear();
        }
    })) return false;
    return ok;
}
void SurfaceEffects::draw(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass) const {
    record(cmd,pass,nullptr);
}
void SurfaceEffects::record(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass,SDL_GPUBuffer* probes) const {
    auto& s=*state_;
    if(s.instances.empty()) return;
    const Uint32 bytes=probes?sizeof(Frame):offsetof(Frame,grid);
    SDL_PushGPUVertexUniformData(cmd,0,&s.frame,bytes);
    SDL_PushGPUFragmentUniformData(cmd,0,&s.frame,bytes);
    SDL_GPUBuffer* stores[]{s.ink.handle,s.palette.handle,s.columns.handle,s.maps.handle,probes};
    SDL_BindGPUFragmentStorageBuffers(pass,0,stores,probes?5:4);
    traceOperation("record paint batches",s.gpu);
    for(auto r:s.batches) {
        SDL_BindGPUGraphicsPipeline(pass,s.pipeline[(probes?2:0)+r.legacy]);
        SDL_GPUBufferBinding bind{s.vertices.handle,Uint32(r.first*sizeof(Instance))};
        SDL_BindGPUVertexBuffers(pass,0,&bind,1);
        SDL_DrawGPUPrimitives(pass,4,r.count,0,0);
    }
}
SurfaceEffectStats SurfaceEffects::stats() const {
    const auto& s=*state_;
    auto result=s.statistics;
    result.residentTiles=s.slots.size();
    result.atlasBytes=s.samples.size()*sizeof(Pair);
    result.deviceBytes=size_t(s.ink.capacity)+s.palette.capacity+s.vertices.capacity+
                       s.columns.capacity+s.maps.capacity+s.transferSize;
    return result;
}
}
