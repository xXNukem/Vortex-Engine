#pragma once
#include "vortex/core/graphics/cell_light.h"
#include "vortex/core/graphics/indexed_radiance.h"

#include "vortex/render/first_person/camera_pose.h"
#include "vortex/render/first_person/sprites/sprite_types.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace vortex::first_person { class RayLighting; }

namespace vortex::sprites {

struct Projection {
    int width, height;
    double focal, eyeHeight;
    // Optional immutable upper bound on depth for every row of each column.
    // The array has width entries and is used only with DepthInput::NoNaN.
    const double* columnDepthLimit = nullptr;
    double referenceHeight = 150; // Positive logical height used by maxProjectedPixels.
    // Borrow immutable inputs through return. The field, if supplied,
    // overrides the single light. Neither changes material residency.
    const CellLight* light=nullptr;
    const IndexedLightField* lightField=nullptr;
    // Optional incident RGB for standard full-height scenes. Borrow through draw.
    const first_person::RayLighting* radiance = nullptr;
    // Packed incident RGB above the original intensity byte.
    std::uint32_t gain(const Instance&) const;
    // Incident RGB at three heights in source-row order. Borrow through draw.
    IndexedBillboardLight vertical(const Instance&, const Image&) const;
    SceneLighting lighting() const { return {light,lightField}; }
};

struct Rectangle {
    double left, top, width, height, depth;
};

// NoNaN is valid for buffers initialized with finite depths or infinities.
enum class DepthInput { MayContainNaN, NoNaN };

std::optional<Rectangle> project(const Instance& object, const Image& image,
                               const CameraPose& camera, const Projection& projection);
void render(std::vector<std::uint32_t>& pixels, std::vector<double>& depth,
            const Bank& bank, const std::vector<Instance>& objects,
            const CameraPose& camera, const Projection& projection,
            DepthInput depthInput = DepthInput::MayContainNaN);

} // namespace vortex::sprites
