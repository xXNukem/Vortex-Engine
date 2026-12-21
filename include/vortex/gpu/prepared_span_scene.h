#pragma once
#include <vortex/core/graphics/indexed_radiance.h>

#include <vortex/core/graphics/indexed_material.h>
#include <vortex/gpu/materials.h>
#include <vortex/gpu/overlay_pass.h>
#include <vortex/render/first_person/indexed_columns.h>
#include <vortex/render/first_person/planes/grid_planes.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <variant>
#include <vector>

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
    SpanLight light{};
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
    // Same device-thread contract. A nonzero count guarantees unchanged
    // samples outside [first,first+count) since the last successful call.
    // Always supply the whole catalog. Layout or alias changes may require
    // a full replacement. See pairedTiles in tests/vortex/scene_residency.cpp.
    bool replaceMaterials(const std::vector<SpanMaterial>& sources,MaterialHandle first,std::size_t count);
    // Clears submitted work and retains vector capacity. Coordinates and
    // bounds are physical pixels, with half-open intervals on both axes.
    bool beginFrame(int width, int height);
    std::vector<MaterialRowSpan>& row(int y) { return rows_.at(y); }
    // Append one physical horizontal interval above and below the horizon.
    // Parallel workers may append intervals for distinct row pairs.
    void appendGridPlane(int horizon,const first_person::GridPlaneInterval& span,
                         MaterialHandle floor,MaterialHandle ceiling,std::optional<MaterialHandle> sky) {
        row(horizon-1-span.row).push_back({span.begin,span.end,span.begin,ceiling,sky,span.uv,span.skyUV,span.ceilingLight});
        row(horizon+span.row).push_back({span.begin,span.end,span.begin,floor,{},span.uv,{},span.floorLight});
    }
    // Append in painter order for each column. Span offset is relative to
    // its chosen block. The entire visible sampling range must fit the block.
    void appendColumnSpan(int x, MaterialHandle block, first_person::VerticalSpan span);
    // Replay the portable column frame after horizontal spans. resolve maps
    // each logical material handle to a resident block; paletteBlock indexes
    // the 256 colors used by sprite spans. Inputs are borrowed for this call.
    template<class Resolve>
    void appendColumns(const first_person::IndexedColumns& frame,MaterialHandle paletteBlock,Resolve resolve) {
        frame.visit([&](int x,const first_person::ColumnSamples* source,first_person::VerticalSpan span) {
            if (source) {
                if (span.offset>UINT32_MAX-source->offset) throw std::out_of_range("Column sample offset");
                span.offset+=source->offset;
            }
            appendColumnSpan(x,source ? resolve(source->handle) : paletteBlock,span);
        });
    }
    // Replace the column part of a frame, retaining its prepared plane rows.
    // Retry with a corrected frame after a decoder or range error.
    template<class Resolve>
    void setColumns(const first_person::IndexedColumns& frame,MaterialHandle paletteBlock,Resolve resolve) {
        for (auto& column:columns_) column.clear();
        try { appendColumns(frame,paletteBlock,resolve); }
        catch (...) {
            for (auto& column:columns_) column.clear();
            throw;
        }
    }
    // Joins no workers. All writers must have finished. Clears the target
    // to opaque black. Leaves frame descriptors intact for retry or replay.
    // Reuses instance data for passes whose dimensions and input match the
    // previous successful submission. Material replacement invalidates both.
    bool submit(SDL_GPUTexture* target);
    // Submit grayscale index samples then resolve the borrowed 256-entry RGBA
    // palette to target. The intermediate target is resident until resize or
    // destruction. Device-thread only, like submit(); failed draws may be retried.
    // Opaque output uses the palette RGB channels. See tests/vortex/scene_residency.cpp.
    bool submitIndexed(SDL_GPUTexture* target,const std::array<std::uint32_t,256>& palette);
    bool resolveIndexed(SDL_GPUTexture* target,const std::array<std::uint32_t,256>& palette, bool exposure);
private:
    friend class IndexedGridScene;
    std::vector<std::int32_t> skyColumns_;
    struct Region { PlaneTile tile{}; Uint32 base{}, count{}; };
    struct BlockSpan { MaterialHandle block; first_person::VerticalSpan span; };
    struct ReleaseTexture {
        SDL_GPUDevice* device;
        void operator()(SDL_GPUTexture* texture) const { SDL_ReleaseGPUTexture(device,texture); }
    };
    SDL_GPUDevice* device_;
    std::unique_ptr<SDL_GPUTexture,ReleaseTexture> indexTarget_{nullptr,ReleaseTexture{device_}};
    std::unique_ptr<OverlayPass> resolve_;
    int indexWidth_{},indexHeight_{};
    std::vector<int> margins_;
    std::unique_ptr<Planes> planes_;
    std::unique_ptr<Walls> walls_;
    std::unique_ptr<Materials> atlas_;
    std::vector<Region> regions_;
    Uint32 atlasWidth_{};
    bool updateSamples(const std::vector<SpanMaterial>&,const std::vector<bool>& shared,
                       MaterialHandle first,MaterialHandle end);
    std::vector<std::vector<MaterialRowSpan>> rows_;
    std::vector<std::vector<BlockSpan>> columns_;
    std::vector<HorizontalSpan> horizontal_;
    first_person::SpanBatch batch_;
    // Inputs associated with the last successfully submitted instance buffers.
    std::vector<std::int32_t> residentSky_;
    bool skyUploaded_{};
    std::vector<HorizontalSpan> residentRows_;
    first_person::SpanBatch residentColumns_;
    bool rowsUploaded_{},columnsUploaded_{};
    int residentWidth_{},residentHeight_{};
};
}
