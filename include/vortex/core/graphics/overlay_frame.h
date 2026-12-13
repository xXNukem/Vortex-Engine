#pragma once

#include <vortex/core/graphics/overlay_layout.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex {

// Row anchors in logical columns. Each panel row has a packed RGBA pair
// for its left and right extension. Rebuild when the source art changes.
// See overlay_frame.cpp and scene_residency.cpp for CPU and GPU examples.
struct OverlayBorder {
    std::vector<int> margins;
    std::vector<std::uint32_t> edges;

    template<class Margin,class Edge>
    static OverlayBorder sample(int viewRows,int logicalRows,Margin margin,Edge edge) {
        if (viewRows<1 || logicalRows<viewRows) throw std::invalid_argument("Invalid overlay rows");
        OverlayBorder result;
        result.margins.reserve(viewRows);
        for (int y=0;y<viewRows;++y) result.margins.push_back(margin(y));
        for (int y=0;y<logicalRows-viewRows;++y) {
            result.edges.push_back(edge(y,false));
            result.edges.push_back(edge(y,true));
        }
        return result;
    }
    bool fits(const OverlayLayout& layout) const {
        return layout.valid() && margins.size()==std::size_t(layout.viewRows) &&
            edges.size()==2*std::size_t(layout.logicalRows-layout.viewRows);
    }
};

// Select the unmodified world, a captured logical frame at native size, or
// compose into caller scratch. Return a borrowed buffer, null on invalid
// dimensions or border. Scratch must be distinct from both inputs. Without
// a border all columns are centered, with zero outside the bottom panel.
inline const std::vector<std::uint32_t>* resolveOverlay(const OverlayLayout& layout,
        const std::vector<std::uint32_t>& world,const std::vector<std::uint32_t>* overlay,
        std::vector<std::uint32_t>& scratch,OverlayKey key,const OverlayBorder* border=nullptr,
        OverlayCoordinates* mapping=nullptr) {
    if (!layout.valid() || &world==&scratch || overlay==&scratch) return nullptr;
    const auto& inset=layout.insetWorld;
    const auto size=inset.zoom ? std::uint64_t(inset.width)*inset.height :
                                 std::uint64_t(layout.width)*layout.height;
    if (size!=world.size()) return nullptr;
    if (!overlay && !inset.zoom) return &world;
    if (!overlay || overlay->size()!=std::uint64_t(layout.logicalWidth)*layout.logicalRows ||
        (border && !border->fits(layout))) return nullptr;
    if (key==OverlayKey::capturedWorld && !inset.zoom &&
        layout.width==layout.logicalWidth && layout.height==layout.viewRows) return overlay;
    if (layout.rows()<1 || std::size_t(layout.width)>scratch.max_size()/layout.rows()) return nullptr;
    scratch.resize(std::size_t(layout.width)*layout.rows());
    if (!composeOverlay(layout,world,*overlay,scratch,[&](int row) {
            return border ? border->margins[row] : 0;
        },[&](int row,bool right) {
            return border ? border->edges[std::size_t(row)*2+right] : 0u;
        },mapping,key)) return nullptr;
    return &scratch;
}

// CPU publication. Keep the coordinate mapping and scratch for this view.
// Apply optional channel tables after composition, preserving the inputs.
// The result aliases an input or is valid until the next compose. Do not
// supply the composer's own scratch as input. All operations are synchronous.
class OverlayComposer {
public:
    using Pixels=std::vector<std::uint32_t>;
    const Pixels* compose(const OverlayLayout& layout,const Pixels& world,const Pixels* overlay,
                          OverlayKey key=OverlayKey::zero,const OverlayBorder* border=nullptr,
                          const ChannelTables* channels=nullptr) {
        const auto* result=resolveOverlay(layout,world,overlay,scratch_,key,border,&mapping_);
        if (!result || !channels) return result;
        scratch_.resize(result->size());
        applyChannelTables(result->data(),scratch_.data(),result->size(),*channels);
        return &scratch_;
    }
private:
    Pixels scratch_;
    OverlayCoordinates mapping_;
};

struct OverlayRequest {
    OverlayLayout layout{};
    // nullopt for world only. zero lets the world remain resident on a
    // device. capturedWorld samples the CPU world before the HUD pass.
    std::optional<OverlayKey> key=OverlayKey::zero;
    bool freeze{}; // Reuse the last world and base for a modal overlay.
    int zoom{};    // Zero for layout scale, otherwise captureOverlay's zoom.

    // Retain a world without any logical image. Useful when the HUD has
    // its own lifecycle, e.g. a separate indexed display.
    static OverlayRequest worldOnly(int width,int height,bool freeze=false) {
        return {{width,height,width,height,height,false},std::nullopt,freeze};
    }
};

// Retain one world and logical overlay per view. Paint in order. With freeze
// enabled, keep the last base and always repaint the modal layer from it,
// even across repeated draws. A first frozen draw renders the missing base.
// Changing layout, key or capture zoom discards the snapshot. Call invalidate
// on a scene or device change. The caller retains any GPU world texture.
//
// All callbacks run synchronously, return success and borrow their outputs
// exclusively. render can resize world() or draw to a resident target. base
// and modal receive exactly logicalWidth*logicalRows words (0xRRGGBBAA).
// Before base, clear all uncaptured pixels. Both painters are optional
// and are skipped for worldOnly, including during a freeze.
// Invalid layout or false from a callback returns false. Exceptions propagate.
// Failed draws invalidate the frame; retry renders a fresh base.
class OverlayFrame {
    struct NoPaint {
        bool operator()(std::vector<std::uint32_t>&) const { return true; }
    };
public:
    using Pixels=std::vector<std::uint32_t>;
    void invalidate() { ready_=frozen_=retained_=false; }
    bool retainedBase() const { return retained_; }
    bool ready() const { return ready_; }
    const OverlayRequest& request() const { return request_; }
    const Pixels& world() const { return world_; }
    const Pixels& image() const { return image_; }

    // Replace the logical image outside the overlay cycle, e.g. for a movie.
    // The full-screen frame is ineligible as a base for the next modal draw.
    Pixels& canvas(int width,int height) {
        if (width<1 || height<1 || std::size_t(width)>image_.max_size()/height)
            throw std::invalid_argument("Invalid full-screen dimensions");
        invalidate();
        image_.resize(std::size_t(width)*height);
        return image_;
    }

    template<class World,class Base=NoPaint,class Modal=NoPaint>
    bool draw(OverlayRequest next,World render,Base base={},Modal modal={}) {
        const auto& layout=next.layout;
        const bool captured=next.key==OverlayKey::capturedWorld;
        const bool retain=next.freeze && ready_ && request_.layout==layout &&
                          next.key==request_.key && (!captured || next.zoom==request_.zoom);
        const bool restore=retain && frozen_;
        invalidate();
        if (!layout.valid() || next.zoom<0 || (captured && layout.insetWorld.zoom) ||
            (!next.key && layout.insetWorld.zoom) ||
            std::size_t(layout.logicalWidth)>image_.max_size()/layout.logicalRows) return false;
        request_=next;
        const auto size=std::size_t(layout.logicalWidth)*layout.logicalRows;
        if (!retain) {
            if (!render(world_)) return false;
            if (next.key) {
                image_.assign(size,0);
                if (captured && !captureOverlay(layout,world_,image_,next.zoom)) return false;
                if (!base(image_) || image_.size()!=size) return false;
            } else image_.clear();
        }
        if (next.freeze && next.key) {
            if (restore) image_=snapshot_;
            else snapshot_=image_;
            if (!modal(image_) || image_.size()!=size) return false;
            frozen_=true;
        }
        retained_=retain;
        ready_=true;
        return true;
    }
private:
    OverlayRequest request_{};
    bool ready_{},frozen_{},retained_{};
    Pixels world_,image_,snapshot_;
};
}
