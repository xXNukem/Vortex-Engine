#pragma once

#include "vortex/render/first_person/sprites/sprite_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace vortex::sprites {

// Frame-local slot leases for changing indexed images. The caller keeps a
// Handle per immutable source/palette combination and chooses draw order.
// Call beginFrame only after the previous draw returned. Resolve all images
// before lending bank() to the renderer. Serialize access. See scene_resources.cpp.
class IndexedImageCache {
public:
    class Handle {
        friend class IndexedImageCache;
        std::size_t index{};
        std::uint64_t token{};
    };

    IndexedImageCache() = default;
    IndexedImageCache(const IndexedImageCache&) = delete;
    IndexedImageCache& operator=(const IndexedImageCache&) = delete;

    const Bank& bank() const { return bank_; }
    void beginFrame() { ++frame_; }
    void clear() {
        bank_.images.clear();
        bank_.version.invalidate();
        slots_.clear();
        frame_ = 1;
    }

    // Returned indices remain valid through this draw. A stale handle is a
    // miss, even across clear() or caches. On a miss, load() supplies one
    // borrowed IndexedImageSource valid until resolve returns. Decode errors
    // leave existing slots intact for retry. Units are physical image pixels.
    template<class Load>
    std::size_t resolve(Handle& handle, const std::array<Rgb,256>& palette, Load load) {
        if (handle.index < slots_.size() && slots_[handle.index].token == handle.token) {
            slots_[handle.index].used = frame_;
            return handle.index;
        }
        const IndexedImageSource src = load();
        const int width = src.outputWidth ? src.outputWidth : src.pixels.width;
        const int height = src.outputHeight ? src.outputHeight : src.pixels.height;
        std::size_t index = slots_.size();
        auto oldest = frame_;
        for (std::size_t i = 0; i < slots_.size(); ++i) {
            const auto& texture = bank_.images[i].texture;
            if (slots_[i].used < oldest && texture.width == width && texture.height == height) {
                oldest = slots_[i].used;
                index = i;
            }
        }
        if (index == slots_.size()) {
            if (slots_.capacity() == index) slots_.reserve(2 * index + 1);
            bank_.appendIndexed(std::array{src}, [](const auto& image, auto) { return image; }, &palette);
            slots_.emplace_back();
        } else {
            Image image{};
            image.anchorX = src.anchorX;
            image.anchorY = src.anchorY;
            image.texture = src.pixels.expand(palette, width, height, &image.indices);
            bank_.editImage(index) = std::move(image);
        }
        handle.index = index;
        handle.token = bank_.version.value;
        slots_[index] = {frame_, handle.token};
        return index;
    }

private:
    struct Slot { std::uint64_t used, token; };
    Bank bank_;
    std::vector<Slot> slots_;
    std::uint64_t frame_ = 1;
};
} // namespace vortex::sprites
