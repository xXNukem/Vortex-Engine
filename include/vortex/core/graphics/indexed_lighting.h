#pragma once
#include "vortex/core/graphics/indexed_light_grid.h"
#include "vortex/core/graphics/indexed_material.h"
#include "vortex/core/graphics/indexed_radiance.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>

namespace vortex {
using IndexTranslation=std::array<std::uint8_t,256>;

namespace indexed_detail {
// Variant zero is the identity. Check the index before adding its offset,
// including on platforms where size_t is only 32 bits.
inline std::optional<unsigned> residentVariant(std::optional<unsigned> table, unsigned variants) {
    if (!variants || (table && *table >= variants - 1)) return std::nullopt;
    return table ? *table + 1 : 0;
}
}

// One result for CPU translation and the matching GPU catalog entry. The
// identity variant precedes all resident tables. Additional tables can be
// selected for transient sprites, but cannot address resident surfaces.
struct IndexedShade {
    std::optional<unsigned> table;
    const std::uint8_t* translation{};
    unsigned variants{1};

    std::size_t handle(std::size_t slot) const {
        const auto variant = indexed_detail::residentVariant(table, variants);
        if (!variant || slot > (std::numeric_limits<std::size_t>::max() - *variant) / variants)
            throw std::out_of_range("Unbound indexed shade");
        return slot * variants + *variant;
    }
};

// Borrowed lighting for indexed walls, planes, panels and sprites. Provide
// one row per selector and one column per projected height or horizon row.
// Out-of-range heights saturate. Missing selectors use identity or the
// requested fallback table. A missing table throws. A default instance is
// unshaded. Screen depth, source mask and the palette are independent.
// Keep rows, translations and any cell source immutable until composition
// and worker completion. See light_field and the installed indexed scene.
class IndexedLighting {
public:
    IndexedLighting()=default;
    template<std::size_t Rows,std::size_t Depths,std::size_t Tables>
    IndexedLighting(const std::array<std::array<std::uint8_t,Depths>,Rows>& selectors,
                    const std::array<IndexTranslation,Tables>& translations,unsigned resident=Tables)
        : rows_(selectors.data()),levels_(Rows),tables_(translations.data()),count_(Tables),
          variants_(resident+1),lookup_([](const void* rows,unsigned level,unsigned depth) {
              using Row=std::array<std::uint8_t,Depths>;
              return static_cast<const Row*>(rows)[level][std::min<std::size_t>(depth,Depths-1)];
          }) {
        static_assert(Depths>0 && Rows>0 && Tables>0 && Tables<=256);
        if (resident>Tables) throw std::invalid_argument("Invalid indexed shade count");
    }
    // A field samples zero-based integer cells. An authored selector can
    // instead be supplied by a concurrent read-only game policy.
    using Cell=std::uint8_t(*)(const void*,int,int);
    IndexedLighting withCells(const void* context,Cell cell) const {
        auto result=*this;
        result.context_=context;
        result.cell_=cell;
        return result;
    }
    // Normalize projected sizes into the units of the lookup table.
    IndexedLighting withDepthScale(unsigned numerator,unsigned denominator) const {
        if (!numerator || !denominator) throw std::invalid_argument("Invalid lighting depth ratio");
        auto result=*this;
        result.numerator_=numerator;
        result.denominator_=denominator;
        return result;
    }
    IndexedLighting withField(const IndexedLightField& field) const {
        return withCells(&field,[](const void* data,int x,int y) {
            const auto& f=*static_cast<const IndexedLightField*>(data);
            const auto& g=f.grid();
            if (x<0 || y<0 || x>=g.width || y>=g.height) return g.outside;
            return f.pixels()[std::size_t(y)*g.width+x];
        });
    }
    // Adds RGB response after palette translation, independently of selectors.
    IndexedLighting withRadiance(IndexedRadiance samples) const {
        auto result = *this;
        result.radiance_ = samples;
        return result;
    }
    IndexedRadiance radiance() const { return radiance_; }
    bool spatial() const { return cell_ && lookup_; }
    // Raw selector for delayed or unshaded wall publication. An absent
    // cell source has no selector and returns the explicit fallback.
    std::uint8_t selector(int x,int y,std::uint8_t fallback=0) const {
        return cell_ ? cell_(context_,x,y) : fallback;
    }
    unsigned variants() const { return variants_; }
    IndexedShade table(std::optional<unsigned> index) const {
        if (index && *index>=count_) throw std::out_of_range("Invalid indexed translation");
        return {index,index ? tables_[*index].data() : nullptr,variants_};
    }
    IndexedShade resolve(unsigned selector,unsigned depth,std::optional<unsigned> fallback={}) const {
        if (!lookup_) return {};
        if (selector>=levels_) return table(fallback);
        if (numerator_!=denominator_) {
            const auto mapped=(std::uint64_t(depth)*numerator_+denominator_/2)/denominator_;
            depth=unsigned(std::min<std::uint64_t>(mapped,std::numeric_limits<unsigned>::max()));
        }
        return table(lookup_(rows_,selector,depth));
    }
    IndexedShade at(int x,int y,unsigned depth) const {
        return spatial() ? resolve(cell_(context_,x,y),depth) : table({});
    }
    // Build the GPU variant from the same translation that CPU sampling
    // would select. Caller retains the underlying source image.
    IndexedMaterial material(IndexedMaterial image,unsigned variant) const {
        if (variant>=variants_) throw std::out_of_range("Invalid indexed material variant");
        image.translation=variant ? tables_[variant-1].data() : nullptr;
        return image;
    }
private:
    const void* rows_{};
    unsigned numerator_=1,denominator_=1;
    std::size_t levels_{};
    const IndexTranslation* tables_{};
    unsigned count_{},variants_{1};
    std::uint8_t (*lookup_)(const void*,unsigned,unsigned){};
    const void* context_{};
    Cell cell_{};
    IndexedRadiance radiance_{};
};
}
