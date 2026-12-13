#pragma once
#include "overlay_layout.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace vortex {
// Logical and physical extents use whole pixels. A missing native extent
// selects integer scaling. Zero dimensions from a display query mean unknown.
struct DisplayExtent {
    int width{},height{};
    bool valid() const { return width>0 && height>0; }
    std::uint64_t area() const { return valid() ? std::uint64_t(width)*height : 0; }
    // Preserve the supplied precision when multiplying device density.
    // Unknown density is 1. Unrepresentable sizes return an empty extent.
    template<class Scale>
    DisplayExtent physical(Scale density) const {
        if (!valid()) return {};
        if (!(density>0)) return *this;
        using Factor=std::conditional_t<std::is_floating_point_v<Scale>,Scale,double>;
        const auto w=std::round(Factor(width)*density),h=std::round(Factor(height)*density);
        constexpr auto max=std::numeric_limits<int>::max();
        if (!(w>=1 && h>=1 && double(w)<=max && double(h)<=max)) return {};
        return {int(w),int(h)};
    }
};
struct CanvasView {
    int width,height; // Physical world pixels, excluding the lower panel.
    int projectionReferenceWidth; // Width before horizontal extension.
    int renderScale;
    bool nativeMax;
};

// One fixed logical canvas, optionally with non-square pixels, an extended
// world view and a lower panel. Configure once, then use modes() for device
// choices, project() for scene resolution and overlay() for CPU/GPU mapping.
// No renderer or window is required. Invalid inputs throw before publication.
struct CanvasProfile {
    int width,viewRows,rows;
    double displayAspect; // Physical width / height of the whole logical frame.
    int maxWidth;         // Maximum extended width at scale one.

    int logicalWidth(double aspect) const {
        validate(aspect);
        return rounded(std::clamp(width*aspect/displayAspect,double(width),double(maxWidth)));
    }
    // Enumerate usable integer multiples 2..limit (1 is the base mode)
    // followed by the physical maximum at an optional fractional scale.
    // The consumer receives native resource dimensions and the native flag.
    template<class Emit>
    void modes(DisplayExtent maximum,double aspect,int limit,Emit emit) const {
        validate(aspect);
        constexpr int max=std::numeric_limits<int>::max();
        if (!maximum.valid() || limit<1 || width>max/limit || rows>max/limit)
            throw std::invalid_argument("Invalid display scale range");
        const auto fit=std::min(double(maximum.height),maximum.width/aspect)/(width/displayAspect);
        const int past=int(std::clamp(fit,1.,double(limit)));
        for (int n=1;n<past;) {
            ++n;
            emit(DisplayExtent{width*n,rows*n},false);
        }
        emit(maximum,true);
    }
    CanvasView project(double aspect,int zoom,DisplayExtent native={}) const {
        const int base=logicalWidth(aspect);
        if (zoom<=0 || (!native.valid() && (native.width || native.height)))
            throw std::invalid_argument("Invalid view scale or native size");
        int w,h;
        if (native.valid()) {
            const double fitted=displayAspect*base/width;
            const double physical=std::min(double(native.width),native.height*fitted);
            h=std::max(viewRows,rounded((physical/fitted)*viewRows/(width/displayAspect)));
            w=std::max(base,rounded(std::min(std::floor(physical),double(base)*h/viewRows)));
        } else {
            w=rounded(double(base)*zoom);
            h=rounded(double(viewRows)*zoom);
        }
        const CanvasView view{w,h,rounded(double(w)*width/base),zoom,native.valid()};
        if (!overlay(view).valid()) throw std::overflow_error("Canvas panel exceeds frame size");
        return view;
    }
    OverlayLayout overlay(const CanvasView& view) const {
        return {view.width,view.height,width,viewRows,rows,view.nativeMax};
    }
private:
    void validate(double aspect) const {
        if (width<=0 || maxWidth<width || viewRows<=0 || viewRows>rows ||
            !(aspect>0 && displayAspect>0) || !std::isfinite(aspect) ||
            !std::isfinite(displayAspect) || !std::isfinite(width/displayAspect) ||
            !std::isfinite(displayAspect*maxWidth))
            throw std::invalid_argument("Invalid logical canvas");
    }
    static int rounded(double value) {
        const double n=std::round(value);
        if (!(n>=0 && n<=std::numeric_limits<int>::max()))
            throw std::overflow_error("Canvas exceeds pixel range");
        return int(n);
    }
};
}
