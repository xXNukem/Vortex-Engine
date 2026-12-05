#include "vortex/gpu/surface_effects.h"
#include "paint_shaders.h"
#include "vortex/gpu/diagnostics.h"
#include "../render/first_person/decals/decal_masks.h"
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace vortex::gpu {
namespace {
using namespace vortex::decals::mask_detail;
constexpr double nearClip = 1.0;

#include "paint_geometry.inc"

struct Instance {
    float box[4],origin[4],u[4],v[4],normal[4];
    Uint32 meta[4];
};
struct Pair { Uint32 x,y; };
struct Column {float z,top,bottom,pad;};
struct Frame {float screen[4],camera[4],projection[4],vertical[4];};
struct Chunk {Uint32 start,count;};
struct Range {Uint32 first,count;bool legacy;};

SDL_GPUShader* makeShader(SDL_GPUDevice* gpu,bool fragment) {
    SDL_GPUShaderCreateInfo info{};
    info.entrypoint=fragment?"fs":"vs";
    info.stage=fragment?SDL_GPU_SHADERSTAGE_FRAGMENT:SDL_GPU_SHADERSTAGE_VERTEX;
    info.num_storage_buffers=fragment?4:0;
    info.num_uniform_buffers=1;
    auto bytes=[&](const auto& blob){info.code=blob;info.code_size=sizeof(blob)-1;};
#ifdef __APPLE__
    info.format=SDL_GPU_SHADERFORMAT_MSL;
    bytes(paint_hlsl);
#else
    if(SDL_GetGPUShaderFormats(gpu)&SDL_GPU_SHADERFORMAT_DXIL) {
        info.format=SDL_GPU_SHADERFORMAT_DXIL;
        if(fragment) bytes(paint_fs_dxil); else bytes(paint_vs_dxil);
    } else {
        info.format=SDL_GPU_SHADERFORMAT_SPIRV;
        if(fragment) bytes(paint_fs_spv); else bytes(paint_vs_spv);
    }
#endif
    return SDL_CreateGPUShader(gpu,&info);
}

// U, V and W are affine functions of integer screen x,y. The exact-side
// test uses 64-bit fixed coefficients only near a texel boundary.
struct TexelMap {Pair coefficients[9];};
TexelMap texelMap(const effects::Decal& d,Axes axes,const first_person::View& view,unsigned n) {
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
            Uint32 needed=size+std::min(size/16,256u*1024);
            next=8192;
            while(next<needed) next*=2;
        }
        SDL_GPUBufferCreateInfo info{usage,next};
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
    SDL_GPUGraphicsPipeline* pipeline[2]{};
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
            unsigned key=(mark.variation%maskVariations)*maskShapes+
                std::min(unsigned(mark.shape),maskShapes-1);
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
    ~State() {
        for(auto* p:pipeline) if(p) SDL_ReleaseGPUGraphicsPipeline(gpu,p);
        for(Buffer* b:{&ink,&palette,&vertices,&columns,&maps}) b->release(gpu);
        if(transfer) SDL_ReleaseGPUTransferBuffer(gpu,transfer);
    }
};
SurfaceEffects::SurfaceEffects(SDL_GPUDevice* gpu):state_(std::make_unique<State>()) {state_->gpu=gpu;}
SurfaceEffects::~SurfaceEffects()=default;
void SurfaceEffects::clear() {
    auto& s=*state_;
    s.cached=false;s.colors.clear();s.paletteChanges.clear();s.slots.clear();s.individual.clear();std::vector<Pair>().swap(s.samples);s.changes.clear();
    s.lastInstances.clear();s.lastDepths.clear();s.lastMaps.clear();s.instances.clear();s.batches.clear();for(Buffer* b:{&s.ink,&s.palette,&s.vertices,&s.columns,&s.maps}) b->release(s.gpu);
    if(s.transfer) SDL_ReleaseGPUTransferBuffer(s.gpu,s.transfer);
    s.transfer=nullptr;s.transferSize=0;s.statistics={};
}
bool SurfaceEffects::initialize(SDL_GPUTextureFormat format) {
    auto& s=*state_;
    if(s.pipeline[0]) return SDL_SetError("Surface effects already initialized");
    auto* vs=makeShader(s.gpu,false);
    if(!vs) return false;
    auto* fs=makeShader(s.gpu,true);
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
        p.target_info={&color,1,SDL_GPU_TEXTUREFORMAT_D32_FLOAT,true};
        for(int i=0;i<2;++i) {
            blend.src_color_blendfactor=i?SDL_GPU_BLENDFACTOR_SRC_ALPHA:SDL_GPU_BLENDFACTOR_ONE;
            s.pipeline[i]=SDL_CreateGPUGraphicsPipeline(s.gpu,&p);
            if(!s.pipeline[i]) break;
        }
        SDL_ReleaseGPUShader(s.gpu,fs);
    }
    SDL_ReleaseGPUShader(s.gpu,vs);
    if(s.pipeline[1]) { (void)masks(); return true; }
    if(s.pipeline[0]) SDL_ReleaseGPUGraphicsPipeline(s.gpu,s.pipeline[0]);
    s.pipeline[0]=nullptr;return false;
}

bool SurfaceEffects::prepare(const first_person::View& view,const std::vector<effects::Decal>& marks,
        const std::vector<decals::Material>& materials,const std::vector<double>& depth) {
    auto& s=*state_;
    auto& p=view.projection;
    s.statistics={};
    if(!s.pipeline[1] || depth.size()!=size_t(p.width)) return SDL_SetError("Invalid surface effects view");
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
    if(reuse) for(size_t i=0;i<marks.size();++i) if(!(State::geometry(marks[i])==s.geometryCache[i])) {reuse=false;break;}
    if(reuse) {
        for(auto index:s.visibleIndices) if(marks[index].stain) s.source(marks[index]);
        s.statistics.visible=s.instances.size();
        if(s.depthCache==depth) return true;
    } else {
        s.instances.clear();s.mapData.clear();s.batches.clear();s.visibleIndices.clear();
        s.geometryCache.resize(marks.size());s.cached=true;s.viewKey=key;
        for(size_t index=0;index<marks.size();++index) {
            const auto& d=marks[index];
            s.geometryCache[index]=State::geometry(d);
            if(!d.visible || d.material>=materials.size() || !finite(d.point) || !finite(d.normal) ||
               !finite(d.rotation) || !(d.width>0 && d.width<=1e6 && d.height>0 && d.height<=1e6)) continue;
            double forward=(d.point.x-view.camera.x)*p.forwardX+(d.point.y-view.camera.y)*p.forwardY;
            if(forward+(d.width+d.height)*.5<nearClip) continue;
            bool wall=d.surface==effects::Surface::Wall;
            if(wall) {
                if(std::abs(d.normal.z)>.1 || std::hypot(d.normal.x,d.normal.y)<.8 ||
                    (view.camera.x-d.point.x)*d.normal.x+(view.camera.y-d.point.y)*d.normal.y<=0) continue;
            } else if(d.surface==effects::Surface::Floor) {if(std::abs(d.point.z)>1) continue;}
            else if(d.surface==effects::Surface::Ceiling) {if(std::abs(d.point.z-view.wallHeight)>1) continue;}
            else continue;
            Axes a=axes(d);
            auto box=bounds(d,a,view);
            if(!box) continue;
            if(s.samples.size()>UINT32_MAX/sizeof(Pair)-4096) return SDL_SetError("Paint storage exhausted");
            Uint32 base=s.source(d);
            double plane=(d.point.x-view.camera.x)*d.normal.x+(d.point.y-view.camera.y)*d.normal.y;
            Instance inst{{float(box->x0),float(box->y0),float(box->x1),float(box->y1)},
                {float(d.point.x-view.camera.x),float(d.point.y-view.camera.y),float(d.point.z),float(s.instances.size())},
                {float(a.u.x/d.width),float(a.u.y/d.width),float(a.u.z/d.width),0},
                {float(a.v.x/d.height),float(a.v.y/d.height),float(a.v.z/d.height),0},
                {float(d.normal.x),float(d.normal.y),0,float(plane)},
                {base,Uint32(d.surface),d.stain?32u:64u,d.material}};
            if(s.batches.empty() || s.batches.back().legacy!=!d.stain)
                s.batches.push_back({Uint32(s.instances.size()),0,!d.stain});
            s.mapData.push_back(texelMap(d,a,view,d.stain?32:64));
            s.visibleIndices.push_back(Uint32(index));
            ++s.batches.back().count;s.instances.push_back(inst);
        }
    }
    s.depthCache=depth;
    if(s.instances.empty()) return true;
    s.frame={{float(p.width),float(p.height),float(materials.size()),0},
        {float(view.camera.x),float(view.camera.y),float(p.forwardX),float(p.forwardY)},
        {float(p.plane),float(p.focal),float(view.planeAndSpriteFocal),0},
        {float(p.eyeHeight),float(view.wallHeight),float(std::cos(view.camera.angle)),float(std::sin(view.camera.angle))}};
    s.depths.resize(p.width);
    for(int x=0;x<p.width;++x) {
        if(!finite(depth[x])) {s.depths[x]={INFINITY,0,0,0};continue;}
        auto rect=projectWall(p.height,p.focal,p.eyeHeight,view.wallHeight,depth[x]);
        auto edge=[&](double v){return float(std::ceil(std::clamp(v,0.,double(p.height))-.5));};
        s.depths[x]={float(depth[x]),edge(rect.unclippedTop),edge(rect.unclippedBottom),0};
    }
    s.statistics.visible=s.instances.size();
    return true;
}

bool SurfaceEffects::upload(SDL_GPUCommandBuffer* cmd) {
    auto& s=*state_;
    if(s.instances.empty()) return true;
    size_t dirty=0;
    for(auto c:s.changes) dirty+=sizeof(Pair)*c.count;
    size_t pal=0;
    for(auto c:s.paletteChanges) pal+=sizeof(Pair)*c.count;
    size_t verts=s.instances.size()*sizeof(Instance),cols=s.depths.size()*sizeof(Column);
    if(s.instances.size()==s.lastInstances.size() && !std::memcmp(s.instances.data(),s.lastInstances.data(),verts)) verts=0;
    if(s.depths.size()==s.lastDepths.size() && !std::memcmp(s.depths.data(),s.lastDepths.data(),cols)) cols=0;
    size_t maps=s.mapData.size()*sizeof(TexelMap);
    if(s.mapData.size()==s.lastMaps.size() && !std::memcmp(s.mapData.data(),s.lastMaps.data(),maps)) maps=0;
    size_t total=dirty+pal+verts+cols+maps;
    auto memory=[&]{return size_t(s.ink.capacity)+s.palette.capacity+s.vertices.capacity+s.columns.capacity+s.maps.capacity+s.transferSize;};
    s.statistics={s.instances.size(),dirty,pal,verts+cols+maps,memory(),s.statistics.paintUpdateNS};
    if(!total) return true;
    traceOperation("upload paint buffers",s.gpu);
    if(total>UINT32_MAX) return SDL_SetError("Effect upload too large");
    if(total>s.transferSize) {
        SDL_GPUTransferBufferCreateInfo ci{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,Uint32(total)};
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
    auto* copy=SDL_BeginGPUCopyPass(cmd);
    auto storage=SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    bool ok=s.ink.reserve(s.gpu,copy,Uint32(s.samples.size()*sizeof(Pair)),storage,true) &&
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
        s.statistics={s.instances.size(),dirty,pal,verts+cols+maps,
            size_t(s.ink.capacity)+s.palette.capacity+s.vertices.capacity+s.columns.capacity+s.maps.capacity+s.transferSize,s.statistics.paintUpdateNS};
    }
    SDL_EndGPUCopyPass(copy);return ok;
}
void SurfaceEffects::draw(SDL_GPUCommandBuffer* cmd,SDL_GPURenderPass* pass) const {
    auto& s=*state_;
    if(s.instances.empty()) return;
    SDL_PushGPUVertexUniformData(cmd,0,&s.frame,sizeof(s.frame));
    SDL_PushGPUFragmentUniformData(cmd,0,&s.frame,sizeof(s.frame));
    SDL_GPUBuffer* stores[]{s.ink.handle,s.palette.handle,s.columns.handle,s.maps.handle};
    SDL_BindGPUFragmentStorageBuffers(pass,0,stores,4);
    traceOperation("record paint batches",s.gpu);
    for(auto r:s.batches) {
        SDL_BindGPUGraphicsPipeline(pass,s.pipeline[r.legacy]);
        SDL_GPUBufferBinding bind{s.vertices.handle,Uint32(r.first*sizeof(Instance))};
        SDL_BindGPUVertexBuffers(pass,0,&bind,1);
        SDL_DrawGPUPrimitives(pass,4,r.count,0,0);
    }
}
SurfaceEffectStats SurfaceEffects::stats() const {
    const auto& s=*state_;
    auto result=s.statistics;
    result.deviceBytes=size_t(s.ink.capacity)+s.palette.capacity+s.vertices.capacity+
                       s.columns.capacity+s.maps.capacity+s.transferSize;
    return result;
}
}
