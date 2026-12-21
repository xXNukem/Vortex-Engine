#pragma once
#include "vortex/core/graphics/indexed_radiance.h"
#include "indexed_blit.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace vortex {
// A run contains length consecutive indices, top to bottom. Coordinates start
// at the upper left of the unscaled image. Missing coverage is transparent,
// every covered index (including zero) is opaque. Later runs overwrite earlier ones.
struct IndexedRun {
    unsigned x,y,length;
    std::size_t firstIndex;
};
struct IndexedRunImage {
    unsigned width{},height{};
    std::vector<IndexedRun> runs;
    std::vector<std::uint8_t> indices;
    bool valid() const noexcept {
        for (auto r:runs)
            if (r.x>=width || r.y>height || r.length>height-r.y ||
                r.firstIndex>indices.size() || r.length>indices.size()-r.firstIndex) return false;
        return true;
    }
};

// A borrowed placement. x,y anchor the first source column, including when
// mirrored (it then extends towards smaller x). Scale is in whole output
// pixels per source pixel. Translation, when present, has 256 entries.
// Keep both resources alive and immutable until replaced in IndexedLayers.
// Changing revision invalidates in-place edits. A null image hides the piece.
struct IndexedPiece {
    const IndexedRunImage* piece{};
    int x{},y{};
    bool mirrored{};
    const std::uint8_t* translation{};
    int scaleX=1,scaleY=1;
    std::uint64_t revision=0;
    std::uint32_t gain{};

    bool operator==(const IndexedPiece& other) const noexcept {
        return piece == other.piece && x == other.x && y == other.y && mirrored == other.mirrored &&
               translation == other.translation && scaleX == other.scaleX && scaleY == other.scaleY &&
               revision == other.revision && gain == other.gain;
    }
    IndexedRect bounds() const {
        if (!piece) return {};
        const auto w=std::int64_t(piece->width)*scaleX,h=std::int64_t(piece->height)*scaleY;
        constexpr auto limit=std::numeric_limits<int>::max();
        if (scaleX<1 || scaleY<1 || w>limit || h>limit)
            throw std::invalid_argument("Invalid scaled run image");
        const auto left=mirrored && w ? x+1ll-w : x;
        if (left<std::numeric_limits<int>::min())
            throw std::invalid_argument("Unrepresentable run origin");
        return {int(left),y,int(w),int(h)};
    }

    // clip is half-open and in destination coordinates. Output pitch is in
    // elements. Malformed input throws before any write. Resources and output
    // must not alias. Off-screen pieces and empty clips do nothing.
    void compose(IndexedRect clip,const std::array<std::uint32_t,256>& palette,
                 std::vector<std::uint32_t>& screen,int width,int pitch=0) const {
        raster(clip, screen, width, pitch, [&](std::uint8_t i) {
            const auto base = palette[translation ? translation[i] : i];
            if (!gain) return base;
            if (gain & IndexedRadiance::modulation) return SpanLight{gain, gain}.apply(palette[i], 0, 1);
            // Keep the untranslated material's reflectance even if a dark
            // translation collapses multiple texels to the same black.
            const auto raw = palette[i];
            const auto response = [&](unsigned shift) {
                const auto c = (base >> (shift + 8)) & 255, material = (raw >> (shift + 8)) & 255;
                const auto power = (gain >> shift) & 255;
                const auto light = power * (255 - c) * std::min(255u, material + 24u);
                return (c + (light + 32512) / 65025) << (shift + 8);
            };
            return response(16) | response(8) | response(0) | (base & 255);
        });
    }
    void blit(IndexedRect clip,std::vector<std::uint8_t>& screen,int width,int pitch=0) const {
        raster(clip, screen, width, pitch, [&](std::uint8_t i) { return translation ? translation[i] : i; });
    }
private:
    template<class Pixel,class Convert>
    void raster(IndexedRect clip,std::vector<Pixel>& screen,int width,int pitch,Convert convert) const {
        if (!piece) return;
        if (!pitch) pitch=width;
        if (width<=0 || pitch<width || screen.size()%pitch ||
            screen.size()/pitch>std::size_t(std::numeric_limits<int>::max()) || !piece->valid())
            throw std::invalid_argument("Invalid indexed runs or destination");
        const auto box=bounds();
        const int left=std::max({0,clip.x,box.x}),top=std::max({0,clip.y,y});
        const auto right=std::min<std::int64_t>({width,std::int64_t(clip.x)+clip.width,std::int64_t(box.x)+box.width});
        const auto bottom=std::min<std::int64_t>({int(screen.size()/pitch),std::int64_t(clip.y)+clip.height,
                                                 std::int64_t(y)+box.height});
        if (left>=right || top>=bottom) return;
        for (auto run:piece->runs) {
            const auto col=std::int64_t(box.x)+(mirrored?piece->width-1-run.x:run.x)*std::int64_t(scaleX);
            const auto start=std::int64_t(y)+run.y*std::int64_t(scaleY);
            const auto x0=std::max<std::int64_t>(left,col),x1=std::min(right,col+scaleX);
            if (x1<=x0) continue;
            const auto end=std::min(bottom,start+std::int64_t(run.length)*scaleY);
            for (auto row=std::max<std::int64_t>(start,top);row<end;++row) {
                const auto index=piece->indices[run.firstIndex+(row-start)/scaleY];
                const auto pixel = convert(index);
                std::fill_n(screen.data()+std::size_t(row)*pitch+x0,x1-x0,pixel);
            }
        }
    }
};
}
