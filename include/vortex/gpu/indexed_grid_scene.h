#pragma once
#include <vortex/gpu/prepared_span_scene.h>
#include <vortex/render/first_person/indexed_grid.h>
#include <vortex/core/graphics/color.h>
#include <vortex/core/graphics/indexed_lighting.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex::gpu {
// Device-thread renderer for translated indexed grid planes, walls and sprite
// columns. Plane callbacks for different row pairs may run on worker threads.
// Catalogs contain an identity variant followed by the configured shade tables.
// Palette changes affect resolve only. Source images are borrowed during replace.
class IndexedGridScene {
public:
    explicit IndexedGridScene(SDL_GPUDevice* device) : spans_(device) {}
    // A raw material resolver returns one optional image per slot. Prepare
    // the identity image and all resident translations as a single catalog.
    // changedSlot optionally guarantees that only this zero-based slot has
    // changed since the last successful replacement. All other images, maps,
    // keys, fill and sky must still agree. Both overloads borrow during the
    // call and preserve the resident catalog on failure. See scene_residency.
    template<class Material>
    bool replace(std::size_t slots,const IndexedLighting& lights,Material material,IndexedMaterial sky,
                 std::uint8_t fill,int ceilingKey=0,std::optional<std::size_t> changedSlot={}) {
        return replace(slots,lights.variants(),[&](auto slot,unsigned variant) {
            auto image=material(slot);
            if (image) *image=lights.material(*image,variant);
            return image;
        },sky,fill,ceilingKey,changedSlot);
    }
    template<class Material>
    bool replace(std::size_t slots,unsigned variants,Material material,IndexedMaterial sky,std::uint8_t fill,
                 int ceilingKey=0,std::optional<std::size_t> changedSlot={}) {
        if (ceilingKey< -1 || ceilingKey>255) return SDL_SetError("Invalid grid ceiling key");
        if (!variants || slots>(std::numeric_limits<std::size_t>::max()-4)/3/variants)
            return SDL_SetError("Invalid grid material count");
        std::array<std::uint32_t,256> indices;
        for (unsigned i=0;i<256;++i) indices[i]=packOpaqueRgb(i,i,i);
        const auto extras=slots*variants*3;
        std::vector<SpanMaterial> catalog(extras+3);
        for (std::size_t slot=0;slot<slots;++slot) for (unsigned v=0;v<variants;++v) {
            auto image=material(slot,v);
            if (!image) continue;
            const auto first=(slot*variants+v)*3;
            image->palette=indices.data();
            image->key=-1;
            catalog[first]=IndexedBlock{*image};
            catalog[first+1]=IndexedTile{*image};
            image->key=ceilingKey;
            catalog[first+2]=IndexedTile{*image};
        }
        sky.palette=indices.data();
        catalog[extras]=IndexedTile{sky};
        catalog[extras+1]=IndexedTile{{&fill,1,1,indices.data()}};
        catalog[extras+2]=ColorBlock{indices.data(),indices.size()};
        if (changedSlot && *changedSlot>=slots) return SDL_SetError("Invalid changed grid slot");
        if (changedSlot && variants_==variants && extras_==extras) {
            const auto group=std::size_t(variants)*3;
            if (!spans_.replaceMaterials(catalog,*changedSlot*group,group)) return false;
        } else if (!spans_.replaceMaterials(catalog)) return false;
        variants_=variants;
        extras_=extras;
        return true;
    }
    // Render a complete prepared frame to a borrowed matching color target.
    // The catalog must correspond to this view's slots, translations, key,
    // panorama and fill. Replacing the palette alone needs no upload of the
    // original images. A failed submission may be retried on the next call.
    bool render(SDL_GPUTexture* target,first_person::IndexedGridFrame& frame,
                first_person::RenderWorkers& workers,const first_person::IndexedGridView& view) {
        const int width=view.width(),height=view.height();
        if (!target || frame.columns.width()!=width || frame.columns.height()!=height)
            return SDL_SetError("Indexed grid frame dimensions disagree");
        if (!beginFrame(width,height)) return false;
        frame.planes(workers,view,nullptr,planeInterval,this,&spans_.skyColumns_);
        return resolve(target,frame.columns,view.palette,view.lighting.radiance().exposure);
    }
    bool beginFrame(int width,int height) {
        if (!variants_ || height%2) return SDL_SetError("Indexed grid requires a catalog and paired rows");
        if (!spans_.beginFrame(width,height)) return false;
        horizon_=height/2;
        return true;
    }
    // Suitable for renderGridPlanes, including its parallel workers. Sprite
    // spans already carry translated indices. Column source handles use
    // slot * variants + variant, with an offset into that source's texels.
    static void planeInterval(void* context,const first_person::GridPlaneInterval& s) {
        auto& self=*static_cast<IndexedGridScene*>(context);
        const auto variant = indexed_detail::residentVariant(s.shadeTable, self.variants_);
        const auto surface=[&](int slot,int role) {
            if (slot<0) return self.extras_+1;
            if (!variant || std::size_t(slot) >= self.extras_ / 3 / self.variants_)
                throw std::out_of_range("Unknown grid plane material");
            return (std::size_t(slot) * self.variants_ + *variant) * 3 + role;
        };
        self.spans_.appendGridPlane(self.horizon_,s,surface(s.floorSlot,1),surface(s.ceilingSlot,2),self.extras_);
    }
    bool submit(SDL_GPUTexture* target,const first_person::IndexedColumns& columns,
                const std::array<std::uint32_t,256>& palette) {
        return resolve(target,columns,palette,false);
    }
    bool resolve(SDL_GPUTexture* target,const first_person::IndexedColumns& columns,
                 const std::array<std::uint32_t,256>& palette, bool exposure) {
        spans_.setColumns(columns,extras_+2,[&](std::size_t source) {
            if (source>=extras_/3) throw std::out_of_range("Unknown grid column material");
            return source*3;
        });
        return spans_.resolveIndexed(target,palette,exposure);
    }
private:
    PreparedSpanScene spans_;
    std::size_t extras_{};
    unsigned variants_{};
    int horizon_{};
};
}
