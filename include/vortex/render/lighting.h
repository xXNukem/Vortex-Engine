#pragma once
#include "vortex/core/graphics/light.h"
#include "vortex/render/first_person/perspective.h"
#include "vortex/core/graphics/indexed_light_grid.h"
#include <array>
#include <memory>

namespace vortex::lighting {
enum class Mode { Normal, Energy, Visibility, Pending };
struct Surface {
    Response response;
    std::optional<Color> ambient;
    bool billboard = false; // use fixed centre, never cast a rotating silhouette
    // Axis-aligned XY receivers with opaque vertical partitions. Exclude
    // probes whose bilinear footprint straddles a partition.
    bool guardXY = false;
};
struct Settings {
    Color ambient{.16f, .16f, .2f};
    double spacing = 4; // world units between probes
    double attenuation = 1;
    Mode mode{};
    std::size_t cacheBytes = 128u << 20;
    std::size_t work = 0; // zero finishes synchronously, otherwise limit new rays per update
    std::uint64_t isolate = 0;
    // Optional identity of the static batch, including policies and atlas masks.
    // Leave empty to rebuild its spatial index on every scene change.
    std::optional<std::uint64_t> fixedRevision;
    const Environment* environment{};
    bool indirectOnly{}, occlusionOnly{};
    // Reserve all receiver probes even in darkness for incremental source motion.
    bool stableLayout{};
};
struct Statistics {
    std::size_t rays{}, hits{}, misses{}, pending{}, bytes{}, influencing{}, transferred{};
};
// Packed per-quad map shared with Perspective. Serialized update and submission.
// Borrow until the next update. Changes are word intervals [start,end).
struct Map {
    struct Range {
        std::size_t start, end;
    };
    std::vector<std::uint32_t> words;
    std::vector<Range> changes;
    std::uint64_t revision{};
    bool energyOnly{};
    // Probe columns and rows of a published face, valid until the next update.
    std::array<unsigned, 2> dimensions(std::size_t face) const {
        const auto size = words[2 * face + 1];
        return {size & 65535u, size >> 16};
    }
    // Sample a published face at normalized receiver coordinates. Returns
    // packed 0xRRGGBB gain for IndexedRadiance. Same lifetime as shade().
    std::uint32_t radiance(std::size_t face, double u, double v) const {
        if (words[2*face+1]==0x10001) return words[words[2*face]]>>8;
        return shade(face,u,v,0xffffffffu)>>8;
    }
    std::uint32_t shade(std::size_t face, double u, double v, std::uint32_t rgba) const;
};
// Synchronous local coefficients, immutable during draw. Inputs borrowed for
// update only. Order is fixed then moving. Surface policy, if supplied, is by
// tag. Bump scene on any geometry, mask, catalog or policy change. No global
// source cap. See docs/lighting.md and tests/vortex/lighting.cpp.
class Field {
public:
    Field();
    ~Field();
    Field(Field&&) noexcept;
    Field& operator=(Field&&) noexcept;
    void update(const perspective::Batch& fixed, const perspective::Batch& moving,
                const perspective::Catalog&, const std::vector<Surface>&, std::uint64_t scene,
                const std::vector<Light>&, double seconds, const Settings&,
                first_person::RenderWorkers* = nullptr);
    // Snapshot the prepared inputs at one height for intensity-only engines.
    // Pitch in world units. The supplied atlas must match the preceding update.
    // Optional conversion to native rendering units (including reflected Y).
    IndexedLightField slice(const perspective::Catalog&, double z, double pitch, double units = 1,
                            bool invertY = false, first_person::RenderWorkers* = nullptr) const;
    // Visibility on the same prepared scene, ignoring camera-facing billboards.
    Color throughput(Vector from, Vector to, const perspective::Catalog&) const;
    bool visible(Vector from, Vector to, const perspective::Catalog&) const;
    // RGB at an arbitrary world point. Reuses the last successful publication
    // and its atlas. Concurrent reads are allowed between serialized updates.
    Color sample(Vector position, const perspective::Catalog&) const;
    const Map& map() const;
    const Statistics& stats() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};
// Reference point queries, including tinted transmission. Use atlas masks
// and CCW winding as for trace. A two-sided panel submits two opposing faces.
Color transmission(Vector from, Vector to, const perspective::Batch&, const perspective::Catalog&,
                   const std::vector<Surface>& surfaces = {});
double weight(const Geometry&, Vector target, double attenuation = 1);
}
