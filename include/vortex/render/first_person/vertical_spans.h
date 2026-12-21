#pragma once
#include "vortex/core/graphics/indexed_radiance.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vortex::first_person {
// Packed RGBA samples from atlas[offset + (phase + (y-origin)*step)/divisor].
// Write bounds are half-open. The numerator must be nonnegative for visible
// rows. Signed step supports sampling in either direction. Divisor is positive.
struct VerticalSpan {
    int begin, end, origin, phase, step, divisor;
    std::uint32_t offset;
    SpanLight light{};
};

struct ColumnSpans {
    std::uint32_t first, count;
};

inline std::int64_t spanNumerator(const VerticalSpan& s,int row) {
    return s.phase+(std::int64_t(row)-s.origin)*s.step;
}

namespace span_detail {
// The caller has clipped a nonempty interval and checked the divisor.
// The two endpoints bound every sample, including for a negative step.
inline bool samplesFit(const VerticalSpan& span, int begin, int end, std::uint64_t count) {
    if (span.offset >= count) return false;
    const auto first = spanNumerator(span, begin);
    const auto last = spanNumerator(span, end - 1);
    if (std::min(first, last) < 0) return false;
    const auto maximum = std::uint64_t(std::max(first, last));
    const auto available = count - span.offset;
    const auto divisor = std::uint64_t(span.divisor);
    // Keep the division out of indexed column preparation. Only a wide
    // CPU atlas can exceed the range of this product.
    if (available <= UINT32_MAX) return maximum < available * divisor;
    return maximum / divisor < available;
}
}

// Append opaque subintervals of a valid prepared span. Predicate receives
// the relative source index. Clipping never changes the sampling origin.
template<class Opaque>
void appendMaskedSpan(std::vector<VerticalSpan>& output,VerticalSpan span,
                      int first,int past,Opaque opaque) {
    const int end=std::min(past,span.end);
    int begin=std::max(first,span.begin);
    const auto append=[&](int limit) {
        auto part=span;
        part.begin=begin;
        part.end=limit;
        if (span.light.first!=span.light.last) {
            const auto length=unsigned(span.end)-unsigned(span.begin);
            part.light={span.light.sample(unsigned(begin)-unsigned(span.begin),length),
                        span.light.sample(unsigned(limit)-1-unsigned(span.begin),length)};
        }
        if (span.light.emits()) part.light.enableEmission();
        output.push_back(part);
    };
    for(int y=begin;y<end;++y) {
        if(opaque(spanNumerator(span,y)/span.divisor)) continue;
        if(begin<y) append(y);
        begin=y+1;
    }
    if(begin<end) append(end);
}
struct SampleRun { int begin,end,source; };
// Input is indexed relative to first. Boundary selects mandatory breaks even
// between equal samples. Reuse output storage between calls.
template<class Boundary>
void sampleRuns(std::vector<SampleRun>& output,int first,const std::vector<int>& samples,Boundary boundary) {
    output.clear();
    for(std::size_t i=0;i<samples.size();++i) {
        const int row=first+static_cast<int>(i);
        if(output.empty() || output.back().source!=samples[i] || boundary(row))
            output.push_back({row,row+1,samples[i]});
        else output.back().end=row+1;
    }
}
// Merge adjacent constant samples within one caller-selected column/layer.
inline void appendConstantRun(std::vector<VerticalSpan>& spans,int begin,int end,std::uint32_t sample,std::uint32_t gain=0) {
    if(begin>=end) return;
    if(!spans.empty() && spans.back().step==0 && spans.back().phase==0 &&
       spans.back().light.first==gain && spans.back().offset==sample && spans.back().end==begin) spans.back().end=end;
    else spans.push_back({begin,end,0,0,0,1,sample,{gain,gain}});
}
// Append one parity of alternating logical rows in a clipped physical interval.
// begin/end are nonnegative framebuffer bounds, scale is positive, parity is 0 or 1.
// Caller owns the output and selects the horizontal or temporal pattern phase.
inline void appendStippledColumn(std::vector<VerticalSpan>& spans, int begin, int end,
                                 int scale, int parity, std::uint32_t sample) {
    for (int row = begin; row < end;) {
        const int past = row + std::min(end - row, scale - row % scale);
        if ((row / scale & 1) == parity) appendConstantRun(spans, row, past, sample);
        row = past;
    }
}
// Append columns in screen order. reset retains capacity for the next frame.
struct SpanBatch {
    std::vector<VerticalSpan> spans;
    std::vector<ColumnSpans> columns;
    void reset() { spans.clear();columns.clear(); }
    void endColumn() {
        const auto first=columns.empty()?0u:columns.back().first+columns.back().count;
        columns.push_back({first,std::uint32_t(spans.size()-first)});
    }
    void appendColumn(const std::vector<VerticalSpan>& source) {
        spans.insert(spans.end(),source.begin(),source.end());
        endColumn();
    }
};
}
