#pragma once
#include <vortex/core/graphics/overlay_frame.h>
#include <SDL3/SDL_gpu.h>

#include <memory>
#include <vector>

namespace vortex::gpu {
// In the overlay, zero preserves the world sample. A configurable second key
// may select a color by the sum of quantized world RGB channels. The optional
// three channel tables transform the final color. All inputs are borrowed.
struct OverlayLayers {
    const std::vector<Uint32>* pixels{};
    const std::vector<Uint32>* edgeColors{}; // left/right per extension row
    const ChannelTables* channels{};
    const std::vector<Uint32>* backdrop{};
    Uint32 backdropKey{},channelMaximum{};
    bool logicalTarget{}; // render directly at the overlay's logical resolution
    bool indexedLight{}; // Internal indexed RGB gain encoding, see lighting.md.
    bool indexedExposure{}; // Optional modulation of indexed material colour.
};
class OverlayPass {
public:
    explicit OverlayPass(SDL_GPUDevice*);
    ~OverlayPass();
    bool initialize();
    // Off-screen counterpart of composeOverlay. Own and reuse the distinct
    // output texture and zero margins, resizing on layout changes. The device
    // outlives this pass. Returned RGBA texture is borrowed until the next
    // successful resize or destruction. Failure returns null with SDL error.
    SDL_GPUTexture* compose(SDL_GPUTexture* source,const OverlayLayout&,const OverlayLayers&);
    // Provide the logical row anchors and both panel edges together.
    // An absent border uses zero margins. Explicit edgeColors in layers
    // override the border colors for this call. No data are retained.
    bool drawLayers(SDL_GPUTexture* source,SDL_GPUTexture* target,const OverlayLayout&,
                    OverlayLayers layers,const OverlayBorder* border=nullptr);
    // Serialized on the device thread. Source and target must be distinct.
    // With layout.insetWorld enabled, source has the inset dimensions and zero
    // passes the source through. Use direct colors and a physical target.
    // The target matches physical width and total rows (world height with no
    // overlay), or logicalWidth x logicalRows for a logical target.
    bool draw(SDL_GPUTexture* source,SDL_GPUTexture* target,const OverlayLayout&,
              const std::vector<int>& rowMargins,const OverlayLayers&);
private:
    struct State;
    std::unique_ptr<State> state_;
};
}
