#include <vortex/core/geometry/planar_faces.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <random>
#include <thread>
#include <utility>
#include <vector>

namespace {
using namespace vortex;
using Index = std::size_t;
using Points = std::vector<Point>;
using Lines = std::vector<IndexedSegment>;

#define CHECK(...) do { if (!(__VA_ARGS__)) { \
    std::cerr << "Planar face check failed at " << __LINE__ << ": " #__VA_ARGS__ << '\n'; \
    return false; \
} } while (false)

struct Drawing {
    Points points;
    Lines lines;

    void line(Point a, Point b) {
        lines.push_back({points.size(), points.size() + 1});
        points.push_back(a);
        points.push_back(b);
    }

    void ring(const Points& vertices) {
        for (Index i = 0; i < vertices.size(); ++i) line(vertices[i], vertices[(i + 1) % vertices.size()]);
    }

    void box(double a, double b, double c, double d) {
        ring({{a,b},{c,b},{c,d},{a,d}});
    }
};

struct Result {
    PlanarSubdivision graph;
    PlanarFaces faces;

    PlanarSides side(Index source) const {
        const auto use = graph.fragments.at(source).front();
        auto pair = faces.sides.at(use.edge);
        if (use.reversed) std::swap(pair.left, pair.right);
        return pair;
    }

    // Independent translated shoelace for small controlled examples.
    double area(const PlanarBoundary& ring) const {
        const auto vertex = [&](Index i) {
            const auto use = ring[i];
            const auto& edge = graph.edges.at(use.edge);
            return graph.vertices.at(use.reversed ? edge.b : edge.a);
        };
        double sum = 0;
        for (Index i = 2; i < ring.size(); ++i) {
            const auto a = vertex(0), b = vertex(i - 1), c = vertex(i);
            sum += (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        }
        return sum / 2;
    }

    double area(Index face) const {
        const auto& f = faces.faces.at(face);
        double total = area(f.outer);
        for (const auto& ring : f.inner) total += area(ring);
        return total;
    }

    bool verify() const {
        const Index v = graph.vertices.size(), e = graph.edges.size(), f = faces.faces.size();
        CHECK(f && faces.faces[0].outer.empty() && faces.sides.size() == e);
        // Independent connectivity and Euler count, including isolated vertices.
        std::vector<std::vector<Index>> adjacent(v);
        for (const auto& edge : graph.edges) {
            adjacent[edge.a].push_back(edge.b);
            adjacent[edge.b].push_back(edge.a);
        }
        Index components = 0;
        std::vector<bool> visited(v);
        for (Index i = 0; i < v; ++i) {
            if (visited[i]) continue;
            ++components;
            std::vector<Index> stack{i};
            visited[i] = true;
            while (!stack.empty()) {
                const auto a = stack.back();
                stack.pop_back();
                for (auto b : adjacent[a]) {
                    if (visited[b]) continue;
                    stack.push_back(b);
                    visited[b] = true;
                }
            }
        }
        CHECK(v + f == e + components + 1);
        std::vector<bool> seen(2 * e);
        const auto boundary = [&](Index face, const PlanarBoundary& ring, bool outer) {
            CHECK(ring.size() >= 3 && (outer ? area(ring) > 0 : area(ring) < 0));
            std::vector<bool> used(v);
            Index first = v, last = v;
            for (auto use : ring) {
                const auto& edge = graph.edges.at(use.edge);
                const auto pair = faces.sides.at(use.edge);
                CHECK((use.reversed ? pair.right : pair.left) == face);
                const Index a = use.reversed ? edge.b : edge.a;
                if (first == v) first = a;
                CHECK(a >= first && !used[a] && (last == v || a == last));
                used[a] = true;
                last = use.reversed ? edge.a : edge.b;
                const Index k = use.edge * 2 + use.reversed;
                CHECK(!seen[k]);
                seen[k] = true;
            }
            return first == last;
        };
        for (Index i = 0; i < f; ++i) {
            const auto& face = faces.faces[i];
            if (i) CHECK(boundary(i, face.outer, true) && area(i) > 0);
            for (const auto& ring : face.inner) CHECK(boundary(i, ring, false));
        }
        for (Index i = 0; i < e; ++i) {
            const auto pair = faces.sides[i];
            CHECK(pair.left < f && pair.right < f);
            CHECK(seen[2 * i] == (pair.left != pair.right) && seen[2 * i] == seen[2 * i + 1]);
        }
        return true;
    }

    bool run(const Drawing& drawing, Index bounded) {
        CHECK(buildPlanarSubdivision(drawing.points, drawing.lines, graph));
        CHECK(extractPlanarFaces(graph, faces));
        CHECK(faces.faces.size() == bounded + 1 && verify());
        return true;
    }
};

bool same(const PlanarFaces& a, const PlanarFaces& b) {
    if (a.faces.size() != b.faces.size() || a.sides.size() != b.sides.size()) return false;
    for (Index i = 0; i < a.sides.size(); ++i) {
        if (a.sides[i].left != b.sides[i].left || a.sides[i].right != b.sides[i].right) return false;
    }
    const auto equal = [](const PlanarBoundary& x, const PlanarBoundary& y) {
        return x.size() == y.size() && std::equal(x.begin(), x.end(), y.begin(), [](auto u, auto v) {
            return u.edge == v.edge && u.reversed == v.reversed;
        });
    };
    for (Index i = 0; i < a.faces.size(); ++i) {
        const auto& x = a.faces[i];
        const auto& y = b.faces[i];
        if (!equal(x.outer, y.outer) || x.inner.size() != y.inner.size() ||
            !std::equal(x.inner.begin(), x.inner.end(), y.inner.begin(), equal)) return false;
    }
    return true;
}

bool elementary() {
    Result r;
    Drawing d;
    CHECK(r.run(d, 0));
    d.points = {{5,5},{8,10}};
    CHECK(r.run(d, 0));
    d.line({-1,0},{1,0});
    CHECK(r.run(d, 0));
    d.line({0,-1},{0,1});
    CHECK(r.run(d, 0));
    d.line({0,1},{1,2});
    d.line({0,1},{-1,2});
    CHECK(r.run(d, 0));
    d = {};
    d.line({0,0},{10,0});
    d.line({10,0},{10,10});
    d.line({10,10},{0,10});
    CHECK(r.run(d, 0));
    d.line({0,10},{0,0});
    CHECK(r.run(d, 1) && r.area(1) == 100 && r.side(0).left == 1 && r.side(0).right == 0);
    d.line({0,0},{10,10});
    CHECK(r.run(d, 2) && r.area(1) == 50 && r.area(2) == 50);
    d.line({10,0},{0,10});
    CHECK(r.run(d, 4));
    for (Index i = 1; i <= 4; ++i) CHECK(r.area(i) == 25 && r.faces.faces[i].outer.size() == 3);

    d = {};
    d.box(0,0,10,10);
    d.line({5,0},{5,4});
    d.line({2,2},{2,3});
    CHECK(r.run(d, 1));
    CHECK(r.side(4).left == 1 && r.side(4).right == 1 && r.side(5).left == 1 && r.side(5).right == 1);
    d.line({5,4},{5,10});
    CHECK(r.run(d, 2) && r.side(4).left == r.side(5).right && r.side(4).left != r.side(4).right);
    d = {};
    d.box(0,0,3,4);
    d.box(3,0,5,4);
    CHECK(r.run(d, 2) && r.graph.edges.size() == 7);
    CHECK(r.side(1).left == r.side(0).left && r.side(1).right == r.side(4).left);
    CHECK(r.area(r.side(1).left) == 12 && r.area(r.side(1).right) == 8);
    d = {};
    d.box(0,0,2,2);
    d.box(5,0,8,2);
    CHECK(r.run(d, 2) && r.faces.faces[0].inner.size() == 2);
    d.line({2,1},{5,1});
    CHECK(r.run(d, 2) && r.side(8).left == 0 && r.side(8).right == 0);
    d = {};
    d.box(-2,-2,0,0);
    d.box(0,0,2,2);
    CHECK(r.run(d, 2) && r.graph.vertices.size() == 7 && r.faces.faces[0].inner.size() == 2);
    d.ring({{0,0},{-1,2},{-2,1}});
    CHECK(r.run(d, 3) && r.faces.faces[0].inner.size() == 3);
    return true;
}

bool nesting() {
    Result r;
    Drawing d;
    d.box(0,0,10,10);
    d.box(3,3,7,7);
    CHECK(r.run(d, 2));
    const auto outer = r.side(0).left, inner = r.side(4).left;
    CHECK(r.area(outer) == 84 && r.area(inner) == 16 && r.side(4).right == outer);
    CHECK(r.faces.faces[outer].inner.size() == 1 && r.faces.faces[0].inner.size() == 1);
    auto connected = d;
    connected.line({0,5},{3,5});
    CHECK(r.run(connected, 2) && r.area(r.side(8).left) == 84 && r.side(8).left == r.side(8).right);
    connected.line({7,5},{10,5});
    CHECK(r.run(connected, 3) && r.side(8).left == r.side(9).left && r.side(8).left != r.side(8).right);
    CHECK(r.area(r.side(8).left) == 42 && r.area(r.side(8).right) == 42);
    d.box(4,4,6,6);
    d.box(1,1,2,2);
    d.box(2,2,3,3);
    CHECK(r.run(d, 5));
    CHECK(r.area(r.side(0).left) == 82 && r.area(r.side(4).left) == 12);
    CHECK(r.side(8).right == r.side(4).left && r.faces.faces[r.side(0).left].inner.size() == 3);
    d = {};
    d.box(0,0,10,10);
    d.ring({{0,0},{8,2},{2,8}});
    d.box(2,2,3,3);
    CHECK(r.run(d, 3) && r.side(7).right == r.side(4).left && r.area(r.side(0).left) == 70);

    d = {};
    d.ring({{0,0},{5,0},{5,4},{4,4},{4,1},{1,1},{1,4},{0,4}});
    d.box(0.25,2,0.75,3);
    d.box(2,2,3,3);
    CHECK(r.run(d, 3) && r.area(r.side(0).left) == 10.5);
    CHECK(r.side(8).right == r.side(0).left && r.side(12).right == 0);
    return true;
}

// Independent grid oracle. Flood-fill unit cells through missing edges,
// with a margin of exterior cells. Compare every directed side and area.
bool grids() {
    constexpr Index n = 8, stride = n + 2, count = stride * stride;
    std::mt19937 random(0x12d2b);
    for (int pass = 0; pass < 100; ++pass) {
        Drawing d;
        std::vector<std::pair<Index,Index>> cells;
        std::vector<std::vector<Index>> open(count);
        const auto boundary = [&](Index left, Index right, Point a, Point b, bool inside) {
            if (inside && random() % 100 < unsigned(10 + pass % 85)) {
                d.line(a,b);
                cells.emplace_back(left,right);
            } else {
                open[left].push_back(right);
                open[right].push_back(left);
            }
        };
        for (Index y = 0; y < stride; ++y) {
            for (Index x = 0; x < stride; ++x) {
                const Index i = y * stride + x;
                const double u = double(x) - 4, v = double(y) - 4;
                if (y) boundary(i, i - stride, {u,v}, {u+1,v}, x > 0 && x <= n);
                if (x) boundary(i - 1, i, {u,v}, {u,v+1}, y > 0 && y <= n);
            }
        }
        std::vector<Index> label(count, count), areas;
        for (Index i = 0; i < count; ++i) {
            if (label[i] != count) continue;
            const auto group = areas.size();
            std::vector<Index> queue{i};
            label[i] = group;
            for (Index j = 0; j < queue.size(); ++j) {
                for (Index neighbor : open[queue[j]]) {
                    if (label[neighbor] != count) continue;
                    label[neighbor] = group;
                    queue.push_back(neighbor);
                }
            }
            areas.push_back(queue.size());
        }
        Result r;
        CHECK(r.run(d, areas.size() - 1));
        std::vector<Index> owners(areas.size(), areas.size());
        owners[0] = 0;
        const auto match = [&](Index cell, Index face) {
            auto& owner = owners[label[cell]];
            if (owner == areas.size()) owner = face;
            return owner == face;
        };
        for (Index i = 0; i < cells.size(); ++i) {
            CHECK(match(cells[i].first, r.side(i).left) && match(cells[i].second, r.side(i).right));
        }
        for (Index i = 1; i < owners.size(); ++i) CHECK(owners[i] && r.area(owners[i]) == double(areas[i]));
        std::shuffle(d.lines.begin(), d.lines.end(), random);
        for (auto& line : d.lines) if (random() & 1) std::swap(line.a, line.b);
        Result other;
        CHECK(other.run(d, areas.size() - 1) && same(r.faces, other.faces));
    }
    return true;
}

bool precision() {
    Result r;
    Drawing d;
    const auto x = 0x1p239;
    d.box(x,-x,std::nextafter(x,2*x),std::nextafter(-x,0.));
    d.box(-0x1p240,0,0,0x1p240);
    d.box(0,0,0x1p-240,0x1p-240);
    CHECK(r.run(d, 3));
    d = {};
    d.box(0,-1,1,1);
    d.line({0,0},{1,1});
    d.line({0,1},{1,-1});
    CHECK(r.run(d, 4));
    d = {};
    d.ring({{0,0},{1,1},{1,1-0x1p-52},{0,0x1p-52}});
    CHECK(r.run(d, 2));
    return true;
}

bool continuity() {
    Drawing d;
    d.box(0,0,10,10);
    Result coarse, fine;
    CHECK(coarse.run(d,1));
    Drawing base{coarse.graph.vertices,{}};
    for (const auto& edge : coarse.graph.edges) base.lines.push_back({edge.a, edge.b});
    auto added = base;
    added.line({5,0},{5,10});
    std::vector<Index> parents;
    CHECK(fine.run(added,2));
    CHECK(planarFaceParents(coarse.faces, fine.faces, fine.graph.fragments, parents));
    CHECK(parents == std::vector<Index>{0,1,1}); // Reverse the relation for deletion.
    auto broken = fine.graph.fragments;
    broken[0][0].reversed = !broken[0][0].reversed;
    PlanarFaceIssue issue;
    CHECK(!planarFaceParents(coarse.faces, fine.faces, broken, parents, &issue));
    CHECK(issue.reason == PlanarFaceError::invalidIncidence && parents == std::vector<Index>{0,1,1});
    added = base;
    added.box(3,3,7,7);
    CHECK(fine.run(added,2));
    CHECK(planarFaceParents(coarse.faces, fine.faces, fine.graph.fragments, parents));
    CHECK(parents == std::vector<Index>{0,1,1});
    base.points.push_back({0,5});
    CHECK(fine.run(base,1) && fine.faces.sides.size() == 5);
    CHECK(planarFaceParents(coarse.faces, fine.faces, fine.graph.fragments, parents));
    CHECK(parents == std::vector<Index>{0,1});
    // Cutting the shared edge and inserting a new island on the right
    // must keep its parent distinct from the face to its left.
    Drawing two;
    two.box(0,0,4,4);
    two.box(4,0,8,4);
    Result adjacent;
    CHECK(adjacent.run(two,2));
    Drawing split{adjacent.graph.vertices,{}};
    for (const auto& edge : adjacent.graph.edges) split.lines.push_back({edge.b, edge.a});
    split.box(5,1,7,3);
    split.line({0,2},{4,2});
    CHECK(fine.run(split,4));
    auto inherited = fine.graph.fragments;
    for (auto& chain : inherited) {
        std::reverse(chain.begin(), chain.end());
        for (auto& part : chain) part.reversed = !part.reversed;
    }
    CHECK(planarFaceParents(adjacent.faces, fine.faces, inherited, parents));
    const auto left = adjacent.side(1).left, right = adjacent.side(1).right;
    CHECK(parents[fine.side(7).left] == right && parents[fine.side(7).right] == right);
    CHECK(parents[fine.side(11).left] == left && parents[fine.side(11).right] == left);
    Result open;
    CHECK(open.run({},0));
    CHECK(planarFaceParents(open.faces, coarse.faces, {}, parents) && parents == std::vector<Index>{0,0});
    return true;
}

bool failures() {
    Drawing d;
    d.box(0,0,1,1);
    Result r;
    CHECK(r.run(d,1));
    PlanarFaces out = r.faces;
    PlanarFaceIssue issue;
    using Error = PlanarFaceError;
    const auto reject = [&](const PlanarSubdivision& bad, Error error) {
        CHECK(!extractPlanarFaces(bad, out, &issue));
        CHECK(issue.reason == error && same(out, r.faces));
        return true;
    };
    auto bad = r.graph;
    bad.edges[1].b = 50;
    CHECK(reject(bad, Error::invalidReference) && issue.edge == 1 && issue.vertex == 50);
    bad = r.graph;
    bad.vertices[0].x = std::numeric_limits<double>::quiet_NaN();
    CHECK(reject(bad, Error::numericRange));
    bad = r.graph;
    bad.fragments[0][0].edge = 5;
    CHECK(reject(bad, Error::invalidReference));
    bad = r.graph;
    bad.edges[1].sources.clear();
    CHECK(reject(bad, Error::invalidSubdivision));
    bad = r.graph;
    bad.edges[0].sources[0] = 40;
    CHECK(reject(bad, Error::invalidIncidence));
    bad = r.graph;
    bad.vertices[1] = {0.5,0};
    CHECK(reject(bad, Error::ambiguousDirection));
    CHECK(!extractPlanarFaces(r.graph, out, &issue, 7));
    CHECK(issue.reason == Error::capacity && same(out, r.faces));
    bool ok = false;
    std::thread other([&] {
        PlanarFaces copy;
        ok = extractPlanarFaces(r.graph, copy) && same(copy, r.faces);
    });
    const bool success = extractPlanarFaces(r.graph, out, &issue, 8);
    other.join();
    CHECK(ok && success && issue.reason == Error::none && same(out, r.faces));
    return true;
}
#undef CHECK
} // namespace

bool checkPlanarFaces() {
    return elementary() && nesting() && grids() && precision() && continuity() && failures();
}
