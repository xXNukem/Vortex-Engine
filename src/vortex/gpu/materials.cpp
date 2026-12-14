#include "vortex/gpu/materials.h"
#include "upload_packed.h"
#include <vortex/gpu/texture_upload.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace vortex::gpu {
Materials::~Materials() {
    if (atlas_) SDL_ReleaseGPUTexture(device_,atlas_);
    if (sampler_) SDL_ReleaseGPUSampler(device_,sampler_);
}

bool Materials::replace(std::unique_ptr<Materials>& current, SDL_GPUDevice* device,
                        const std::vector<SurfaceMaterial>& sources) {
    auto candidate=std::make_unique<Materials>(device);
    if(!candidate->initialize(sources)) return false;
    current.swap(candidate);
    return true;
}

bool Materials::initialize(const std::vector<SurfaceMaterial>& sources) {
    if (atlas_ || sources.empty()) return SDL_SetError("Expected a new material atlas and at least one source");
    Uint32 width=1,height=0;
    std::vector<PlaneTile> tiles;
    tiles.reserve(sources.size());
    for (const auto& source : sources) {
        const auto* t=source.texture;
        if (t && !validTexture(*t)) return SDL_SetError("Invalid material texture");
        Uint32 w=t ? Uint32(t->width) : 1, h=t ? Uint32(t->height) : 1;
        width=std::max(width,w);
        if ((Uint64(height)+h)*width > std::numeric_limits<Uint32>::max()/4)
            return SDL_SetError("Material atlas exceeds the upload buffer limit");
        tiles.push_back({0,height,w,h});
        height+=h;
    }
    std::vector<Uint8> rgba(size_t(width)*height*4);
    for (size_t i=0;i<tiles.size();++i) {
        const auto& tile=tiles[i];
        const auto& src=sources[i];
        for (Uint32 y=0;y<tile.height;++y) for (Uint32 x=0;x<tile.width;++x) {
            Rgb c=src.texture ? src.texture->pixels[size_t(y)*tile.width+x] : src.color;
            auto* p=rgba.data()+4*(size_t(tile.y+y)*width+tile.x+x);
            p[0]=c.r;
            p[1]=c.g;
            p[2]=c.b;
            p[3]=255;
        }
    }
    std::vector<std::optional<TextureRevision>> revisions;
    revisions.reserve(sources.size());
    for (const auto& material:sources) revisions.push_back(material.revision);
    if (!uploadAtlas(width,height,rgba.data())) return false;
    revisions_=std::move(revisions);
    tiles_=std::move(tiles);
    return true;
}

bool Materials::initializeSamples(Uint32 width, Uint32 height, const std::vector<Uint32>& samples) {
    if (atlas_ || !width || !height || Uint64(width)*height != samples.size() ||
        samples.size() > UINT32_MAX/4) return SDL_SetError("Invalid sample atlas");
    if (!uploadAtlas(width,height,samples.data())) return false;
    sampleCount_=samples.size();
    return true;
}

template<class Pixel>
bool Materials::uploadAtlas(Uint32 width, Uint32 height, const Pixel* pixels) {
    SDL_GPUTextureCreateInfo info{};
    info.type=SDL_GPU_TEXTURETYPE_2D;
    info.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width=width;
    info.height=height;
    info.layer_count_or_depth=info.num_levels=1;
    auto* atlas=SDL_CreateGPUTexture(device_,&info);
    if (!atlas) return false;
    SDL_GPUSamplerCreateInfo point{};
    auto* sampler=SDL_CreateGPUSampler(device_,&point);
    const auto upload=[&] {
        if constexpr (std::is_same_v<Pixel,Uint32>) {
            return detail::uploadPacked(device_,atlas,pixels,width,height);
        } else {
            return uploadRgba(device_,atlas,pixels,width,height);
        }
    };
    if (!sampler || !upload()) {
        if (sampler) SDL_ReleaseGPUSampler(device_,sampler);
        SDL_ReleaseGPUTexture(device_,atlas);
        return false;
    }
    width_=width;
    height_=height;
    atlas_=atlas;
    sampler_=sampler;
    return true;
}

bool Materials::contains(PlaneTile t) const {
    return t.width && t.height && t.x<=width_ && t.y<=height_ &&
           t.width<=width_-t.x && t.height<=height_-t.y;
}

bool Materials::synchronize(const TextureBank& bank,const std::vector<BankBinding>& bindings) {
    for (auto binding:bindings) {
        if (binding.material>=revisions_.size() || binding.source>=bank.textures.size())
            return SDL_SetError("Invalid material bank binding");
        const auto revision=bank.stamp(binding.source);
        if (revisions_[binding.material]==revision) continue;
        if (!update(binding.material,bank.textures[binding.source])) return false;
        revisions_[binding.material]=revision;
    }
    return true;
}

bool Materials::update(size_t id,const Texture& texture) {
    if(id>=tiles_.size() || !validTexture(texture)) return SDL_SetError("Invalid material update");
    const auto tile=tiles_[id];
    if(tile.width!=Uint32(texture.width) || tile.height!=Uint32(texture.height))
        return SDL_SetError("Material update size mismatch");
    std::vector<Uint8> rgba(texture.pixels.size()*4);
    for(size_t i=0;i<texture.pixels.size();++i) {
        auto c=texture.pixels[i];
        rgba[4*i]=c.r;rgba[4*i+1]=c.g;rgba[4*i+2]=c.b;rgba[4*i+3]=255;
    }
    if (!uploadRgba(device_,atlas_,rgba.data(),tile.width,tile.height,tile.x,tile.y)) return false;
    revisions_[id].reset();
    return true;
}

WallTexels Materials::wall(size_t id,int x) const {
    const auto& t=tiles_.at(id);
    return {int(t.x)+std::clamp(x,0,int(t.width)-1),int(t.y),int(t.height)};
}
}
