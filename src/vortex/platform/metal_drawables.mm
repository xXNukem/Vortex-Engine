#include "vortex/platform/sdl_presentation.h"

#import <QuartzCore/CAMetalLayer.h>

namespace vortex::presentation {

void setMetalDrawableCount(SDL_Renderer* renderer,unsigned count)
{
    if (@available(macOS 10.13.2, *)) {
        auto* layer = (__bridge CAMetalLayer*)SDL_GetRenderMetalLayer(renderer);
        if (layer && count>=2 && count<=3 && layer.maximumDrawableCount != count) {
            // In a fullscreen Space, three drawables can pace acquisition to
            // refresh with VSync off. Set the pool before the first present.
            layer.maximumDrawableCount = count;
        }
    }
}

} // namespace vortex::presentation
