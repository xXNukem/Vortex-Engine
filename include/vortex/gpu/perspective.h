#pragma once
#include <vortex/render/first_person/perspective.h>
#include <SDL3/SDL_gpu.h>
#include <memory>

namespace vortex::gpu {
// Single device thread. Keep the device alive and release external target
// views before resize or destruction. Bump each serial when its input changes.
// Synchronous recording, asynchronous submission. On false read SDL_GetError.
// See docs/perspective.md for projection, packing and ownership.
class Perspective {
public:
    explicit Perspective(SDL_GPUDevice*);
    ~Perspective();
    bool render(const perspective::Camera&,const perspective::Catalog&,std::uint64_t catalogRevision,
                const perspective::Batch& fixed,std::uint64_t fixedRevision,
                const perspective::Batch& moving,std::uint64_t motionRevision,perspective::Tint={});
    // Lifetime counters for successfully submitted buffers (excluding patches).
    struct Uploads {
        std::uint64_t catalogs{},geometry{},moving{},bindings{},bindingBytes{};
    };
    Uploads uploads() const;
    SDL_GPUTexture* target() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};
}
