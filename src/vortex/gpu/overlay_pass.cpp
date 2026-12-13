#include <vortex/gpu/overlay_pass.h>
#include <vortex/gpu/copy_pass.h>
#include <vortex/gpu/render_pass.h>
#include "submit_commands.h"
#include "overlay_shaders.h"
#include <algorithm>
#include <cstring>

namespace vortex::gpu {
namespace {
constexpr auto format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
SDL_GPUShader* shader(SDL_GPUDevice* device,bool fragment) {
    SDL_GPUShaderCreateInfo info{};
    info.entrypoint=fragment?"fs":"vs";
    info.stage=fragment?SDL_GPU_SHADERSTAGE_FRAGMENT:SDL_GPU_SHADERSTAGE_VERTEX;
    info.num_samplers=info.num_uniform_buffers=fragment;
    info.num_storage_buffers=fragment?2:0;
    auto bytes=[&](auto& data){info.code=data;info.code_size=sizeof(data)-1;};
#ifdef __APPLE__
    info.format=SDL_GPU_SHADERFORMAT_MSL;
    bytes(overlay_hlsl);
#else
    if(SDL_GetGPUShaderFormats(device)&SDL_GPU_SHADERFORMAT_DXIL) {
        info.format=SDL_GPU_SHADERFORMAT_DXIL;
        if(fragment) bytes(overlay_fs_dxil); else bytes(overlay_vs_dxil);
    } else {
        info.format=SDL_GPU_SHADERFORMAT_SPIRV;
        if(fragment) bytes(overlay_fs_spv); else bytes(overlay_vs_spv);
    }
#endif
    return SDL_CreateGPUShader(device,&info);
}
struct Storage {
    SDL_GPUDevice* device;
    SDL_GPUBuffer* gpu{};
    SDL_GPUTransferBuffer* transfer{};
    Uint32 capacity{};
    ~Storage() {
        if (gpu) SDL_ReleaseGPUBuffer(device,gpu);
        if (transfer) SDL_ReleaseGPUTransferBuffer(device,transfer);
    }
    bool reserve(Uint32 bytes) {
        if (bytes<=capacity) return true;
        SDL_GPUBufferCreateInfo info{};
        info.usage=SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
        info.size=bytes;
        auto* next=SDL_CreateGPUBuffer(device,&info);
        if (!next) return false;
        SDL_GPUTransferBufferCreateInfo ti{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,bytes};
        auto* staging=SDL_CreateGPUTransferBuffer(device,&ti);
        if (!staging) { SDL_ReleaseGPUBuffer(device,next); return false; }
        if (gpu) SDL_ReleaseGPUBuffer(device,gpu);
        if (transfer) SDL_ReleaseGPUTransferBuffer(device,transfer);
        gpu=next; transfer=staging; capacity=bytes;
        return true;
    }
    bool stage(const void* data,Uint32 start,Uint32 size) {
        auto* mapped=static_cast<Uint8*>(SDL_MapGPUTransferBuffer(device,transfer,true));
        if (!mapped) return false;
        std::memcpy(mapped+start,data,size);
        SDL_UnmapGPUTransferBuffer(device,transfer);
        return true;
    }
    void upload(SDL_GPUCopyPass* pass,Uint32 start,Uint32 size) {
        SDL_GPUTransferBufferLocation src{transfer,start};
        SDL_GPUBufferRegion dst{gpu,start,size};
        SDL_UploadToGPUBuffer(pass,&src,&dst,size==capacity);
    }
};
}
struct OverlayPass::State {
    explicit State(SDL_GPUDevice* d):device(d),coords{d},ui{d} {}
    SDL_GPUDevice* device;
    Storage coords,ui;
    SDL_GPUTexture* output{};
    int outputWidth{},outputHeight{};
    std::vector<int> zeroMargins;
    SDL_GPUGraphicsPipeline* compose{};
    SDL_GPUSampler* sampler{};
    OverlayCoordinates mapping;
    OverlayLayout layout{};
    std::vector<int> margins;
    std::vector<std::array<int,4>> table;
    std::vector<Uint32> data,resident;
    bool layoutUploaded{};
    ~State() {
        if (output) SDL_ReleaseGPUTexture(device,output);
        if (compose) SDL_ReleaseGPUGraphicsPipeline(device,compose);
        if (sampler) SDL_ReleaseGPUSampler(device,sampler);
    }
    bool prepareLayout(const OverlayLayout& l,const std::vector<int>& edges) {
        if (l==layout && edges==margins && layoutUploaded) return true;
        const int rows=l.rows();
        const auto count=std::size_t(l.width)+rows+std::max(l.logicalWidth,l.viewRows);
        if (count>UINT32_MAX/sizeof(table[0])) return SDL_SetError("Overlay coordinates exceed capacity");
        table.assign(count,{});
        if (!mapping.prepare(l)) return SDL_SetError("Invalid overlay coordinates");
        for (int x=0;x<l.width;++x) table[x]={-1,-1,-1,mapping.panelColumn(x)};
        const auto origin=std::size_t(l.width)+rows;
        for (int x=0;x<l.logicalWidth;++x) {
            const auto& column=mapping.column(x);
            for (int k=0;k<3;++k) {
                const auto range=column.placement[k];
                for (int j=range.first;j<range.past;++j) table[j][k]=x;
            }
            table[origin+x][0]=column.sample;
        }
        for (int y=0;y<l.viewRows;++y) {
            const auto& row=mapping.row(y);
            table[origin+y][1]=row.sample;
            const auto margin=l.margin(edges[y]);
            for (int j=row.coverage.first;j<row.coverage.past;++j)
                table[l.width+j]={y,0,margin,0};
        }
        for (int j=l.height;j<rows;++j) table[l.width+j][0]=l.viewRows+mapping.panelRow(j);
        layoutUploaded=false;
        const auto bytes=Uint32(count*sizeof(table[0]));
        if (!coords.reserve(bytes) || !coords.stage(table.data(),0,bytes)) return false;
        layout=l; margins=edges;
        return true;
    }
};
OverlayPass::OverlayPass(SDL_GPUDevice* d):state_(std::make_unique<State>(d)) {}
OverlayPass::~OverlayPass()=default;
bool OverlayPass::initialize() {
    auto* device=state_->device;
    if (state_->compose) return true;
    if (!device) return SDL_SetError("Missing overlay device");
    SDL_GPUSamplerCreateInfo si{};
    if (!state_->sampler) state_->sampler=SDL_CreateGPUSampler(device,&si);
    if (!state_->sampler) return false;
    auto& compose=state_->compose;
    auto* vs=shader(device,false);
    if(!vs) return false;
    auto* fs=shader(device,true);
    if(fs) {
        SDL_GPUColorTargetDescription color{};
        color.format=format;
        SDL_GPUGraphicsPipelineCreateInfo pipeline{};
        pipeline.vertex_shader=vs; pipeline.fragment_shader=fs;
        pipeline.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pipeline.target_info.color_target_descriptions=&color; pipeline.target_info.num_color_targets=1;
        compose=SDL_CreateGPUGraphicsPipeline(device,&pipeline);
        SDL_ReleaseGPUShader(device,fs);
    }
    SDL_ReleaseGPUShader(device,vs);
    return compose!=nullptr;
}

SDL_GPUTexture* OverlayPass::compose(SDL_GPUTexture* source,const OverlayLayout& layout,const OverlayLayers& layers) {
    auto& s=*state_;
    if (!source || !s.device || !layout.valid()) {
        SDL_SetError("Invalid overlay source, device or layout");
        return nullptr;
    }
    const auto extent=layout.output(layers.pixels!=nullptr,layers.logicalTarget);
    const int width=extent.width,height=extent.height;
    if (!width || !height) {
        SDL_SetError("Invalid overlay output");
        return nullptr;
    }
    const auto release=[&](SDL_GPUTexture* texture){SDL_ReleaseGPUTexture(s.device,texture);};
    std::unique_ptr<SDL_GPUTexture,decltype(release)> candidate(nullptr,release);
    auto* target=s.output;
    if (s.outputWidth!=width || s.outputHeight!=height) {
        SDL_GPUTextureCreateInfo info{};
        info.type=SDL_GPU_TEXTURETYPE_2D;
        info.format=format;
        info.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width=width;
        info.height=height;
        info.num_levels=info.layer_count_or_depth=1;
        candidate.reset(SDL_CreateGPUTexture(s.device,&info));
        target=candidate.get();
        if (!target) return nullptr;
    }
    if (!drawLayers(source,target,layout,layers)) return nullptr;
    if (candidate) {
        if (s.output) release(s.output);
        s.output=candidate.release();
    }
    s.outputWidth=width;
    s.outputHeight=height;
    return target;
}

bool OverlayPass::drawLayers(SDL_GPUTexture* source,SDL_GPUTexture* target,const OverlayLayout& layout,
                             OverlayLayers layers,const OverlayBorder* border) {
    if (!layout.valid() || (border && !border->fits(layout))) return SDL_SetError("Invalid overlay border");
    if (border) {
        if (layers.pixels && !layers.edgeColors) layers.edgeColors=&border->edges;
        return draw(source,target,layout,border->margins,layers);
    }
    state_->zeroMargins.resize(layout.viewRows,0);
    return draw(source,target,layout,state_->zeroMargins,layers);
}

bool OverlayPass::draw(SDL_GPUTexture* source,SDL_GPUTexture* target,const OverlayLayout& l,
                       const std::vector<int>& margins,const OverlayLayers& layers) {
    if (!source || !target || source==target || !l.valid() || margins.size()!=std::size_t(l.viewRows))
        return SDL_SetError("Invalid overlay view");
    if (layers.logicalTarget && !layers.pixels) return SDL_SetError("Logical overlay target requires pixels");
    if (l.insetWorld.zoom && (layers.logicalTarget || layers.backdrop))
        return SDL_SetError("Inset overlay requires physical output and direct colors");
    const auto area=layers.pixels ? std::size_t(l.logicalWidth)*l.logicalRows : 0;
    const auto edgeCount=layers.pixels ? std::size_t(l.logicalRows-l.viewRows)*2 : 0;
    const auto backdropCount=layers.backdrop ? layers.backdrop->size() : 0;
    if (area+edgeCount+backdropCount+768>UINT32_MAX/4 ||
        (layers.pixels && layers.pixels->size()!=area) ||
        (layers.edgeColors && layers.edgeColors->size()!=edgeCount) ||
        (layers.backdrop && (layers.channelMaximum>255 || backdropCount!=1+3*layers.channelMaximum)))
        return SDL_SetError("Invalid overlay data");
    auto& s=*state_;
    if (!initialize() || !s.prepareLayout(l,margins)) return false;
    const std::size_t map=area+edgeCount,channels=map+backdropCount;
    s.data.resize(std::max<std::size_t>(1,channels+(layers.channels ? 768 : 0)));
    if (layers.pixels) std::copy(layers.pixels->begin(),layers.pixels->end(),s.data.begin());
    if (layers.edgeColors) std::copy(layers.edgeColors->begin(),layers.edgeColors->end(),s.data.begin()+area);
    else if(layers.pixels) std::fill_n(s.data.begin()+area,edgeCount,0);
    if (layers.backdrop) std::copy(layers.backdrop->begin(),layers.backdrop->end(),s.data.begin()+map);
    if (layers.channels) for (int i=0;i<3;++i)
        std::copy_n((*layers.channels)[i].data(),256,s.data.begin()+channels+i*256);
    const auto bytes=Uint32(s.data.size()*4);
    if(bytes>s.ui.capacity) s.resident.clear();
    if (!s.ui.reserve(bytes)) return false;
    std::size_t first=0,last=s.data.size();
    if (s.resident.size()==last) {
        first=std::mismatch(s.data.begin(),s.data.end(),s.resident.begin()).first-s.data.begin();
        while(last>first && s.data[last-1]==s.resident[last-1]) --last;
    }
    const Uint32 offset=Uint32(first*4),length=Uint32((last-first)*4);
    if (length && !s.ui.stage(s.data.data()+first,offset,length)) return false;
    const Uint32 frame[]={Uint32(l.width),Uint32(l.height),layers.pixels!=nullptr,Uint32(l.rows()),
        Uint32(l.logicalWidth),Uint32(l.viewRows),Uint32(l.logicalRows),0,
        layers.logicalTarget,layers.channels!=nullptr,Uint32(channels),Uint32(l.insetWorld.zoom),
        Uint32(map),layers.backdrop!=nullptr,layers.backdropKey,layers.channelMaximum,
        Uint32(l.insetWorld.x),Uint32(l.insetWorld.y),Uint32(l.insetWorld.width),Uint32(l.insetWorld.height)};
    SDL_GPUColorTargetInfo color{};
    color.texture=target; color.load_op=SDL_GPU_LOADOP_DONT_CARE; color.store_op=SDL_GPU_STOREOP_STORE;
    if (!detail::submitCommands(s.device,[&](SDL_GPUCommandBuffer* cmd) {
        if ((length || !s.layoutUploaded) && !recordCopyPass(cmd,[&](SDL_GPUCopyPass* copy) {
            if (!s.layoutUploaded) s.coords.upload(copy,0,Uint32(s.table.size()*sizeof(s.table[0])));
            if (length) s.ui.upload(copy,offset,length);
        })) return false;
        return recordRenderPass(cmd,color,nullptr,[&](SDL_GPURenderPass* pass) {
            SDL_BindGPUGraphicsPipeline(pass,s.compose);
            SDL_GPUTextureSamplerBinding texture{source,s.sampler};
            SDL_BindGPUFragmentSamplers(pass,0,&texture,1);
            SDL_GPUBuffer* buffers[]={s.ui.gpu,s.coords.gpu};
            SDL_BindGPUFragmentStorageBuffers(pass,0,buffers,2);
            SDL_PushGPUFragmentUniformData(cmd,0,frame,sizeof(frame));
            SDL_DrawGPUPrimitives(pass,3,1,0,0);
        });
    })) {
        s.layoutUploaded=false;
        s.resident.clear();
        return false;
    }
    s.layoutUploaded=true;
    if (length) s.resident=s.data;
    return true;
}
}
