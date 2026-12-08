#pragma once

#include <vortex/core/graphics/indexed_material.h>
#include <vortex/gpu/materials.h>
#include <optional>
#include <variant>

namespace vortex::gpu {
// Tiles repeat in two dimensions. Blocks are addressed by a linear pixel offset.
struct IndexedTile { IndexedMaterial image; };
struct IndexedBlock { IndexedMaterial image; };
struct ColorBlock { const std::uint32_t* pixels; std::size_t count; };
// A missing entry reserves its handle. Drawing with that handle fails.
using SpanMaterial = std::variant<std::monostate, IndexedTile, IndexedBlock, ColorBlock>;
using MaterialHandle = std::size_t;
// UV is signed 16.16 at origin. Primary alpha zero selects the alternate
// tile if present. Use an opaque palette for source-index-only keying.
struct MaterialRowSpan {
    int begin, end, origin;
    MaterialHandle material;
    std::optional<MaterialHandle> alternate;
    HorizontalUV uv, alternateUV;
};

// Prepared horizontal spans followed by ordered vertical spans on an
// R8G8B8A8_UNORM target matching the frame dimensions. The device and target are borrowed. All operations run on the device
// thread except writes to distinct row() vectors between beginFrame and submit.
class PreparedSpanScene {
public:
    explicit PreparedSpanScene(SDL_GPUDevice* device) : device_(device) {}
    // Source memory is borrowed until return. Call again after edits. On
    // failure the old catalog remains resident. Logical handles index sources.
    bool replaceMaterials(const std::vector<SpanMaterial>& sources);
    // Clears submitted work and retains vector capacity. Coordinates and
    // bounds are physical pixels, with half-open intervals on both axes.
    bool beginFrame(int width, int height);
    std::vector<MaterialRowSpan>& row(int y) { return rows_.at(y); }
    // Append in painter order for each column. Span offset is relative to
    // its chosen block. The entire visible sampling range must fit the block.
    void appendColumnSpan(int x, MaterialHandle block, first_person::VerticalSpan span);
    // Joins no workers. All writers must have finished. Clears the target
    // to opaque black. Leaves frame descriptors intact for retry or replay.
    // Reuses instance data for passes whose dimensions and input match the
    // previous successful submission. Material replacement invalidates both.
    bool submit(SDL_GPUTexture* target);
private:
    struct Region { PlaneTile tile{}; Uint32 base{}, count{}; };
    struct BlockSpan { MaterialHandle block; first_person::VerticalSpan span; };
    SDL_GPUDevice* device_;
    std::unique_ptr<Planes> planes_;
    std::unique_ptr<Walls> walls_;
    std::unique_ptr<Materials> atlas_;
    std::vector<Region> regions_;
    std::vector<std::vector<MaterialRowSpan>> rows_;
    std::vector<std::vector<BlockSpan>> columns_;
    std::vector<HorizontalSpan> horizontal_;
    first_person::SpanBatch batch_;
    // Inputs associated with the last successfully submitted instance buffers.
    std::vector<HorizontalSpan> residentRows_;
    first_person::SpanBatch residentColumns_;
    bool rowsUploaded_{},columnsUploaded_{};
    int residentWidth_{},residentHeight_{};
};
}
