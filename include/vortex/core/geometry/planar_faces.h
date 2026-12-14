#pragma once

#include "vortex/core/geometry/contour.h"
#include "vortex/core/geometry/planar_subdivision.h"
#include "vortex/core/geometry/point.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <new>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

namespace vortex {

using PlanarBoundary = std::vector<PlanarFragment>;

struct PlanarFace {
    PlanarBoundary outer; // Counterclockwise. Empty only for the exterior.
    std::vector<PlanarBoundary> inner; // Clockwise, including islands in the exterior.
};

struct PlanarSides {
    std::size_t left, right; // Looking from the canonical edge's a to b.
};

struct PlanarFaces {
    static constexpr std::size_t exterior = 0;
    std::vector<PlanarFace> faces; // Successful extraction always includes face zero.
    std::vector<PlanarSides> sides; // Indexed by subdivision edge. Equal sides identify a bridge.
};

enum class PlanarFaceError {
    none, invalidReference, invalidSubdivision, numericRange, ambiguousDirection,
    invalidWalk, invalidBoundary, invalidIncidence, capacity, allocation
};

struct PlanarFaceIssue {
    PlanarFaceError reason = PlanarFaceError::none;
    std::optional<std::size_t> edge, vertex;
};

namespace face_detail {
using Index = std::size_t;
using Error = PlanarFaceError;
constexpr Index absent = std::numeric_limits<Index>::max();

// Two temporary directed uses per edge. Even goes a to b, odd returns.
inline Index origin(const PlanarSubdivision& graph, Index use) {
    const auto& edge = graph.edges[use / 2];
    return use % 2 ? edge.b : edge.a;
}

struct RingView {
    const PlanarSubdivision& graph;
    const PlanarBoundary& ring;

    Index size() const { return ring.size(); }
    Point operator[](Index i) const {
        const auto use = ring[i];
        return graph.vertices[origin(graph, 2 * use.edge + use.reversed)];
    }
};

inline PlanarFaceIssue validate(const PlanarSubdivision& graph) {
    const auto& points = graph.vertices;
    for (Index i = 0; i < points.size(); ++i) {
        const Point p = points[i];
        if (!validContourCoordinate(p.x) || !validContourCoordinate(p.y))
            return {Error::numericRange, {}, i};
        if (i && !subdivision_detail::PointOrder{}(points[i - 1], p))
            return {Error::invalidSubdivision, {}, i};
    }
    for (const auto* mapping : {&graph.inputVertices, &graph.contactVertices}) {
        for (Index v : *mapping) {
            if (v >= points.size()) return {Error::invalidReference, {}, v};
        }
    }
    const auto& edges = graph.edges;
    for (Index i = 0; i < edges.size(); ++i) {
        const auto& edge = edges[i];
        if (edge.a >= points.size() || edge.b >= points.size())
            return {Error::invalidReference, i, edge.a >= points.size() ? edge.a : edge.b};
        if (edge.a >= edge.b || edge.sources.empty() ||
            (i && std::tie(edges[i - 1].a, edges[i - 1].b) >= std::tie(edge.a, edge.b)))
            return {Error::invalidSubdivision, i, {}};
    }

    // Match the two published provenance tables without rebuilding either.
    std::vector<Index> cursor(edges.size());
    for (Index i = 0; i < graph.fragments.size(); ++i) {
        if (graph.fragments[i].empty()) return {Error::invalidSubdivision, {}, {}};
        Index last = absent;
        for (const auto use : graph.fragments[i]) {
            if (use.edge >= edges.size()) return {Error::invalidReference, use.edge, {}};
            const auto& edge = edges[use.edge];
            auto& at = cursor[use.edge];
            if (at == edge.sources.size() || edge.sources[at] != i ||
                (at && edge.sources[at - 1] == i) ||
                (last != absent && last != (use.reversed ? edge.b : edge.a)))
                return {Error::invalidIncidence, use.edge, {}};
            ++at;
            last = use.reversed ? edge.a : edge.b;
        }
    }
    for (Index i = 0; i < edges.size(); ++i) {
        if (cursor[i] != edges[i].sources.size()) return {Error::invalidIncidence, i, {}};
    }
    return {};
}

using Stars = std::vector<std::vector<Index>>;

inline Stars outgoing(const PlanarSubdivision& graph) {
    Stars stars(graph.vertices.size());
    for (Index i = 0; i < graph.edges.size(); ++i) {
        stars[graph.edges[i].a].push_back(2 * i);
        stars[graph.edges[i].b].push_back(2 * i + 1);
    }
    return stars;
}

inline PlanarFaceIssue orderStars(const PlanarSubdivision& graph, Stars& stars, std::vector<Index>& next) {
    for (Index v = 0; v < stars.size(); ++v) {
        auto& star = stars[v];
        const Point p = graph.vertices[v];
        const auto target = [&](Index use) { return graph.vertices[origin(graph, use ^ 1)]; };
        const auto upper = [&](Point q) { return q.y > p.y || (q.y == p.y && q.x > p.x); };
        const auto before = [&](Index a, Index b) {
            const Point u = target(a), w = target(b);
            if (upper(u) != upper(w)) return upper(u);
            return contourSide(p, u, w) > 0;
        };
        std::sort(star.begin(), star.end(), before);
        for (Index i = 0; i < star.size(); ++i) {
            if (i && !before(star[i - 1], star[i])) return {Error::ambiguousDirection, star[i] / 2, v};
            // Clockwise predecessor of the return ray keeps the face on the left.
            next[star[i] ^ 1] = i ? star[i - 1] : star.back();
        }
    }
    return {};
}

struct Walk {
    Index minimum;
    Index face = PlanarFaces::exterior;
};

struct Hole {
    Index walk;
    PlanarBoundary ring;
};

// Split a closed walk at each repeated vertex. A bridge returns along its
// twin after all intervening cycles have been popped from the path.
inline PlanarFaceIssue closeRing(const PlanarSubdivision& graph, const std::vector<Index>& path, Index start,
                                 std::vector<Walk>& walks, std::vector<Hole>& holes, PlanarFaces& result) {
    const auto length = path.size() - start;
    if (length == 2 && (path[start] ^ 1) == path.back()) return {};
    if (length < 3) return {Error::invalidBoundary, path.back() / 2, {}};

    PlanarBoundary ring;
    ring.reserve(length);
    Index first = 0;
    for (Index i = start; i < path.size(); ++i) {
        if (origin(graph, path[i]) < origin(graph, path[start + first])) first = i - start;
        ring.push_back({path[i] / 2, bool(path[i] % 2)});
    }
    std::rotate(ring.begin(), ring.begin() + static_cast<std::ptrdiff_t>(first), ring.end());
    // At the leftmost, lowest vertex the turn is strict for a simple ring.
    const RingView points{graph, ring};
    const int turn = contourSide(points[length - 1], points[0], points[1]);
    if (!turn) return {Error::invalidBoundary, ring.front().edge, {}};
    if (turn < 0) {
        holes.push_back({walks.size() - 1, std::move(ring)});
    } else {
        auto& face = walks.back().face;
        if (face) return {Error::invalidWalk, ring.front().edge, {}};
        face = result.faces.size();
        result.faces.push_back({std::move(ring), {}});
    }
    return {};
}

inline PlanarFaceIssue trace(const PlanarSubdivision& graph, const std::vector<Index>& next,
                             std::vector<Index>& labels, std::vector<Walk>& walks,
                             std::vector<Hole>& holes, PlanarFaces& result) {
    std::vector<Index> position(graph.vertices.size(), absent), path;
    for (Index seed = 0; seed < next.size(); ++seed) {
        if (labels[seed] != absent) continue;
        walks.push_back({origin(graph, seed)});
        Index use = seed;
        do {
            if (labels[use] != absent) return {Error::invalidWalk, use / 2, {}};
            labels[use] = walks.size() - 1;
            const Index v = origin(graph, use);
            walks.back().minimum = std::min(walks.back().minimum, v);
            position[v] = path.size();
            path.push_back(use);
            use = next[use];
            const Index start = position[origin(graph, use)];
            if (start == absent) continue;
            const auto issue = closeRing(graph, path, start, walks, holes, result);
            if (issue.reason != Error::none) return issue;
            while (path.size() > start) {
                position[origin(graph, path.back())] = absent;
                path.pop_back();
            }
        } while (use != seed);
        if (!path.empty()) return {Error::invalidWalk, seed / 2, {}};
    }
    return {};
}

// Only the local exterior walk of each connected component lacks a positive
// ring. Its least vertex cannot be strictly inside any ring of that component.
// Other components are disjoint, so this is a strict containment query.
inline void group(const PlanarSubdivision& graph, std::vector<Walk>& walks,
                  std::vector<Hole>& holes, PlanarFaces& result) {
    for (auto& walk : walks) {
        if (walk.face) continue;
        const Point p = graph.vertices[walk.minimum];
        for (Index i = 1; i < result.faces.size(); ++i) {
            const RingView ring{graph, result.faces[i].outer};
            if (ring[0].x >= p.x) continue;
            if (walk.face) {
                // Containing rings are nested. The inner one has the greater
                // minimum, or turns further left at a shared minimum.
                const RingView best{graph, result.faces[walk.face].outer};
                const auto less = subdivision_detail::PointOrder{};
                if (less(ring[0], best[0])) continue;
                if (!less(best[0], ring[0]) && contourSide(ring[0], best[1], ring[1]) <= 0) continue;
            }
            if (classifyContour(ring, p, p) == ContourLocation::inside) walk.face = i;
        }
    }
    for (auto& hole : holes)
        result.faces[walks[hole.walk].face].inner.push_back(std::move(hole.ring));
}

// Twin uses in the same successor orbit are exactly the bridges.
// Different orbits of one edge must remain distinct after grouping.
inline PlanarFaceIssue incidences(const std::vector<Index>& labels, const std::vector<Walk>& walks,
                                  PlanarFaces& result) {
    result.sides.reserve(labels.size() / 2);
    for (Index i = 0; i < labels.size(); i += 2) {
        const Index left = labels[i], right = labels[i + 1];
        const PlanarSides pair{walks[left].face, walks[right].face};
        if ((left == right) != (pair.left == pair.right)) return {Error::invalidIncidence, i / 2, {}};
        result.sides.push_back(pair);
    }
    return {};
}

inline PlanarFaceIssue extract(const PlanarSubdivision& graph, PlanarFaces& result, Index maxUses) {
    if (graph.edges.size() > maxUses / 2) return {Error::capacity, {}, {}};
    auto issue = validate(graph);
    if (issue.reason != Error::none) return issue;
    const Index count = graph.edges.size() * 2;
    std::vector<Index> next(count);
    {
        auto stars = outgoing(graph);
        issue = orderStars(graph, stars, next);
        if (issue.reason != Error::none) return issue;
    }
    result.faces.emplace_back();
    std::vector<Index> labels(count, absent);
    std::vector<Walk> walks;
    std::vector<Hole> holes;
    issue = trace(graph, next, labels, walks, holes, result);
    if (issue.reason != Error::none) return issue;
    group(graph, walks, holes, result);
    return incidences(labels, walks, result);
}
} // namespace face_detail

// Requires an unchanged buildPlanarSubdivision result. Validates structure,
// relies on certified planarity. maxUses bounds twice the edge count.
// Owns all output. Keep inputs immutable during the call, synchronize publication.
// On failure preserve output. See docs/planar-subdivision.md and tests/vortex/planar_faces.cpp.
inline bool extractPlanarFaces(const PlanarSubdivision& graph, PlanarFaces& output,
                               PlanarFaceIssue* issue = nullptr,
                               std::size_t maxUses = std::numeric_limits<std::size_t>::max()) {
    PlanarFaceIssue status;
    try {
        PlanarFaces next;
        status = face_detail::extract(graph, next, maxUses);
        if (status.reason == PlanarFaceError::none) output = std::move(next);
    } catch (const std::length_error&) {
        status.reason = PlanarFaceError::capacity;
    } catch (const std::bad_alloc&) {
        status.reason = PlanarFaceError::allocation;
    }
    if (issue) *issue = status;
    return status.reason == PlanarFaceError::none;
}

// Map fine faces to the coarser drawing for a pure refinement. The first
// coarse.sides.size() chains give each coarse a-to-b edge's directed pieces
// in the fine drawing. Additional chains (new sources) are ignored. The caller
// supplies the actual refinement correspondence. Same publication rules as above.
inline bool planarFaceParents(const PlanarFaces& coarse, const PlanarFaces& fine,
                              const std::vector<std::vector<PlanarFragment>>& chains,
                              std::vector<std::size_t>& output, PlanarFaceIssue* issue = nullptr) {
    using Index = std::size_t;
    using Error = PlanarFaceError;
    const auto fail = [&](Error error, std::optional<Index> edge = {}) {
        if (issue) *issue = {error, edge, {}};
        return false;
    };
    if (coarse.faces.empty() || fine.faces.empty() || chains.size() < coarse.sides.size())
        return fail(Error::invalidReference);
    try {
        const Index count = fine.faces.size();
        std::vector<Index> parent(count);
        for (Index i = 0; i < count; ++i) parent[i] = i;
        const auto root = [&](Index i) {
            while (parent[i] != i) {
                parent[i] = parent[parent[i]];
                i = parent[i];
            }
            return i;
        };

        // Contract the dual across all edges introduced by the refinement.
        std::vector<bool> inherited(fine.sides.size());
        for (Index i = 0; i < coarse.sides.size(); ++i) {
            const auto pair = coarse.sides[i];
            if (pair.left >= coarse.faces.size() || pair.right >= coarse.faces.size())
                return fail(Error::invalidReference, i);
            if (chains[i].empty()) return fail(Error::invalidIncidence, i);
            for (const auto piece : chains[i]) {
                if (piece.edge >= inherited.size()) return fail(Error::invalidReference, piece.edge);
                if (inherited[piece.edge]) return fail(Error::invalidIncidence, piece.edge);
                inherited[piece.edge] = true;
            }
        }
        for (Index i = 0; i < fine.sides.size(); ++i) {
            const auto pair = fine.sides[i];
            if (pair.left >= count || pair.right >= count) return fail(Error::invalidReference, i);
            if (!inherited[i]) parent[root(pair.left)] = root(pair.right);
        }

        std::vector<Index> next(count, face_detail::absent);
        next[root(PlanarFaces::exterior)] = PlanarFaces::exterior;
        const auto assign = [&](Index face, Index owner) {
            auto& current = next[root(face)];
            if (current != face_detail::absent && current != owner) return false;
            current = owner;
            return true;
        };
        for (Index i = 0; i < coarse.sides.size(); ++i) {
            const auto original = coarse.sides[i];
            for (const auto piece : chains[i]) {
                auto pair = fine.sides[piece.edge];
                if (piece.reversed) std::swap(pair.left, pair.right);
                if (!assign(pair.left, original.left) || !assign(pair.right, original.right))
                    return fail(Error::invalidIncidence, piece.edge);
            }
        }
        for (Index i = 0; i < count; ++i) {
            next[i] = next[root(i)];
            if (next[i] == face_detail::absent) return fail(Error::invalidIncidence);
        }
        output = std::move(next);
        if (issue) *issue = {};
        return true;
    } catch (const std::length_error&) {
        return fail(Error::capacity);
    } catch (const std::bad_alloc&) {
        return fail(Error::allocation);
    }
}
} // namespace vortex
