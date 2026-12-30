#pragma once

#include "../worker_pool.h"
#include "planes/region_scratch.h"
#include "vortex/render/first_person/render_workers.h"

#include <atomic>
#include <optional>
#include <vector>

namespace vortex::first_person {
// Same validated view and per-thread grid scratch as the CPU draw.
bool visitWallRange(const View&, ColumnVisitor, void*, int begin, int end);
}

namespace vortex::detail {
// Borrow the existing synchronous pool. No device or application state.
struct RegionalWork {
    explicit RegionalWork(first_person::RenderWorkers& workers) : pool(workers.pool_.get()) {}
    WorkerPool* pool;
    struct Line {
        std::optional<planes::Row> projection;
        std::vector<planes::RegionInterval> intervals;
    };
    std::vector<Line> rows;
    std::vector<planes::RegionScratch> lanes;

    // Interleave expensive near-horizon rays. The caller consumes completed
    // lines in screen order and ignores the central horizon on odd heights.
    bool project(const CameraPose& camera, const planes::Projection& p, const planes::RegionSet& geometry) {
        const int count = int(pool->threadCount());
        lanes.resize(count);
        rows.resize(p.height);
        std::atomic<bool> valid{true};
        forRanges(pool, count, 1, [&](std::size_t first, std::size_t past) {
            for (auto lane = first; lane < past; ++lane) {
                for (int y = int(lane); y < p.height; y += count) {
                    if (p.height % 2 && y == p.height / 2) continue;
                    auto& line = rows[y];
                    line.projection = planes::projectRow(camera, p, y);
                    if (!line.projection ||
                        !lanes[lane].intervals(geometry, *line.projection, p.width, line.intervals))
                        valid = false;
                }
            }
        });
        return valid;
    }
};
}
