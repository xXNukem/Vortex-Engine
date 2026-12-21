#pragma once
#include "vortex/render/first_person/render_workers.h"
#include "vortex/core/graphics/indexed_lighting.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex::first_person {
// A view of one translated sample range in a linear indexed material.
// handle identifies the whole material in the resident GPU catalog. offset
// names the first texel of this range there. indices points to that first
// texel on CPU. Keep the sources valid through composition/submission.
struct ColumnSamples {
    std::size_t handle;
    unsigned offset;
    const std::uint8_t* indices;
    int count;
    const std::uint8_t* translation;
    const std::uint8_t* emission{};

    // Indices start at the material origin. One range binds the identical
    // CPU pointer, texel offset and resident variant for both backends.
    static ColumnSamples from(std::size_t slot,const std::uint8_t* indices,unsigned offset,
                              int count,IndexedShade shade) {
        if (!indices || count<=0) throw std::invalid_argument("Missing indexed column");
        return {shade.handle(slot),offset,indices+offset,count,shade.translation};
    }
};
struct IndexedColumnSurface {
    ColumnSamples samples;
    VerticalSpan upper;
    std::optional<VerticalSpan> lower;
    bool maskZero=false;
    // The projected halves can cross up to two interior lighting knots.
    // These optional intervals share the same texture phase and source.
    std::array<VerticalSpan, 2> extra{};
};

// Prepare ordered secondary surfaces, the primary wall and sprite overlays
// once in screen-column order. Their source offsets are relative to each
// sample range. Raw index zero is masked before translation. The same
// immutable frame can be replayed on either backend without resampling.
// Sprite spans sample the 256-entry palette only. Invalid dimensions and
// spans throw during preparation. Discard partial results and prepare again.
class IndexedColumns {
public:
    int width() const { return int(batch_.columns.size()); }
    int height() const { return height_; }
    void clear() {
        height_=0;
        batch_.reset();
        sources_.clear();
        bindings_.clear();
    }
    template<class Count,class Secondary,class Primary,class Sprites>
    void prepare(int width,int height,Count count,Secondary secondary,Primary primary,const Sprites& sprites) {
        if (width<=0 || height<=0 || (!sprites.empty() && sprites.size()!=std::size_t(width)))
            throw std::invalid_argument("Invalid indexed column dimensions");
        clear();
        height_ = height;
        for (int x=0;x<width;++x) {
            const std::size_t n=count(x);
            for (std::size_t i=0;i<n;++i) append(secondary(x,i));
            append(primary(x));
            if (!sprites.empty()) {
                const auto& column=sprites[x];
                for (const auto& span:column) {
                    if (!visible(span,256)) continue;
                    batch_.spans.push_back(span);
                    bindings_.push_back(paletteBinding);
                }
            }
            batch_.endColumn();
        }
    }
    template<class Visit>
    void visit(Visit consume) const {
        for (std::size_t x=0;x<batch_.columns.size();++x) {
            const auto range=batch_.columns[x];
            for (std::size_t i=range.first;i<std::size_t(range.first)+range.count;++i) {
                const auto source=bindings_[i];
                consume(int(x),source==paletteBinding ? nullptr : &sources_[source],batch_.spans[i]);
            }
        }
    }
    bool compose(RenderWorkers& workers,const std::array<std::uint32_t,256>& palette,
                 std::vector<std::uint32_t>& pixels) {
        colors_.assign(palette.begin(),palette.end());
        offsets_.clear();
        for (const auto& source:sources_) {
            if (colors_.size()>UINT32_MAX-unsigned(source.count)) return false;
            offsets_.push_back(static_cast<unsigned>(colors_.size()));
            colors_.resize(colors_.size()+source.count);
            IndexedMaterial{source.indices,source.count,1,palette.data(),source.translation}
                .write(colors_.data()+offsets_.back(),source.count);
            if (source.emission)
                for (int i = 0; i < source.count; ++i)
                    if (source.emission[i]) colors_[offsets_.back() + i] = palette[source.indices[i]];
        }
        placed_=batch_.spans;
        for (std::size_t i=0;i<placed_.size();++i)
            if (bindings_[i]!=paletteBinding) placed_[i].offset+=offsets_[bindings_[i]];
        return workers.composeVerticalSpans(pixels,int(batch_.columns.size()),height_,batch_.columns.data(),
                                            placed_.data(),placed_.size(),colors_.data(),colors_.size());
    }
private:
    // Validate against the selected material, not the aggregate CPU atlas.
    // In particular a sprite may only address the first 256 palette entries.
    bool visible(const VerticalSpan& span,int count) const {
        if (span.divisor<=0 || span.end<span.begin) throw std::invalid_argument("Invalid indexed span");
        const int begin=std::max(0,span.begin),end=std::min(height_,span.end);
        if (begin>=end) return false;
        if (!span_detail::samplesFit(span, begin, end, std::size_t(count)))
            throw std::out_of_range("Column sample outside source");
        return true;
    }
    void append(const std::optional<IndexedColumnSurface>& surface) {
        if (!surface) return;
        const auto& s=*surface;
        if (!s.samples.indices || s.samples.count<=0) throw std::invalid_argument("Invalid column sample range");
        const auto first=batch_.spans.size();
        // An opaque source column can skip splitting even under a keyed
        // policy. Bound the preflight scan to one viewport column.
        const bool split=s.maskZero && (s.samples.count>height_ ||
            std::memchr(s.samples.indices,0,s.samples.count));
        const auto appendSpan=[&](VerticalSpan span) {
            if (!visible(span,s.samples.count)) return;
            if (s.maskZero) {
                span.begin=std::max(0,span.begin);
                span.end=std::min(height_,span.end);
            }
            if (span.light.modulates() && span.light.emits() && s.samples.emission) {
                const auto emits = [&](auto n) { return s.samples.emission[span.offset + n] != 0; };
                appendMaskedSpan(batch_.spans, span, 0, height_, [&](auto n) {
                    return !emits(n) && (!split || s.samples.indices[span.offset + n]);
                });
                // Keep the source index and use unit gain only for the lit region.
                span.light = {IndexedRadiance::unit, IndexedRadiance::unit};
                span.light.enableEmission();
                appendMaskedSpan(batch_.spans, span, 0, height_, [&](auto n) {
                    return emits(n) && (!split || s.samples.indices[span.offset + n]);
                });
            } else if (split)
                appendMaskedSpan(batch_.spans,span,span.begin,span.end,
                                 [&](auto n){return s.samples.indices[span.offset+n]!=0;});
            else batch_.spans.push_back(span);
        };
        appendSpan(s.upper);
        if (s.lower) appendSpan(*s.lower);
        for (const auto& span : s.extra)
            if (span.begin < span.end) appendSpan(span);
        if (batch_.spans.size()!=first) {
            bindings_.insert(bindings_.end(),batch_.spans.size()-first,sources_.size());
            sources_.push_back(s.samples);
        }
    }
    static constexpr std::size_t paletteBinding=std::size_t(-1);
    int height_{};
    SpanBatch batch_;
    std::vector<ColumnSamples> sources_;
    std::vector<std::size_t> bindings_;
    std::vector<std::uint32_t> colors_;
    std::vector<unsigned> offsets_;
    std::vector<VerticalSpan> placed_;
};
}
