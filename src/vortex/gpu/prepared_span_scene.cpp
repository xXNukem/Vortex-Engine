#include <vortex/gpu/prepared_span_scene.h>
#include <vortex/gpu/render_pass.h>
#include "submit_commands.h"
#include "upload_packed.h"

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

// A catalog can pair an opaque tile with a keyed view of the same pixels.
// Only reuse a rectangle when the key cannot change any alpha. A translated
// key can be present without an equal source byte, so keep it independent.
bool sameTile(const IndexedMaterial& a,const IndexedMaterial& b,std::size_t count) {
    if (a.indices != b.indices || a.width != b.width || a.height != b.height || a.palette != b.palette ||
        a.translation != b.translation || a.emission != b.emission)
        return false;
    if (a.key==b.key && a.keyAfterTranslation==b.keyAfterTranslation) return true;
    if (a.keyAfterTranslation || b.keyAfterTranslation || (a.key>=0 && b.key>=0)) return false;
    const auto key=std::max(a.key,b.key);
    return key<0 || (key<=255 && !std::memchr(a.indices,key,count));
}

void store(const IndexedMaterial& image, Uint32* dest, std::size_t stride) {
    image.write(dest, stride);
    if (!image.emission) return;
    for (int y = 0; y < image.height; ++y)
        for (int x = 0; x < image.width; ++x) {
            const auto i = std::size_t(y) * image.width + x;
            if (image.emission[i]) {
                auto& word = dest[y * stride + x];
                // Green carries the source, blue differs from red only on
                // emissive texels in a grayscale indexed atlas.
                word = (word & 0xff0000ffu) | (Uint32(image.indices[i]) << 16) |
                       (((word >> 24) ^ 255u) << 8);
            }
        }
}

const IndexedMaterial* indexedImage(const SpanMaterial& source) {
    if (auto* tile=std::get_if<IndexedTile>(&source)) return &tile->image;
    if (auto* block=std::get_if<IndexedBlock>(&source)) return &block->image;
    return nullptr;
}
}

bool PreparedSpanScene::replaceMaterials(const std::vector<SpanMaterial>& sources) {
    return replaceMaterials(sources,0,0);
}

bool PreparedSpanScene::replaceMaterials(const std::vector<SpanMaterial>& sources,
                                         MaterialHandle first,std::size_t changed) {
    if (first>sources.size() || changed>sources.size()-first) return SDL_SetError("Invalid material range");
    // Limit equals the byte count accepted by the SDL transfer buffer.
    constexpr Uint64 maxPixels=UINT32_MAX/4;
    Uint64 area=0;
    Uint32 widest=1;
    std::vector<bool> shared(sources.size());
    for (std::size_t i=0;i<sources.size();++i) {
        const auto& source=sources[i];
        Uint64 count=0;
        if (auto* image=indexedImage(source)) {
            if (!image->indices || !image->palette || image->width<=0 || image->height<=0)
                return SDL_SetError("Invalid indexed span material");
            count=Uint64(image->width)*image->height;
            if (std::holds_alternative<IndexedTile>(source)) {
                widest=std::max(widest,Uint32(image->width));
                const auto* previous=i ? std::get_if<IndexedTile>(&sources[i-1]) : nullptr;
                if (previous && count<=maxPixels && sameTile(previous->image,*image,std::size_t(count))) {
                    shared[i]=true;
                    continue;
                }
            }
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
        if (shared[i]) {
            regions[i].tile=regions[i-1].tile;
            continue;
        }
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
    const auto end=first+changed;
    if (changed && atlas_ && atlasWidth_==width && atlas_->sampleCount()==width*height &&
        !shared[first] && (end==shared.size() || !shared[end]) && sameDescriptors(regions_,regions))
        return updateSamples(sources,shared,first,end);
    std::vector<Uint32> pixels(width*height);
    for (std::size_t i=0;i<sources.size();++i) {
        if (shared[i]) continue;
        const Region& region=regions[i];
        if (auto* tile=std::get_if<IndexedTile>(&sources[i])) {
            store(tile->image, pixels.data() + region.tile.y * width + region.tile.x, width);
        } else if (auto* block=std::get_if<IndexedBlock>(&sources[i])) {
            store(block->image, pixels.data() + region.base, block->image.width);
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
    atlasWidth_=width;
    regions_=std::move(regions);
    return true;
}

bool PreparedSpanScene::updateSamples(const std::vector<SpanMaterial>& sources,const std::vector<bool>& shared,
                                      MaterialHandle first,MaterialHandle end) {
    std::vector<SDL_GPUTextureRegion> copies;
    std::vector<Uint32> pixels;
    auto* texture=atlas_->binding().texture;
    for (auto i=first;i<end;++i) {
        if (shared[i]) continue;
        const auto& region=regions_[i];
        const auto& tile=region.tile;
        const auto offset=pixels.size();
        if (tile.width) {
            copies.push_back({texture,0,0,tile.x,tile.y,0,tile.width,tile.height,1});
            pixels.resize(offset+tile.width*tile.height);
        } else if (region.count) {
            // A linear sample block can begin and end in the middle of a row.
            Uint32 base=region.base;
            for (Uint32 left=region.count;left;) {
                const auto x=base%atlasWidth_;
                const auto width=std::min(left,atlasWidth_-x);
                const auto rows=width==atlasWidth_ ? left/width : 1;
                copies.push_back({texture,0,0,x,base/atlasWidth_,0,width,rows,1});
                base+=width*rows;
                left-=width*rows;
            }
            pixels.resize(offset+region.count);
        } else continue;
        if (const auto* image = indexedImage(sources[i]))
            store(*image, pixels.data() + offset, image->width);
        else std::copy_n(std::get<ColorBlock>(sources[i]).pixels,region.count,pixels.data()+offset);
    }
    return copies.empty() || detail::uploadPacked(device_,copies.data(),copies.size(),pixels.data(),pixels.size());
}

bool PreparedSpanScene::beginFrame(int width,int height) {
    if (width<=0 || height<=0) return SDL_SetError("Invalid prepared scene dimensions");
    skyColumns_.clear();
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
    return resolveIndexed(target, palette, false);
}

bool PreparedSpanScene::resolveIndexed(SDL_GPUTexture* target,const std::array<std::uint32_t,256>& palette, bool exposure) {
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
    lookup.indexedLight=true;
    lookup.indexedExposure = exposure;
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
            s.alternate ? regions_[*s.alternate].tile : PlaneTile{},s.uv,s.alternateUV,s.light});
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
    if (!sameDescriptors(residentSky_,skyColumns_)) skyUploaded_=false;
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
        if (!skyUploaded_ && !planes_->uploadSky(cmd,skyColumns_)) return false;
        if ((!rowsUploaded_ && !planes_->uploadSpans(cmd)) || (!columnsUploaded_ && !walls_->upload(cmd)))
            return false;
        return recordRenderPass(cmd,color,nullptr,[&](SDL_GPURenderPass* pass) {
            planes_->drawHorizontalSpans(cmd,pass,atlas_->binding());
            walls_->draw(cmd,pass,atlas_->binding());
        });
    })) return false;
    if (!skyUploaded_) {
        residentSky_=skyColumns_;
        skyUploaded_=true;
    }
    if (!rowsUploaded_) horizontal_.swap(residentRows_);
    if (!columnsUploaded_) std::swap(batch_,residentColumns_);
    rowsUploaded_=columnsUploaded_=true;
    residentWidth_=width;
    residentHeight_=height;
    return true;
}
}
