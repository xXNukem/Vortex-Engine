#pragma once

#include "vortex/core/geometry/contour.h"
#include "vortex/core/geometry/detail/subdivision_exact.h"
#include "vortex/core/geometry/point.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <new>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

namespace vortex {

struct IndexedSegment {
    std::size_t a, b;
};

struct PlanarContact {
    std::size_t segment;
    Point query; // Project onto this closed source before rounding.
};

struct PlanarEdge {
    std::size_t a, b; // Increasing vertex indices.
    std::vector<std::size_t> sources;
};

struct PlanarFragment {
    std::size_t edge;
    bool reversed; // True when the source traverses b to a.
};

struct PlanarSubdivision {
    std::vector<Point> vertices;
    std::vector<PlanarEdge> edges;
    std::vector<std::vector<PlanarFragment>> fragments; // Per source, in traversal order.
    std::vector<std::size_t> inputVertices, contactVertices; // Input order.
};

enum class SubdivisionError {
    none, nonFinite, numericRange, invalidEndpoint, degenerate, invalidContact,
    unrepresentable, collapsed, inconsistent, capacity
};

struct SubdivisionIssue {
    SubdivisionError reason = SubdivisionError::none;
    std::optional<std::size_t> segment, otherSegment, point, contact;
};

namespace subdivision_detail {
using Error = SubdivisionError;

inline Error checkPoint(Point p) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) return Error::nonFinite;
    if (!validContourCoordinate(p.x) || !validContourCoordinate(p.y)) return Error::numericRange;
    return Error::none;
}

struct PointOrder {
    bool operator()(Point a, Point b) const { return std::tie(a.x, a.y) < std::tie(b.x, b.y); }
};

// Retain just the construction recipe for ambiguous keys and certificates.
struct Node {
    Point p;
    std::size_t index = 0;
    bool exact = true;
    std::optional<std::size_t> first, second, request, input;
};

struct Drawing {
    const std::vector<Point>& points;
    const std::vector<IndexedSegment>& lines;
    const std::vector<PlanarContact>& contacts;

    ExactPoint position(const Node& node) const {
        if (node.exact) return ExactPoint::from(node.p);
        const auto [a, b] = lines[*node.first];
        if (node.request) return construct(points[a], points[b], contacts[*node.request].query, nullptr);
        const auto [c, d] = lines[*node.second];
        return construct(points[a], points[b], points[c], &points[d]);
    }
};

inline bool preservesSide(const Drawing& drawing, const Node& a, const Node& b, const Node& p) {
    const int after = contourSide(a.p, b.p, p.p);
    if (!after) return false;
    if (a.exact && b.exact && p.exact) return true;
    auto u = drawing.position(a), v = drawing.position(b), q = drawing.position(p);
    if (side(u, v, q) != after) return false;
    u.x = Integer::units(a.p.x) * u.w;
    v.x = Integer::units(b.p.x) * v.w;
    q.x = Integer::units(p.p.x) * q.w;
    return side(u, v, q) == after;
}

// Rounding either coordinate is monotone. A point outside the final closed
// bounds stays separated on at least one axis throughout both linear moves.
// Inside, orientation is affine during each move. Preserve its strict sign.
inline SubdivisionIssue certify(const Drawing& drawing, const std::vector<const Node*>& order,
                                const std::vector<PlanarEdge>& edges) {
    for (const auto& edge : edges) {
        const auto& a = *order[edge.a];
        const auto& b = *order[edge.b];
        auto it = std::lower_bound(order.begin(), order.end(), a.p.x,
                                   [](const Node* node, double x) { return node->p.x < x; });
        for (; it != order.end() && (*it)->p.x <= b.p.x; ++it) {
            const auto& p = **it;
            if (&p == &a || &p == &b || !inSegmentBounds(a.p, b.p, p.p)) continue;
            if (!preservesSide(drawing, a, b, p))
                return {Error::inconsistent, edge.sources.front(), p.first, p.input, p.request};
        }
    }
    return {};
}

// Both coordinates vary monotonically. If X rounds to a tie, Y must
// still distinguish the two exact events (a joint collapse was rejected).
struct AlongSource {
    bool xIncreasing, yIncreasing;

    bool operator()(const Node* p, const Node* q) const {
        if (p->p.x != q->p.x) return xIncreasing ? p->p.x < q->p.x : p->p.x > q->p.x;
        return yIncreasing ? p->p.y < q->p.y : p->p.y > q->p.y;
    }
};

class Builder {
    Drawing drawing_;
    std::map<Point, Node, PointOrder> nodes_;
    std::vector<const Node*> inputs_, requests_;
    std::vector<std::set<const Node*, AlongSource>> cuts_;
    std::size_t remaining_;

    bool cut(std::size_t source, const Node* node) {
        auto& cuts = cuts_[source];
        if (!cuts.insert(node).second || cuts.size() == 1) return true;
        if (!remaining_) return false;
        --remaining_;
        return true;
    }

    SubdivisionIssue event(std::size_t i, std::optional<std::size_t> j,
                           std::optional<std::size_t> request) {
        Node node{{}, 0, false, i, j, request, {}};
        const auto value = drawing_.position(node);
        node.exact = true;
        Point p{};
        if (!value.x.coordinate(value.w, p.x, node.exact) ||
            !value.y.coordinate(value.w, p.y, node.exact))
            return {Error::unrepresentable, i, j, {}, request};

        node.p = p;
        const auto [it, added] = nodes_.try_emplace(p, node);
        const auto& current = it->second;
        if (!added && (!current.exact || !node.exact) && !value.equals(drawing_.position(current))) {
            if (j && current.first == i && current.second)
                return {Error::collapsed, *j, current.second, {}, {}};
            return {Error::collapsed, i, current.first ? current.first : j, current.input, request};
        }
        const Node* stored = &current;
        if (j) {
            if (!cut(i, stored) || !cut(*j, stored)) return {Error::capacity, i, j, {}, {}};
        } else {
            requests_.push_back(stored);
            // Projected contacts must also split every coincident source.
            for (std::size_t k = 0; k < drawing_.lines.size(); ++k) {
                const auto [a, b] = drawing_.lines[k];
                const Point u = drawing_.points[a], v = drawing_.points[b];
                if (inSegmentBounds(u, v, p) && !side(ExactPoint::from(u), ExactPoint::from(v), value)
                    && !cut(k, stored)) return {Error::capacity, k, {}, {}, request};
            }
        }
        return {};
    }

public:
    Builder(Drawing drawing, std::size_t limit) : drawing_(drawing), remaining_(limit) {}

    SubdivisionIssue collect() {
        for (std::size_t i = 0; i < drawing_.points.size(); ++i) {
            const Point p = drawing_.points[i];
            const auto error = checkPoint(p);
            if (error != Error::none) return {error, {}, {}, i, {}};
            // Equal signed zeros have a single canonical representation.
            const Point key{p.x == 0 ? 0 : p.x, p.y == 0 ? 0 : p.y};
            const Node node{key, 0, true, {}, {}, {}, i};
            inputs_.push_back(&nodes_.try_emplace(key, node).first->second);
        }
        const auto& lines = drawing_.lines;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const auto [a, b] = lines[i];
            if (a >= inputs_.size() || b >= inputs_.size())
                return {Error::invalidEndpoint, i, {}, a >= inputs_.size() ? a : b, {}};
            if (inputs_[a] == inputs_[b]) return {Error::degenerate, i, {}, {}, {}};
            // Every overlap starts and ends at input vertices. This also
            // handles isolated vertices and T contacts without pairwise edits.
            const Point u = inputs_[a]->p, v = inputs_[b]->p;
            cuts_.emplace_back(AlongSource{u.x < v.x, u.y < v.y});
            auto it = nodes_.lower_bound({std::min(u.x, v.x), std::min(u.y, v.y)});
            for (; it != nodes_.end() && it->first.x <= std::max(u.x, v.x); ++it) {
                const auto p = it->first;
                if (inSegmentBounds(u, v, p) && !contourSide(u, v, p) && !cut(i, &it->second))
                    return {Error::capacity, i, {}, it->second.input, {}};
            }
        }
        // Broad phase for large drawings. Keep the original pair order for
        // exact construction, diagnostics and capacity failures.
        struct Bounds { double left, right, low, high, prefix; std::size_t source; };
        std::vector<Bounds> order;
        const auto bounds = [&](std::size_t i) {
            const auto [a,b] = lines[i];
            const auto p = inputs_[a]->p, q = inputs_[b]->p;
            return Bounds{std::min(p.x,q.x),std::max(p.x,q.x),std::min(p.y,q.y),std::max(p.y,q.y),0,i};
        };
        if (lines.size() >= 128) {
            order.reserve(lines.size());
            for (std::size_t i = 0; i < lines.size(); ++i) order.push_back(bounds(i));
            std::sort(order.begin(),order.end(),[](const auto& a,const auto& b){ return a.left < b.left; });
            double end = order.front().right;
            for (auto& range : order) range.prefix = end = std::max(end,range.right);
        }
        std::vector<std::size_t> candidates;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const auto [a, b] = lines[i];
            if (!order.empty()) {
                const auto box = bounds(i);
                candidates.clear();
                auto it = std::lower_bound(order.begin(),order.end(),box.left,
                    [](const auto& entry,double x){ return entry.prefix < x; });
                for (; it != order.end() && it->left <= box.right; ++it) {
                    if (it->source > i && it->right >= box.left && it->high >= box.low && it->low <= box.high)
                        candidates.push_back(it->source);
                }
                std::sort(candidates.begin(),candidates.end());
            }
            const auto count = order.empty() ? lines.size()-i-1 : candidates.size();
            for (std::size_t n = 0; n < count; ++n) {
                const auto j = order.empty() ? i+1+n : candidates[n];
                const auto [c, d] = lines[j];
                if (segmentContact(inputs_[a]->p, inputs_[b]->p, inputs_[c]->p, inputs_[d]->p)
                    != SegmentContact::crossing) continue;
                const auto issue = event(i, j, {});
                if (issue.reason != Error::none) return issue;
            }
        }
        for (std::size_t k = 0; k < drawing_.contacts.size(); ++k) {
            const auto [i, query] = drawing_.contacts[k];
            if (i >= lines.size()) return {Error::invalidContact, i, {}, {}, k};
            const auto error = checkPoint(query);
            if (error != Error::none) return {error, i, {}, {}, k};
            const auto issue = event(i, {}, k);
            if (issue.reason != Error::none) return issue;
        }
        return {};
    }

    SubdivisionIssue emit(PlanarSubdivision& result) {
        std::vector<const Node*> order;
        for (auto& entry : nodes_) {
            entry.second.index = order.size();
            order.push_back(&entry.second);
            result.vertices.push_back(entry.first);
        }
        for (const auto* p : inputs_) result.inputVertices.push_back(p->index);
        for (const auto* p : requests_) result.contactVertices.push_back(p->index);

        using Key = std::pair<std::size_t, std::size_t>;
        std::map<Key, std::size_t> indices;
        const auto visit = [&](auto use) {
            for (std::size_t i = 0; i < cuts_.size(); ++i) {
                auto it = cuts_[i].begin();
                auto a = (*it)->index;
                while (++it != cuts_[i].end()) {
                    const auto b = (*it)->index;
                    use(i, Key{std::min(a, b), std::max(a, b)}, a > b);
                    a = b;
                }
            }
        };
        visit([&](std::size_t, Key edge, bool) { indices.emplace(edge, 0); });
        for (auto& entry : indices) {
            entry.second = result.edges.size();
            result.edges.push_back({entry.first.first, entry.first.second, {}});
        }
        result.fragments.resize(cuts_.size());
        visit([&](std::size_t i, Key key, bool reversed) {
            const auto edge = indices.at(key);
            result.fragments[i].push_back({edge, reversed});
            result.edges[edge].sources.push_back(i);
        });
        return certify(drawing_, order, result.edges);
    }
};
} // namespace subdivision_detail

// Node closed XY segments in contour.h's binary64 domain. Borrow inputs
// through return. maxFragments bounds the sum of source fragment counts.
// Replace the owned output only on success. Serialize writes,
// including publication to concurrent readers. See docs/planar-subdivision.md
// and tests/vortex/subdivision.cpp for rounding, order and failure guarantees.
inline bool buildPlanarSubdivision(const std::vector<Point>& points,
                                   const std::vector<IndexedSegment>& segments,
                                   PlanarSubdivision& output, SubdivisionIssue* issue = nullptr,
                                   const std::vector<PlanarContact>& contacts = {},
                                   std::size_t maxFragments = std::numeric_limits<std::size_t>::max()) {
    SubdivisionIssue status;
    try {
        subdivision_detail::Builder builder({points, segments, contacts}, maxFragments);
        status = builder.collect();
        if (status.reason == SubdivisionError::none) {
            PlanarSubdivision next;
            status = builder.emit(next);
            if (status.reason == SubdivisionError::none) output = std::move(next);
        }
    } catch (const std::length_error&) {
        status.reason = SubdivisionError::capacity;
    } catch (const std::bad_alloc&) {
        status.reason = SubdivisionError::capacity;
    }
    if (issue) *issue = status;
    return status.reason == SubdivisionError::none;
}
} // namespace vortex
