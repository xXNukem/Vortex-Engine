#pragma once
#include "indexed_layers.h"
#include "pixel_canvas.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>

namespace vortex {
using MapCell=std::array<int,2>;

// Fill unused slots in order, then replace the oldest. Caller owns slots
// and cursor, initially zero. Marking an existing cell leaves both unchanged.
template<std::size_t N>
bool addMapMark(std::array<std::optional<MapCell>,N>& marks,unsigned& cursor,MapCell point) {
    static_assert(N>0 && N<=UINT_MAX);
    if (cursor>=N) throw std::invalid_argument("Invalid mark slot");
    if (std::find(marks.begin(),marks.end(),point)!=marks.end()) return false;
    marks[cursor]=point;
    cursor=(cursor+1)%N;
    return true;
}

struct MapTile { std::uint8_t ink; bool alternate{}; };
struct MapLayer { std::size_t slot; IndexedRect bounds; };
struct GridMapLayers {
    MapLayer terrain,marks,labels;
    std::size_t player;
    std::uint8_t key;
    std::optional<std::uint8_t> playerInk; // Empty hides the player.
};

// Map in cells, with an explicit tracking offset and optional absolute pan.
// X increases to the right. up selects increasing Y towards the top.
// extent, visible and lead are in cells. size is the square side in pixels.
// See tests/vortex/map_view.cpp for scrolling, clipping and retained updates.
class GridMap {
public:
    constexpr GridMap(MapCell extent,MapCell visible,MapCell lead,int size,bool up=true)
        : visible_(visible),lead_(lead),size_(size),up_(up) {
        for (unsigned i:{0,1}) {
            if (size<=0 || visible[i]<=0 || visible[i]>extent[i] || visible[i]>INT_MAX/size ||
                lead[i]<0 || lead[i]>=visible[i]) throw std::invalid_argument("Invalid grid map");
            limit_[i]=extent[i]-visible[i];
        }
    }

    // Follow the focus unless a manual origin is supplied. Pan from the
    // clamped origin. Discard the result to resume automatic following.
    MapCell origin(MapCell focus,std::optional<MapCell> manual={},MapCell pan={}) const {
        MapCell result{};
        for (unsigned i:{0,1}) {
            const auto start=manual ? (*manual)[i] : std::int64_t(focus[i])-lead_[i];
            const auto from=std::clamp<std::int64_t>(start,0,limit_[i]);
            result[i]=int(std::clamp<std::int64_t>(from+pan[i],0,limit_[i]));
        }
        return result;
    }

    // Four borrowed indexed layers, in the owner's registration order.
    // The pixel anchor is the upper left of the grid inside the terrain.
    // Frame draws the panel before the tiles. Marks keep their source slot
    // numbers. Labels receive a cell-to-rectangle projector. Empty label
    // bounds hide that layer. The player draws only inside the visible grid.
    // Revision covers cell, frame, mark and label content or policy changes.
    // Origin, dimensions, mark positions and player changes are automatic.
    // Calls are synchronous. If drawing throws, earlier patches remain valid.
    template<std::size_t N,class Frame,class Tile,class Mark,class Labels>
    void compose(IndexedLayers& layers,GridMapLayers style,PixelPoint anchor,MapCell focus,
                 std::optional<MapCell> manual,std::uint64_t revision,
                 const std::array<std::optional<MapCell>,N>& marks,
                 Frame frame,Tile tile,Mark mark,Labels labels) const {
        const auto start=origin(focus,manual);
        if (std::int64_t(anchor.x)+size_*visible_[0]-1>INT_MAX ||
            std::int64_t(anchor.y)+size_*visible_[1]-1>INT_MAX)
            throw std::invalid_argument("Grid map exceeds pixel coordinates");
        const auto at=[&](int x,int y) {
            const int row=up_ ? visible_[1]-1-y : y;
            return IndexedRect{anchor.x+size_*x,anchor.y+size_*row,size_,size_};
        };
        const auto project=[&](MapCell point)->std::optional<IndexedRect> {
            const auto x=std::int64_t(point[0])-start[0],y=std::int64_t(point[1])-start[1];
            if (x<0 || y<0 || x>=visible_[0] || y>=visible_[1]) return {};
            return at(int(x),int(y));
        };
        const std::array<int,11> signature{start[0],start[1],anchor.x,anchor.y,visible_[0],visible_[1],
            up_ ? size_ : -size_,int(revision&65535),int((revision>>16)&65535),
            int((revision>>32)&65535),int(revision>>48)};
        const auto patch=[&](MapLayer layer,const auto& key,auto draw) {
            layers.set(layer.slot,layer.bounds,style.key,key,[&](auto& pixels) {
                draw(IndexedCanvas{layer.bounds,pixels});
            });
        };
        patch(style.terrain,signature,[&](auto canvas) {
            frame(canvas);
            for (int y=0;y<visible_[1];++y) for (int x=0;x<visible_[0];++x) {
                const auto cell=tile(start[0]+x,start[1]+y);
                const auto p=at(x,y);
                canvas.fill(p.x,p.y,size_,size_,cell.ink,cell.alternate);
            }
        });
        if (std::any_of(marks.begin(), marks.end(), [](const auto& p) { return p.has_value(); })) {
            std::array<int,signature.size()+3*N> key{};
            std::copy(signature.begin(),signature.end(),key.begin());
            for (std::size_t i = 0; i < N; ++i) {
                if (!marks[i]) continue;
                const auto offset = signature.size() + i * 3;
                key[offset] = 1;
                key[offset + 1] = (*marks[i])[0];
                key[offset + 2] = (*marks[i])[1];
            }
            patch(style.marks,key,[&](auto canvas) {
                for (std::size_t i = 0; i < N; ++i) {
                    if (!marks[i]) continue;
                    if (const auto p = project(*marks[i])) mark(canvas, i, *p);
                }
            });
        } else layers.hide(style.marks.slot);
        if (style.labels.bounds.width && style.labels.bounds.height)
            patch(style.labels,signature,[&](auto canvas){labels(canvas,project);});
        else layers.hide(style.labels.slot);
        const auto player=project(focus);
        if (player && style.playerInk) {
            patch({style.player,*player},std::array<int,1>{*style.playerInk},[&](auto canvas) {
                canvas.fill(player->x,player->y,size_,size_,*style.playerInk);
            });
        } else layers.hide(style.player);
    }
private:
    MapCell limit_{},visible_,lead_;
    int size_;
    bool up_;
};
}
