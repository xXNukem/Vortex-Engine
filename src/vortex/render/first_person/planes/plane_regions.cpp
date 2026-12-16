#include "vortex/render/first_person/planes/plane_regions.h"

#include "region_scratch.h"

#include "vortex/core/geometry/contour.h"
#include "vortex/core/geometry/planar_faces.h"
#include "vortex/core/geometry/planar_subdivision.h"
#include "vortex/core/geometry/polygon.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <new>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

namespace vortex::planes {
namespace {
bool same(Point a, Point b) {
    return a.x == b.x && a.y == b.y;
}

bool disjoint(Point low, Point high, Point otherLow, Point otherHigh) {
    return low.x > otherHigh.x || high.x < otherLow.x || low.y > otherHigh.y || high.y < otherLow.y;
}

struct Edge {
    Point a, b;
};

template<class Boundary>
Edge edge(const Boundary& ring, std::size_t i) {
    return {ring[i], ring[(i + 1) % ring.size()]};
}

RegionError contact(Edge first, Edge second, bool sameWinding) {
    switch (segmentContact(first.a, first.b, second.a, second.b)) {
    case SegmentContact::identical: return sameWinding ? RegionError::overlap : RegionError::none;
    case SegmentContact::reversed: return sameWinding ? RegionError::none : RegionError::overlap;
    case SegmentContact::interiorEndpoint: return RegionError::partialEdge;
    case SegmentContact::crossing: return RegionError::overlap;
    default: return RegionError::none;
    }
}

RegionIssue validate(const Contour& ring, std::size_t index) {
    const auto n = ring.size();
    if (n < 3) return {RegionError::degenerate, index, {}, {}, {}};
    for (std::size_t i = 0; i < n; ++i) {
        const auto [x, y] = ring[i];
        if (!std::isfinite(x) || !std::isfinite(y))
            return {RegionError::nonFinite, index, i, {}, {}};
        if (!validContourCoordinate(x) || !validContourCoordinate(y))
            return {RegionError::numericRange, index, i, {}, {}};
    }
    for (std::size_t i = 0; i < n; ++i) {
        const auto [a, b] = edge(ring, i);
        const auto c = ring[(i + 2) % n];
        if (same(a, b) || (!contourSide(a, b, c) && !inSegmentBounds(a, c, b)))
            return {RegionError::degenerate, index, i, {}, {}};
    }
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 2; j < n; ++j) {
            if (i == 0 && j == n - 1) continue;
            if (same(ring[i], ring[j]) || contact(edge(ring, i), edge(ring, j), true) != RegionError::none)
                return {RegionError::selfContact, index, i, index, j};
        }
    }
    return {};
}

// A simple ring with no backtracking has a strict turn at its leftmost,
// lowest vertex. This gives the area sign even if the shoelace sum cancels.
int winding(const Contour& ring) {
    const auto left = std::min_element(ring.begin(), ring.end(), [](Point a, Point b) {
        return std::tie(a.x, a.y) < std::tie(b.x, b.y);
    });
    const auto i = static_cast<std::size_t>(left - ring.begin());
    return contourSide(i ? ring[i - 1] : ring.back(), *left, ring[(i + 1) % ring.size()]);
}

// After excluding crossings and partial edges, the open part of each edge
// is entirely inside, outside or shared. Vertices alone miss inscribed rings.
std::optional<std::size_t> interiorEdge(const Contour& ring, const Contour& other) {
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const auto [a, b] = edge(ring, i);
        if (classifyContour(other, a, b) == ContourLocation::inside) return i;
    }
    return {};
}

// View one component at a time. A nonzero winding denotes the original single
// implicitly closed ring. Zero denotes a sequence of independently closed rings.
// A simple ring cannot revisit its first vertex before its closing copy.
struct Ring {
    const Point* points;
    std::size_t count;
    std::size_t size() const { return count; }
    Point operator[](std::size_t i) const { return points[i]; }
};

template<class Visit>
void visitRings(const Contour& vertices, int direction, Visit visit) {
    if (direction) {
        visit(Ring{vertices.data(), vertices.size()});
        return;
    }
    for (std::size_t begin = 0; begin < vertices.size();) {
        auto end = begin + 1;
        while (end < vertices.size() && !same(vertices[begin], vertices[end])) ++end;
        visit(Ring{vertices.data() + begin, end - begin});
        begin = end + 1;
    }
}

ContourLocation classifySurface(const Contour& vertices, int direction, Point p, Point toward) {
    bool inside = false, boundary = false;
    visitRings(vertices, direction, [&](Ring ring) {
        const auto location = classifyContour(ring, p, toward);
        if (location == ContourLocation::boundary) boundary = true;
        if (location == ContourLocation::inside) inside = !inside;
    });
    if (boundary) return ContourLocation::boundary;
    return inside ? ContourLocation::inside : ContourLocation::outside;
}

// Verify the published topology without computing intersections or walking
// faces again. Source chains and contact maps are not used by the plane pass.
FaceRegionIssue checkFaces(const PlanarSubdivision& graph, const PlanarFaces& topology) {
    using Error = FaceRegionError;
    const auto& points = graph.vertices;
    const auto& edges = graph.edges;
    const auto& faces = topology.faces;
    if (faces.empty() || !faces.front().outer.empty() || topology.sides.size() != edges.size())
        return {Error::invalidIncidence, {}, {}};
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto p = points[i];
        if (!validContourCoordinate(p.x) || !validContourCoordinate(p.y) ||
            (i && std::tie(points[i - 1].x, points[i - 1].y) >= std::tie(p.x, p.y)))
            return {Error::invalidGeometry, {}, {}};
    }
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const auto& e = edges[i];
        if (e.a >= e.b || e.b >= points.size() ||
            (i && std::tie(edges[i - 1].a, edges[i - 1].b) >= std::tie(e.a, e.b)))
            return {Error::invalidGeometry, {}, i};
        const auto pair = topology.sides[i];
        if (pair.left >= faces.size() || pair.right >= faces.size())
            return {Error::invalidIncidence, {}, i};
    }

    std::vector<unsigned char> used(edges.size());
    std::vector<bool> visited(points.size());
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const auto check = [&](const PlanarBoundary& ring, bool outer) -> FaceRegionIssue {
            if (ring.size() < 3) return {Error::invalidBoundary, i, {}};
            auto first = points.size(), last = first;
            for (const auto use : ring) {
                if (use.edge >= edges.size()) return {Error::invalidBoundary, i, use.edge};
                const auto pair = topology.sides[use.edge];
                const unsigned char bit = use.reversed ? 2 : 1;
                if ((use.reversed ? pair.right : pair.left) != i || (used[use.edge] & bit))
                    return {Error::invalidIncidence, i, use.edge};
                used[use.edge] |= bit;
                const auto& e = edges[use.edge];
                const auto v = use.reversed ? e.b : e.a;
                if (first == points.size()) first = v;
                if (v < first || visited[v] || (last != points.size() && last != v))
                    return {Error::invalidBoundary, i, use.edge};
                visited[v] = true;
                last = use.reversed ? e.a : e.b;
            }
            const auto start = [&](PlanarFragment use) {
                const auto& e = edges[use.edge];
                return use.reversed ? e.b : e.a;
            };
            for (const auto use : ring) visited[start(use)] = false;
            // Core rotates each ring to its lexicographic minimum.
            const int turn = contourSide(points[start(ring.back())], points[first], points[start(ring[1])]);
            if (last != first || turn != (outer ? 1 : -1))
                return {Error::invalidBoundary, i, ring.front().edge};
            return {};
        };
        if (i != PlanarFaces::exterior) {
            const auto issue = check(faces[i].outer, true);
            if (issue.reason != Error::none) return issue;
        }
        for (const auto& ring : faces[i].inner) {
            const auto issue = check(ring, false);
            if (issue.reason != Error::none) return issue;
        }
    }
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const auto pair = topology.sides[i];
        if (used[i] != (pair.left == pair.right ? 0 : 3))
            return {Error::invalidIncidence, {}, i};
    }
    return {};
}
} // namespace

std::size_t RegionSet::Index::bin(double y) const {
    const auto fraction = std::clamp((y-base)/extent,0.,1.);
    return std::min(bins.size()-1,static_cast<std::size_t>(fraction*bins.size()));
}

void RegionSet::publish(std::vector<Region>& next) {
    Index index;
    std::size_t count = 0;
    for (const auto& region : next) count += region.vertices.size();
    if (count >= 512) {
        double low = next.front().low.y, high = next.front().high.y;
        for (const auto& region : next) {
            low = std::min(low,region.low.y);
            high = std::max(high,region.high.y);
        }
        index.base = low;
        index.extent = high-low;
        index.bins.resize(std::min<std::size_t>(256,count/16));
        for (std::size_t i = 0; i < next.size(); ++i) {
            const auto& region = next[i];
            visitRings(region.vertices, region.winding, [&](Ring ring) {
                for (std::size_t j = 0; j < ring.size(); ++j) {
                    auto [a,b] = edge(ring,j);
                    if (std::tie(a.y,a.x) > std::tie(b.y,b.x)) std::swap(a,b);
                    const auto first = index.bin(a.y), last = index.bin(b.y);
                    if (last-first > 8) index.tall.push_back({a,b,i,first});
                    else for (auto k = first; k <= last; ++k)
                        index.bins[k].push_back({a,b,i,first});
                }
            });
        }
    }
    index_ = std::move(index);
    regions_.swap(next);
}

bool RegionSet::replace(const std::vector<Contour>& contours, RegionIssue* issue) {
    const auto fail = [&](RegionIssue error) {
        if (issue) *issue = error;
        return false;
    };
    std::vector<Region> next;
    next.reserve(contours.size());
    for (std::size_t r = 0; r < contours.size(); ++r) {
        const auto& ring = contours[r];
        const auto problem = validate(ring, r);
        if (problem.reason != RegionError::none) return fail(problem);
        const auto bounds = polygonBounds(ring.size(), [&](std::size_t i) { return ring[i]; });
        const int direction = winding(ring);
        if (!direction) return fail({RegionError::degenerate, r, {}, {}, {}});
        for (std::size_t s = 0; s < r; ++s) {
            const auto& other = next[s];
            if (disjoint(bounds.low, bounds.high, other.low, other.high)) continue;
            for (std::size_t i = 0; i < ring.size(); ++i) {
                for (std::size_t j = 0; j < other.vertices.size(); ++j) {
                    const auto error = contact(edge(ring, i), edge(other.vertices, j),
                                               direction == other.winding);
                    if (error != RegionError::none) return fail({error, r, i, s, j});
                }
            }
            if (auto i = interiorEdge(ring, other.vertices))
                return fail({RegionError::overlap, r, i, s, {}});
            if (auto j = interiorEdge(other.vertices, ring))
                return fail({RegionError::overlap, r, {}, s, j});
        }
        next.push_back({ring, bounds.low, bounds.high, direction});
    }
    publish(next);
    if (issue) *issue = {};
    return true;
}

bool RegionSet::replaceFaces(const PlanarSubdivision& graph, const PlanarFaces& topology,
                             const std::vector<std::size_t>& order, FaceRegionIssue* issue,
                             std::size_t maxUses) {
    using Error = FaceRegionError;
    const auto fail = [&](FaceRegionIssue error) {
        if (issue) *issue = error;
        return false;
    };
    try {
        const auto problem = checkFaces(graph, topology);
        if (problem.reason != Error::none) return fail(problem);
        std::vector<bool> selected(topology.faces.size());
        std::vector<Region> next;
        for (const auto index : order) {
            if (index == PlanarFaces::exterior || index >= selected.size())
                return fail({Error::invalidFace, index, {}});
            if (selected[index]) return fail({Error::duplicateFace, index, {}});
            selected[index] = true;
            const auto& face = topology.faces[index];
            const bool multiple = !face.inner.empty();
            Contour points;
            const auto append = [&](const PlanarBoundary& ring) {
                if (ring.size() > maxUses) return false;
                maxUses -= ring.size();
                const auto begin = points.size();
                for (const auto use : ring) {
                    const auto& e = graph.edges[use.edge];
                    points.push_back(graph.vertices[use.reversed ? e.b : e.a]);
                }
                if (multiple) points.push_back(points[begin]);
                return true;
            };
            if (!append(face.outer)) return fail({Error::capacity, index, {}});
            const auto bounds = polygonBounds(face.outer.size(), [&](std::size_t i) { return points[i]; });
            for (const auto& hole : face.inner) {
                const auto begin = points.size();
                if (!append(hole)) return fail({Error::capacity, index, {}});
                // Check an open edge, even if its first vertex touches the outer ring.
                const Ring outer{points.data(), face.outer.size()};
                if (classifyContour(outer, points[begin], points[begin + 1]) != ContourLocation::inside)
                    return fail({Error::invalidIncidence, index, hole.front().edge});
            }
            next.push_back({std::move(points), bounds.low, bounds.high, multiple ? 0 : 1});
        }
        // Detect stale nesting even when two snapshots have identical index ranges.
        // An open edge of a clockwise boundary cannot enter another published face.
        for (std::size_t owner = 0; owner < topology.faces.size(); ++owner) {
            for (const auto& ring : topology.faces[owner].inner) {
                const auto use = ring.front();
                const auto& edge = graph.edges[use.edge];
                const Point p = graph.vertices[use.reversed ? edge.b : edge.a];
                const Point q = graph.vertices[use.reversed ? edge.a : edge.b];
                for (std::size_t i = 0; i < next.size(); ++i) {
                    const auto& region = next[i];
                    if (order[i] == owner || !inSegmentBounds(region.low, region.high, p)) continue;
                    if (classifySurface(region.vertices, region.winding, p, q) == ContourLocation::inside)
                        return fail({Error::invalidIncidence, owner, use.edge});
                }
            }
        }
        publish(next);
        if (issue) *issue = {};
        return true;
    } catch (const std::length_error&) {
        return fail({Error::capacity, {}, {}});
    } catch (const std::bad_alloc&) {
        return fail({Error::allocation, {}, {}});
    }
}

std::optional<std::size_t> RegionSet::locate(Point world) const {
    for (std::size_t i = 0; i < size(); ++i) {
        const auto& region = regions_[i];
        if (!inSegmentBounds(region.low, region.high, world)) continue;
        if (classifySurface(region.vertices, region.winding, world, world) != ContourLocation::outside)
            return i;
    }
    return {};
}

namespace {
using Event = RegionScratch::Event;
using Active = RegionScratch::Active;

Point center(const Row& row, int column) {
    return {std::fma(column, row.stepX, row.x), std::fma(column, row.stepY, row.y)};
}

// All terms lie on the coarsest binary grid in the row, so no center rounds.
bool exactAxis(double origin, double step, double last) {
    const double extent = std::max(std::abs(origin), std::abs(last));
    if (extent <= std::numeric_limits<double>::min()) return true;
    const double unit = std::scalbn(1.0, std::ilogb(extent) - 52);
    return std::remainder(origin, unit) == 0 && std::remainder(step, unit) == 0;
}

// For an upward edge, bound the signs over a run of FMA-rounded centers.
// Monotone terms or exact affine coordinates need only the two endpoints.
// Otherwise the chord differs from a rounded center by at most two rounding
// errors per axis. Enclose it on the adverse side before accepting the run.
bool uniformSide(Edge edge, Point first, Point last, int side, bool exact) {
    const auto [a, b] = edge;
    const bool risingTerm = (b.x > a.x) == (last.y > first.y);
    if (exact || first.x == last.x || first.y == last.y || a.x == b.x ||
        risingTerm != (last.x > first.x)) return true;
    if (!side) return false;
    const auto margin = [](double x, double y) {
        return 4 * (std::numeric_limits<double>::epsilon() * std::max(std::abs(x), std::abs(y)) +
                    std::numeric_limits<double>::denorm_min());
    };
    const double dx = side * margin(first.x, last.x);
    const double dy = (b.x > a.x ? -side : side) * margin(first.y, last.y);
    return contourSide(a, b, {first.x + dx, first.y + dy}) == side &&
           contourSide(a, b, {last.x + dx, last.y + dy}) == side;
}

// Discretize each edge's rightward-ray crossings directly in column space.
// Only split runs straddling a change or an uncertain rounded contact. This
// also handles a row lying on an edge, repeated centers and isolated tangencies.
struct Crossings {
    const Row& row;
    bool exact;
    std::vector<Event>& events;

    // Axis-aligned edges have exact monotone comparisons, even where
    // neighbouring pixel centres round to the same binary64 coordinate.
    void axis(Edge edge,std::size_t region,int width) {
        const auto [a,b] = edge;
        const auto interval = [&](double origin,double step,double lo,double hi,bool closed) {
            const auto split = [&](double limit,auto before) {
                if (!before(origin)) return 0;
                if (before(std::fma(width-1,step,origin))) return width;
                // Estimate the transition, then certify adjacent pixel centers.
                // Repeated rounded values can move it by more than one column.
                const double estimate = (limit-origin)/step;
                if (estimate >= 0 && estimate < width) {
                    const int guess = static_cast<int>(estimate);
                    const auto test = [&](int x) { return before(std::fma(x,step,origin)); };
                    if (test(guess)) {
                        if (guess+1 < width && !test(guess+1)) return guess+1;
                    } else if (guess && test(guess-1)) return guess;
                }
                int first = 1, past = width-1;
                while (first < past) {
                    const auto mid = first+(past-first)/2;
                    if (before(std::fma(mid,step,origin))) first = mid+1;
                    else past = mid;
                }
                return first;
            };
            const auto below = [&](double value){ return value < lo; };
            const auto above = [&](double value){ return closed ? value > hi : value >= hi; };
            if (step < 0) return std::pair{split(hi,above),split(lo,[&](double v){return !below(v);})};
            return std::pair{split(lo,below),split(hi,[&](double v){return !above(v);})};
        };
        const auto add = [&](auto x,auto y,int delta) {
            const int begin = std::max(x.first,y.first), end = std::min(x.second,y.second);
            if (begin < end) {
                events.push_back({begin,region,delta});
                events.push_back({end,region,-delta});
            }
        };
        if (a.y == b.y) {
            const auto y = interval(row.y,row.stepY,a.y,b.y,true);
            if (y.first < y.second) add(interval(row.x,row.stepX,a.x,b.x,true),y,1);
            return;
        }
        const auto x = interval(row.x,row.stepX,a.x,b.x,true);
        if (x.first < x.second) add(x,interval(row.y,row.stepY,a.y,b.y,true),1);
        const auto left = row.stepX < 0 ? std::pair{x.second,width} : std::pair{0,x.first};
        if (left.first < left.second) add(left,interval(row.y,row.stepY,a.y,b.y,false),0);
    }

    void collect(Edge edge, std::size_t region, int begin, int end) {
        const auto [a, b] = edge; // Ordered by Y, then X.
        const Point first = center(row, begin), last = center(row, end - 1);
        const double low = std::min(first.y, last.y), high = std::max(first.y, last.y);
        if (high < a.y || low > b.y) return;
        bool split = low < a.y || high > b.y;
        bool boundary = false;
        if (!split && a.y == b.y) {
            const double left = std::min(first.x, last.x), right = std::max(first.x, last.x);
            if (right < a.x || left > b.x) return;
            split = left < a.x || right > b.x;
            boundary = true;
        } else if (!split) {
            const int side = contourSide(a, b, first);
            split = side != contourSide(a, b, last) || !uniformSide(edge, first, last, side, exact);
            if (!split) {
                boundary = side == 0;
                if (side < 0 || (side > 0 && low == b.y)) return;
                if (!boundary && high == b.y) split = true;
            }
        }
        if (split) {
            const int mid = begin + (end - begin) / 2;
            collect(edge, region, begin, mid);
            collect(edge, region, mid, end);
            return;
        }
        // Adjacent subranges have cancelling events at the split.
        const int delta = boundary ? 1 : 0;
        if (!events.empty() && events.back().region == region &&
            events.back().column == begin && events.back().boundaryDelta == -delta) {
            events.back().column = end;
        } else {
            events.push_back({begin, region, delta});
            events.push_back({end, region, -delta});
        }
    }
};

void sweep(std::vector<Event>& events, std::vector<Active>& active, std::vector<RegionInterval>& output) {
    std::sort(events.begin(), events.end(), [](const Event& a, const Event& b) {
        return std::tie(a.column, a.region) < std::tie(b.column, b.region);
    });
    active.clear();
    for (auto it = events.begin(); it != events.end();) {
        const int begin = it->column;
        const auto id = it->region;
        auto state = std::lower_bound(active.begin(), active.end(), id,
            [](const Active& entry, std::size_t index) { return entry.region < index; });
        if (state == active.end() || state->region != id) state = active.insert(state, {id, 0, false});
        do {
            if (it->boundaryDelta) state->boundaries += it->boundaryDelta;
            else state->inside = !state->inside;
            ++it;
        } while (it != events.end() && it->column == begin && it->region == id);
        if (!state->boundaries && !state->inside) active.erase(state);
        if (active.empty() || it == events.end() || it->column == begin) continue;
        const auto owner = active.front().region;
        if (!output.empty() && output.back().end == begin && output.back().region == owner) {
            output.back().end = it->column;
        } else {
            output.push_back({begin, it->column, owner});
        }
    }
}
} // namespace

bool regionIntervals(const RegionSet& regions, const Row& row, int width,
                     std::vector<RegionInterval>& output) {
    return RegionScratch{}.intervals(regions, row, width, output);
}

bool RegionScratch::intervals(const RegionSet& regions, const Row& row, int width,
                              std::vector<RegionInterval>& output, const std::vector<std::size_t>* selection) {
    output.clear();
    if (width <= 0 || !std::isfinite(row.depth) || row.depth <= 0 ||
        !std::isfinite(row.stepX) || !std::isfinite(row.stepY) || (row.stepX == 0 && row.stepY == 0))
        return false;
    const Point first{row.x, row.y}, last = center(row, width - 1);
    const auto valid = [](Point p) { return std::abs(p.x) <= 0x1p240 && std::abs(p.y) <= 0x1p240; };
    if (!valid(first) || !valid(last)) return false;
    const Point low{std::min(first.x, last.x), std::min(first.y, last.y)};
    const Point high{std::max(first.x, last.x), std::max(first.y, last.y)};
    // Equally rounded axes stay collinear even when the centers round.
    const bool diagonal = (row.x == row.y && row.stepX == row.stepY) ||
                          (row.x == -row.y && row.stepX == -row.stepY);
    const bool affine = exactAxis(first.x, row.stepX, last.x) && exactAxis(first.y, row.stepY, last.y);
    events.clear();
    Crossings crossings{row, affine || diagonal, events};
    const auto count = selection ? selection->size() : regions.size();
    const auto consider = [&](Point a, Point b, std::size_t i) {
        if (a.y > high.y || b.y < low.y || std::max(a.x,b.x) < low.x) return;
        if (a.x == b.x || a.y == b.y) crossings.axis({a,b},i,width);
        else crossings.collect({a,b},i,0,width);
    };
    const auto& index = regions.index_;
    if (!index.bins.empty() && count == regions.size()) {
        const auto first = index.bin(low.y), last = index.bin(high.y);
        const auto test = [&](const RegionSet::IndexedEdge& entry) {
            const auto& region = regions.regions_[entry.region];
            if (region.low.x <= high.x) consider(entry.a,entry.b,entry.region);
        };
        for (const auto& entry : index.tall) test(entry);
        for (auto k = first; k <= last; ++k)
            for (const auto& entry : index.bins[k])
                if (k == first || entry.first == k) test(entry);
        sweep(events,active,output);
        return true;
    }
    for (std::size_t j = 0; j < count; ++j) {
        const auto i = selection ? (*selection)[j] : j;
        const auto& region = regions.regions_[i];
        if (disjoint(region.low, region.high, low, high)) continue;
        // All components toggle the same region. Boundary events override parity.
        visitRings(region.vertices, region.winding, [&](Ring ring) {
            for (std::size_t j = 0; j < ring.size(); ++j) {
                auto [a, b] = edge(ring, j);
                if (std::tie(a.y, a.x) > std::tie(b.y, b.x)) std::swap(a, b);
                consider(a,b,i);
            }
        });
    }
    sweep(events, active, output);
    return true;
}

} // namespace vortex::planes
