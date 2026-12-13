#include <vortex/gpu/prepared_span_scene.h>
#include <vortex/gpu/render_pass.h>
#include "submit_commands.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace vortex::gpu {
namespace {
template<class T>
bool sameDescriptors(const std::vector<T>& left,const std::vector<T>& right) {
    static_assert(std::has_unique_object_representations_v<T>);
    return left.size()==right.size() && (left.empty() ||
           std::memcmp(left.data(),right.data(),left.size()*sizeof(T))==0);
}

const IndexedMaterial* indexedImage(const SpanMaterial& source) {
    if (auto* tile=std::get_if<IndexedTile>(&source)) return &tile->image;
    if (auto* block=std::get_if<IndexedBlock>(&source)) return &block->image;
    return nullptr;
}
}

bool PreparedSpanScene::replaceMaterials(const std::vector<SpanMaterial>& sources) {
    // Limit equals the byte count accepted by the SDL transfer buffer.
    constexpr Uint64 maxPixels=UINT32_MAX/4;
    Uint64 area=0;
    Uint32 widest=1;
    for (const auto& source : sources) {
        Uint64 count=0;
        if (auto* image=indexedImage(source)) {
            if (!image->indices || !image->palette || image->width<=0 || image->height<=0)
                return SDL_SetError("Invalid indexed span material");
            count=Uint64(image->width)*image->height;
            if (std::holds_alternative<IndexedTile>(source))
                widest=std::max(widest,Uint32(image->width));
        } else if (auto* colors=std::get_if<ColorBlock>(&source)) {
            if (!colors->pixels || !colors->count) return SDL_SetError("Invalid packed sample block");
            count=colors->count;
        }
        if (count>maxPixels-area) return SDL_SetError("Prepared materials exceed atlas capacity");
        area+=count;
    }
    const Uint32 width=std::max(widest,Uint32(std::ceil(std::sqrt(double(std::max<Uint64>(1,area))))));
    // Pack rectangular tiles in shelves, followed by contiguous sample blocks.
    std::vector<Region> regions(sources.size());
    Uint32 x=0,y=0,shelfHeight=0;
    for (std::size_t i=0;i<sources.size();++i) {
        const auto* tile=std::get_if<IndexedTile>(&sources[i]);
        if (!tile) continue;
        const auto w=Uint32(tile->image.width),h=Uint32(tile->image.height);
        if (w>width-x) { y+=shelfHeight; x=0; shelfHeight=0; }
        regions[i].tile={x,y,w,h};
        x+=w;
        shelfHeight=std::max(shelfHeight,h);
    }
    Uint64 next=Uint64(y+shelfHeight)*width;
    for (std::size_t i=0;i<sources.size();++i) {
        Uint32 count=0;
        if (auto* block=std::get_if<IndexedBlock>(&sources[i]))
            count=Uint32(block->image.width)*Uint32(block->image.height);
        else if (auto* colors=std::get_if<ColorBlock>(&sources[i])) count=Uint32(colors->count);
        if (count) {
            if (next+count>maxPixels) return SDL_SetError("Prepared atlas exceeds transfer limit");
            regions[i].base=Uint32(next);
            regions[i].count=count;
            next+=count;
        }
    }
    const Uint64 height=std::max<Uint64>(1,(next+width-1)/width);
    if (height*width>maxPixels) return SDL_SetError("Prepared atlas exceeds transfer limit");
    std::vector<Uint32> pixels(width*height);
    for (std::size_t i=0;i<sources.size();++i) {
        const Region& region=regions[i];
        if (auto* tile=std::get_if<IndexedTile>(&sources[i])) {
            tile->image.write(pixels.data()+region.tile.y*width+region.tile.x,width);
        } else if (auto* block=std::get_if<IndexedBlock>(&sources[i])) {
            block->image.write(pixels.data()+region.base,block->image.width);
        } else if (auto* colors=std::get_if<ColorBlock>(&sources[i])) {
            std::copy_n(colors->pixels,colors->count,pixels.data()+region.base);
        }
    }
    auto atlas=std::make_unique<Materials>(device_);
    if (!atlas->initializeSamples(width,Uint32(height),pixels)) return false;
    if (!planes_) {
        auto planes=std::make_unique<Planes>(device_);
        auto walls=std::make_unique<Walls>(device_);
        if (!planes->initializeHorizontalSpans(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM) ||
            !walls->initializeVerticalSpans(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM)) return false;
        planes_=std::move(planes);
        walls_=std::move(walls);
    }
    rowsUploaded_=columnsUploaded_=false;
    atlas_=std::move(atlas);
    regions_=std::move(regions);
    return true;
}

bool PreparedSpanScene::beginFrame(int width,int height) {
    if (width<=0 || height<=0) return SDL_SetError("Invalid prepared scene dimensions");
    columns_.resize(width);
    rows_.resize(height);
    for (auto& row:rows_) row.clear();
    for (auto& column:columns_) column.clear();
    return true;
}

void PreparedSpanScene::appendColumnSpan(int x,MaterialHandle block, first_person::VerticalSpan span) {
    columns_.at(x).push_back({block,span});
}

bool PreparedSpanScene::submitIndexed(SDL_GPUTexture* target,const std::array<std::uint32_t,256>& palette) {
    if (!target || rows_.empty() || columns_.empty()) return SDL_SetError("Incomplete indexed scene");
    const int width=int(columns_.size()), height=int(rows_.size());
    if (width!=indexWidth_ || height!=indexHeight_) {
        SDL_GPUTextureCreateInfo info{};
        info.type=SDL_GPU_TEXTURETYPE_2D;
        info.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width=width;
        info.height=height;
        info.layer_count_or_depth=info.num_levels=1;
        std::unique_ptr<SDL_GPUTexture,ReleaseTexture> candidate{SDL_CreateGPUTexture(device_,&info),{device_}};
        if (!candidate) return false;
        margins_.resize(height);
        indexTarget_=std::move(candidate);
        indexWidth_=width;
        indexHeight_=height;
    }
    if (!resolve_) resolve_=std::make_unique<OverlayPass>(device_);
    if (!submit(indexTarget_.get())) return false;
    ChannelTables channels{};
    for (unsigned i=0;i<palette.size();++i) {
        channels[0][i]=palette[i]&0xff000000;
        channels[1][i]=palette[i]&0x00ff0000;
        channels[2][i]=palette[i]&0x0000ff00;
    }
    OverlayLayers lookup;
    lookup.channels=&channels;
    const OverlayLayout layout{width,height,width,height,height,false};
    return resolve_->draw(indexTarget_.get(),target,layout,margins_,lookup);
}

bool PreparedSpanScene::submit(SDL_GPUTexture* target) {
    if (!target || !atlas_ || rows_.empty()) return SDL_SetError("Incomplete prepared scene");
    const int width=int(columns_.size()),height=int(rows_.size());
    horizontal_.clear();
    for (int y=0;y<height;++y) for (const auto& s:rows_[y]) {
        if (s.material>=regions_.size() || !regions_[s.material].tile.width ||
            (s.alternate && (*s.alternate>=regions_.size() || !regions_[*s.alternate].tile.width)))
            return SDL_SetError("Invalid prepared plane material");
        horizontal_.push_back({y,s.begin,s.end,s.origin,regions_[s.material].tile,
            s.alternate ? regions_[*s.alternate].tile : PlaneTile{},s.uv,s.alternateUV});
    }
    batch_.reset();
    for (const auto& column:columns_) {
        for (auto entry:column) {
            auto& span=entry.span;
            if (entry.block>=regions_.size() || !regions_[entry.block].count || span.divisor<=0 ||
                span.begin>span.end) return SDL_SetError("Invalid prepared column material or range");
            const auto& region=regions_[entry.block];
            const int begin=std::max(0,span.begin),end=std::min(height,span.end);
            if (begin>=end) continue;
            if (!first_person::span_detail::samplesFit(span, begin, end, region.count))
                return SDL_SetError("Prepared column samples exceed material bounds");
            span.offset+=region.base;
            batch_.spans.push_back(span);
        }
        batch_.endColumn();
    }
    if (residentWidth_!=width || residentHeight_!=height) rowsUploaded_=columnsUploaded_=false;
    if (!sameDescriptors(residentRows_,horizontal_)) rowsUploaded_=false;
    if (!sameDescriptors(residentColumns_.columns,batch_.columns) ||
        !sameDescriptors(residentColumns_.spans,batch_.spans)) columnsUploaded_=false;
    if (!rowsUploaded_ &&
        !planes_->prepareHorizontalSpans(width,height,horizontal_.data(),horizontal_.size(),*atlas_))
        return false;
    if (!columnsUploaded_ &&
        !walls_->prepareVerticalSpans(width,height,batch_.columns.data(),batch_.spans.data(),batch_.spans.size(),*atlas_))
        return false;
    SDL_GPUColorTargetInfo color{};
    color.texture=target;
    color.clear_color.a=1;
    color.load_op=SDL_GPU_LOADOP_CLEAR;
    color.store_op=SDL_GPU_STOREOP_STORE;
    if (!detail::submitCommands(device_,[&](SDL_GPUCommandBuffer* cmd) {
        if ((!rowsUploaded_ && !planes_->upload(cmd)) || (!columnsUploaded_ && !walls_->upload(cmd)))
            return false;
        return recordRenderPass(cmd,color,nullptr,[&](SDL_GPURenderPass* pass) {
            planes_->drawHorizontalSpans(cmd,pass,atlas_->binding());
            walls_->draw(cmd,pass,atlas_->binding());
        });
    })) return false;
    if (!rowsUploaded_) horizontal_.swap(residentRows_);
    if (!columnsUploaded_) std::swap(batch_,residentColumns_);
    rowsUploaded_=columnsUploaded_=true;
    residentWidth_=width;
    residentHeight_=height;
    return true;
}
}
