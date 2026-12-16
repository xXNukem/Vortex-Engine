#include <vortex/render/first_person/planes/plane_regions.h>

#include <vortex/core/geometry/contour.h>
#include <vortex/core/geometry/planar_faces.h>
#include <vortex/core/geometry/planar_subdivision.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <optional>
#include <thread>
#include <vector>

namespace {
using namespace vortex::planes;

#define CHECK(condition) do { if (!(condition)) { \
    std::cerr << "Region check failed at line " << __LINE__ << ": " #condition << '\n'; \
    return false; \
} } while (false)

bool runs(const RegionSet& set, Row row, int width, const std::vector<RegionInterval>& expected) {
    std::vector<RegionInterval> out{{0, 1, 123}};
    CHECK(regionIntervals(set, row, width, out));
    CHECK(out.size() == expected.size());
    for (std::size_t i = 0; i < out.size(); ++i) {
        CHECK(out[i].begin == expected[i].begin && out[i].end == expected[i].end &&
              out[i].region == expected[i].region);
    }
    return true;
}

bool indexedRows() {
    std::vector<Contour> cells{{{-3,-5},{-1,40},{-3,40}}};
    for (double y = 0; y < 16; ++y)
        for (double x = 0; x < 12; ++x)
            cells.push_back({{x,y},{x+1,y},{x+1,y+1},{x,y+1}});
    RegionSet set;
    CHECK(set.replace(cells));
    for (int i = 0; i < 48; ++i) {
        const Row row{i%2 ? 18. : -4.,double(i%17),i%2 ? -.125 : .125,(i%7-3)*.125,1,false};
        std::vector<RegionInterval> out;
        CHECK(regionIntervals(set,row,200,out));
        std::size_t r = 0;
        for (int x = 0; x < 200; ++x) {
            if (r < out.size() && out[r].end == x) ++r;
            const auto at = set.locate({std::fma(x,row.stepX,row.x),std::fma(x,row.stepY,row.y)});
            if (r < out.size() && out[r].begin <= x) CHECK(at == out[r].region);
            else CHECK(!at);
        }
    }
    CHECK(set.replace({}) && runs(set,{0,0,1,0,1,false},100,{}));
    return true;
}

bool boundaries() {
    RegionSet set;
    Contour a{{-1, 0}, {1, 0}, {1, 2}, {-1, 2}}, b{{1, 0}, {4, 0}, {4, 2}, {1, 2}};
    const Row row{-2, 1, 1, 0, 1, false};
    CHECK(!set.size() && !set.locate({0, 0}) && runs(set, row, 9, {}));
    for (int pass = 0; pass < 8; ++pass) {
        if (pass == 4) std::reverse(a.begin(), a.end());
        std::rotate(a.begin(), a.begin() + 1, a.end());
        CHECK(set.replace({a, b}));
        CHECK(runs(set, row, 9, {{1, 4, 0}, {4, 7, 1}}));
        CHECK(runs(set, {-2, 0, 1, 0, 1, true}, 9, {{1, 4, 0}, {4, 7, 1}}));
        CHECK(runs(set, {6, 2, -1, 0, 1, false}, 9, {{2, 5, 1}, {5, 8, 0}}));
        CHECK(runs(set, {1, -2, 0, 1, 1, false}, 9, {{2, 5, 0}}));
        CHECK(set.locate({1, 0}) == 0 && set.locate({1, 2}) == 0);
        CHECK(set.locate({std::nextafter(1., 2.), 1}) == 1);
        CHECK(set.locate({std::nextafter(1., 0.), 1}) == 0);
        CHECK(!set.locate({0, std::nextafter(0., -1.)}));
        CHECK(set.replace({b, a}) && runs(set, row, 9, {{1, 3, 1}, {3, 7, 0}}));
    }
    CHECK(set.replace({a, {{1, 2}, {3, 2}, {1, 4}}}));
    CHECK(set.locate({1, 2}) == 0 && set.locate({1, 3}) == 1);
    CHECK(set.replace({b, {{-5, -1}, {-3, -1}, {-3, 2}, {-5, 2}}}));
    CHECK(runs(set, {-6, 1, 1, 0, 1, false}, 13, {{1, 4, 1}, {7, 11, 0}}));
    CHECK(set.replace({a, {{1, 0}, {3, 0}, {3, 2}, {1, 2}},
                       {{-1, 2}, {1, 2}, {3, 2}, {3, 4}, {-1, 4}}}));
    CHECK(runs(set, {-2, 2, 1, 0, 1, false}, 9, {{1, 4, 0}, {4, 6, 1}}));
    CHECK(set.replace({{{0, 0}, {5, 0}, {5, 4}, {4, 4}, {4, 1}, {1, 1}, {1, 4}, {0, 4}}}));
    CHECK(runs(set, {-2, 2, 1, 0, 1, false}, 9, {{2, 4, 0}, {6, 8, 0}}));
    CHECK(runs(set, row, 9, {{2, 8, 0}}));
    CHECK(!set.locate({2, 2}) && set.locate({2, 1}) == 0);
    CHECK(runs(set, {0.1, 0.1, 0.01, 0.01, 1, true}, 32, {{0, 32, 0}}));
    CHECK(runs(set, {2, 2, 0.01, 0, 1, false}, 32, {}));
    CHECK(set.replace({{{0, 0}, {4, 4}, {0, 4}}, {{4, 4}, {0, 0}, {4, 0}}}));
    CHECK(runs(set, {-1, -1, 1, 1, 1, false}, 7, {{1, 6, 0}}));
    CHECK(runs(set, {-1, 0, 1, 0, 1, false}, 7, {{1, 2, 0}, {2, 6, 1}}));
    CHECK(runs(set, {0, 0, 1, -1, 1, false}, 1, {{0, 1, 0}}));
    CHECK(set.replace({{{0, 2}, {1, 0}, {2, 2}}}));
    CHECK(runs(set, {0, 0, 1, 0, 1, false}, 3, {{1, 2, 0}}));
    CHECK(runs(set, {0.5, 0, 1, 0, 1, false}, 3, {}));
    return true;
}

bool invalidInputs() {
    const double inf = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    RegionSet set;
    Contour box{{0, 0}, {4, 0}, {4, 4}, {0, 4}};
    CHECK(set.replace({box}));
    const auto rejects = [&](const std::vector<Contour>& rings, RegionError reason) {
        RegionIssue a, b;
        CHECK(!set.replace(rings, &a) && !set.replace(rings, &b));
        CHECK(a.reason == reason && a.region == rings.size() - 1);
        CHECK(a.reason == b.reason && a.region == b.region && a.edge == b.edge &&
              a.otherRegion == b.otherRegion && a.otherEdge == b.otherEdge);
        CHECK(set.size() == 1 && set.locate({2, 2}) == 0);
        return true;
    };
    CHECK(rejects({{}}, RegionError::degenerate));
    CHECK(rejects({{{0, 0}, {1, 1}}}, RegionError::degenerate));
    CHECK(rejects({{{0, 0}, {1, 0}, {0, 0}}}, RegionError::degenerate));
    CHECK(rejects({{{0, 0}, {1, 0}, {2, 0}}}, RegionError::degenerate));
    CHECK(rejects({{{0, 0}, {2, 0}, {1, 0}, {1, 1}}}, RegionError::degenerate));
    CHECK(rejects({{{0, 0}, {2, 2}, {2, 0}, {0, 2}}}, RegionError::selfContact));
    CHECK(rejects({{{0, 0}, {2, 0}, {2, 2}, {1, 0}, {0, 2}}}, RegionError::selfContact));
    CHECK(rejects({{{0, 0}, {1, 0}, {2, nan}}}, RegionError::nonFinite));
    CHECK(rejects({{{0, 0}, {inf, 0}, {2, 1}}}, RegionError::nonFinite));
    CHECK(rejects({{{0, 0}, {0x1p241, 0}, {1, 1}}}, RegionError::numericRange));
    CHECK(rejects({{{0, 0}, {0x1p-241, 0}, {1, 1}}}, RegionError::numericRange));
    CHECK(rejects({box, box}, RegionError::overlap));
    CHECK(rejects({box, {{0, 4}, {4, 4}, {4, 0}, {0, 0}}}, RegionError::overlap));
    CHECK(rejects({box, {{1, 1}, {2, 1}, {2, 2}}}, RegionError::overlap));
    CHECK(rejects({box, {{-1, 2}, {2, -1}, {6, 2}}}, RegionError::overlap));
    CHECK(rejects({box, {{2, 4}, {3, 5}, {1, 5}}}, RegionError::partialEdge));
    CHECK(rejects({box, {{2, 4}, {4, 4}, {4, 5}}}, RegionError::partialEdge));
    CHECK(rejects({{{0, 0}, {4, 0}, {5, 2}, {4, 4}, {0, 4}, {-1, 2}},
                   {{0, 0}, {5, 2}, {0, 4}}}, RegionError::overlap));
    RegionIssue issue;
    CHECK(!set.replace({box, {{2, 4}, {3, 5}, {1, 5}}}, &issue));
    CHECK(issue.region == 1 && issue.edge == 0 && issue.otherRegion == 0 && issue.otherEdge == 2);
    CHECK(!set.locate({nan, 1}) && !set.locate({0, inf}));
    CHECK(set.replace({}, &issue) && !set.size() && issue.reason == RegionError::none && !issue.region);
    std::vector<RegionInterval> output;
    const auto invalid = [&](Row row, int width = 2) {
        output.assign(1, {0, 1, 0});
        return !regionIntervals(set, row, width, output) && output.empty();
    };
    CHECK(invalid({0, 1, 1, 0, 1, false}, 0) && invalid({0, 1, 0, 0, 1, false}));
    CHECK(invalid({0, 1, inf, 0, 1, false}) && invalid({nan, 1, 1, 0, 1, false}));
    CHECK(invalid({0, 1, 1, 0, 0, false}) && invalid({0, 1, 1, 0, nan, false}));
    CHECK(invalid({0, 1, 0x1p240, 0, 1, false}, 3));
    return true;
}

bool precision() {
    RegionSet set;
    constexpr double base = 0x1p50;
    CHECK(set.replace({{{base, base}, {base + 2, base}, {base + 2, base + 2}}}));
    CHECK(runs(set, {base - 1, base - 1, 0.25, 0.25, 1, false}, 17, {{4, 13, 0}}));
    CHECK(set.locate({base + 1, base + 1}) == 0 && !set.locate({base + 1, base + 1.25}));
    const double next = std::nextafter(1., 2.);
    CHECK(vortex::contourSide({0, 0}, {1, next}, {next, 1 + 0x1p-51}) == -1);
    CHECK(vortex::contourSide({-1, -1}, {1, 1}, {0, std::nextafter(0., 1.)}) == 1);
    CHECK(set.replace({{{0, 0}, {1, next}, {next, 1 + 0x1p-51}}}));
    CHECK(set.locate({1, next}) == 0);
    CHECK(set.replace({{{0, 0}, {0x1p-240, 0}, {0, 0x1p-240}}}));
    CHECK(set.locate({0x1p-241, 0x1p-241}) == 0);
    CHECK(set.replace({{{-2, -2}, {2, -2}, {2, 2}, {-2, 2}}}));
    constexpr int width = std::numeric_limits<int>::max();
    CHECK(runs(set, {-double(width - 1), 0, 1, 0, 1, false}, width, {{width - 3, width, 0}}));
    CHECK(set.replace({{{-3, -3}, {3, 3}, {-3, 3}}, {{-3, -3}, {3, -3}, {3, 3}}}));
    CHECK(runs(set, {0, 0, 1e-9, 1e-9, 1, false}, width, {{0, width, 0}}));
    CHECK(runs(set, {0, 0, 0.1, std::nextafter(0.1, 0.), 1, false}, 4,
               {{0, 1, 0}, {1, 4, 1}}));
    const auto verify = [&]() {
        std::vector<RegionInterval> spans;
        for (int i = 0; i < 80; ++i) {
            const auto row = projectRow({0, 0, i * 0.07}, {65, 50, 20, 1, 2}, i % 50);
            CHECK(row && regionIntervals(set, *row, 65, spans));
            std::size_t run = 0;
            for (int x = 0; x < 65; ++x) {
                if (run < spans.size() && spans[run].end == x) ++run;
                const double px = std::fma(x, row->stepX, row->x), py = std::fma(x, row->stepY, row->y);
                std::optional<std::size_t> expected;
                if (std::abs(px) <= 3 && std::abs(py) <= 3) expected = py >= px ? 0 : 1;
                CHECK(set.locate({px, py}) == expected);
                if (run < spans.size() && spans[run].begin <= x) CHECK(expected == spans[run].region);
                else CHECK(!expected);
            }
        }
        return true;
    };
    bool parallel = false;
    std::thread reader([&] { parallel = verify(); });
    const bool local = verify();
    reader.join();
    return local && parallel;
}

// Sources follow each ring counterclockwise. Resolve its left face through
// provenance so tests never rely on the extraction order of bounded faces.
struct Drawing {
    vortex::PlanarSubdivision graph;
    vortex::PlanarFaces faces;
    std::vector<std::size_t> ids;

    bool build(const std::vector<Contour>& rings, const std::vector<Contour>& lines = {}) {
        Contour points;
        std::vector<vortex::IndexedSegment> segments;
        ids.clear();
        for (const auto& ring : rings) {
            ids.push_back(segments.size());
            const auto first = points.size();
            for (std::size_t i = 0; i < ring.size(); ++i) {
                points.push_back(ring[i]);
                segments.push_back({first + i, first + (i + 1) % ring.size()});
            }
        }
        for (const auto& line : lines) {
            segments.push_back({points.size(), points.size() + 1});
            points.insert(points.end(), line.begin(), line.end());
        }
        CHECK(vortex::buildPlanarSubdivision(points, segments, graph));
        CHECK(vortex::extractPlanarFaces(graph, faces));
        for (auto& i : ids) {
            const auto use = graph.fragments.at(i).front();
            const auto pair = faces.sides.at(use.edge);
            i = use.reversed ? pair.right : pair.left;
        }
        return true;
    }
};

Contour square(double x, double y, double side) {
    return {{x,y},{x+side,y},{x+side,y+side},{x,y+side}};
}

bool nested() {
    RegionSet set;
    const Row mid{-1,5,1,0,1,false};
    const auto outer = square(0,0,10), inner = square(3,3,4);
    Drawing d;
    CHECK(d.build({outer}) && set.replaceFaces(d.graph, d.faces, d.ids));
    RegionSet simple;
    CHECK(simple.replace({outer}));
    for (const auto* snapshot : {&simple, &set}) {
        CHECK(runs(*snapshot, mid, 13, {{1,12,0}}));
        CHECK(snapshot->locate({0,0}) == 0 && !snapshot->locate({12,5}));
    }
    CHECK(d.build({outer, inner}));
    const auto a = d.ids[0], b = d.ids[1];
    CHECK(set.replaceFaces(d.graph, d.faces, {a,b}) && set.size() == 2);
    CHECK(runs(set, mid, 13, {{1,5,0},{5,8,1},{8,12,0}}));
    CHECK(runs(set, {11,5,-1,0,1,true}, 13, {{1,5,0},{5,8,1},{8,12,0}}));
    CHECK(runs(set, {-1,3,1,0,1,false}, 13, {{1,12,0}}));
    CHECK(runs(set, {-1,7,1,0,1,false}, 13, {{1,12,0}}));
    CHECK(runs(set, {-1,7,1,-1,1,false}, 13, {{1,8,0}})); // Tangent at (3,3).
    CHECK(set.locate({3,5}) == 0 && set.locate({7,7}) == 0);
    for (double x : {3.,7.}) {
        const auto inside = std::nextafter(x, 5.);
        const auto outside = std::nextafter(x, x == 3 ? 0. : 10.);
        CHECK(set.locate({inside,5}) == 1 && set.locate({outside,5}) == 0);
        CHECK(runs(set, {inside,5,0,1,1,false}, 1, {{0,1,1}}));
        CHECK(runs(set, {outside,5,0,1,1,false}, 1, {{0,1,0}}));
    }
    int counts[2]{};
    for (int x = 0; x < 10; ++x) {
        for (int y = 0; y < 10; ++y) {
            const auto id = set.locate({x + .5, y + .5});
            CHECK(id && *id == std::size_t(x >= 3 && x < 7 && y >= 3 && y < 7));
            ++counts[*id];
        }
    }
    CHECK(counts[0] == 84 && counts[1] == 16);
    CHECK(set.replaceFaces(d.graph, d.faces, {b,a}));
    CHECK(runs(set, mid, 13, {{1,4,1},{4,9,0},{9,12,1}}));
    CHECK(runs(set, {-1,3,1,0,1,false}, 13, {{1,4,1},{4,9,0},{9,12,1}}));
    CHECK(runs(set, {-1,7,1,-1,1,false}, 13, {{1,4,1},{4,5,0},{5,8,1}}));
    CHECK(set.replaceFaces(d.graph, d.faces, {a}));
    CHECK(runs(set, mid, 13, {{1,5,0},{8,12,0}}));
    CHECK(!set.locate({5,5}) && set.locate({3,5}) == 0);
    CHECK(!set.replace({outer, inner}) && !set.locate({5,5}));
    const auto saved = set;
    CHECK(set.replaceFaces(d.graph, d.faces, {}) && !set.size() && runs(set, mid, 13, {}));
    for (const double delta : {-20.,0x1p50}) {
        CHECK(d.build({square(delta,delta,10), square(delta+3,delta+3,4)}));
        CHECK(set.replaceFaces(d.graph, d.faces, d.ids));
        CHECK(runs(set, {delta-1,delta+5,1,0,1,true}, 13, {{1,5,0},{5,8,1},{8,12,0}}));
    }
    CHECK(runs(saved, mid, 13, {{1,5,0},{8,12,0}}));
    return true;
}

bool components() {
    Drawing d;
    RegionSet set;
    const auto outer = square(0,0,10), inner = square(3,3,4);
    CHECK(d.build({outer, inner, square(4,4,2), square(1,1,1), square(2,2,1)}));
    CHECK(set.replaceFaces(d.graph, d.faces, d.ids));
    CHECK(set.locate({1.5,1.5}) == 3 && set.locate({2.5,2.5}) == 4 && set.locate({2,2}) == 0);
    CHECK(runs(set, {0,0,0.5,0.5,1,false}, 11, {{0,3,0},{3,4,3},{4,5,0},{5,6,4},
                                                {6,7,0},{7,9,1},{9,11,2}}));
    CHECK(set.replaceFaces(d.graph, d.faces, {d.ids[0], d.ids[2]}));
    CHECK(!set.locate({3.5,5}) && set.locate({4,5}) == 1 && set.locate({5,5}) == 1);
    CHECK(d.build({outer, {{0,0},{8,2},{2,8}}, square(2,2,1)}));
    CHECK(set.replaceFaces(d.graph, d.faces, d.ids) && set.locate({0,0}) == 0);
    CHECK(runs(set, {0,0,1,1,1,false}, 11, {{0,1,0},{1,5,1},{5,11,0}}));

    const Contour bridge{{0,5},{3,5}};
    CHECK(d.build({outer,inner}, {bridge, {{1,1},{1,2}}, {{10,2},{9,2}}}));
    CHECK(d.faces.faces.size() == 3 && set.replaceFaces(d.graph, d.faces, d.ids));
    CHECK(runs(set, {0,5,1,0,1,false}, 11, {{0,4,0},{4,7,1},{7,11,0}}));
    CHECK(d.build({outer,inner}, {bridge, {{7,5},{10,5}}}));
    CHECK(d.faces.faces.size() == 4 && set.replaceFaces(d.graph, d.faces, {1,2,3}));
    std::vector<int> counts(3);
    for (int x = 0; x < 10; ++x) {
        for (int y = 0; y < 10; ++y) {
            const auto owner = set.locate({x+.5,y+.5});
            CHECK(owner);
            ++counts.at(*owner);
        }
    }
    std::sort(counts.begin(), counts.end());
    CHECK(counts == std::vector<int>({16,42,42}));

    const Contour u{{0,0},{5,0},{5,4},{4,4},{4,1},{1,1},{1,4},{0,4}};
    CHECK(d.build({u, square(.25,1.75,.5)}));
    CHECK(set.replaceFaces(d.graph, d.faces, {d.ids[0]}));
    CHECK(runs(set, {0,2,.25,0,1,false}, 21, {{0,2,0},{3,5,0},{16,21,0}}));
    return true;
}

bool faceErrors() {
    Drawing d;
    CHECK(d.build({square(0,0,10),square(3,3,4)}));
    RegionSet set;
    FaceRegionIssue issue;
    using Error = FaceRegionError;
    const auto a = d.ids[0];
    CHECK(set.replaceFaces(d.graph, d.faces, {a}, &issue, 8));
    const auto reject = [&](const Drawing& bad, Error expected) {
        CHECK(!set.replaceFaces(bad.graph, bad.faces, bad.ids, &issue));
        CHECK(issue.reason == expected && set.size() == 1 && !set.locate({5,5}) && set.locate({0,0}) == 0);
        return true;
    };
    CHECK(!set.replaceFaces(d.graph, d.faces, {a}, &issue, 7) && issue.reason == Error::capacity);
    Drawing separate;
    CHECK(separate.build({square(0,0,10), square(3,13,4)}));
    separate.graph = d.graph;
    CHECK(reject(separate, Error::invalidIncidence));
    auto bad = d;
    auto& reversed = bad.faces.faces[0].inner.front();
    std::reverse(reversed.begin(), reversed.end());
    for (auto& use : reversed) {
        use.reversed = !use.reversed;
        auto& sides = bad.faces.sides[use.edge];
        std::swap(sides.left, sides.right);
    }
    CHECK(reject(bad, Error::invalidBoundary));
    bad = d;
    bad.ids = {a,a};
    CHECK(reject(bad, Error::duplicateFace) && issue.face == a);
    bad.ids = {0};
    CHECK(reject(bad, Error::invalidFace));
    bad.ids = {99};
    CHECK(reject(bad, Error::invalidFace));
    bad = d;
    bad.faces.faces[a].inner.clear();
    CHECK(reject(bad, Error::invalidIncidence));
    bad = d;
    bad.faces.faces[a].outer[1].edge = 100;
    CHECK(reject(bad, Error::invalidBoundary) && issue.edge == 100);
    bad = d;
    std::swap(bad.faces.faces[a].outer[1], bad.faces.faces[a].outer[2]);
    CHECK(reject(bad, Error::invalidBoundary));
    bad = d;
    bad.faces.sides.pop_back();
    CHECK(reject(bad, Error::invalidIncidence));
    bad = d;
    bad.faces.sides[0].left = 77;
    CHECK(reject(bad, Error::invalidIncidence));
    bad = d;
    bad.graph.edges[0].b = 77;
    CHECK(reject(bad, Error::invalidGeometry));
    bad = d;
    bad.graph.vertices[0].x = std::numeric_limits<double>::quiet_NaN();
    CHECK(reject(bad, Error::invalidGeometry));
    bad = d;
    auto& hole = bad.faces.faces[a].inner.front();
    std::reverse(hole.begin()+1, hole.end());
    CHECK(reject(bad, Error::invalidBoundary));
    CHECK(set.replaceFaces(d.graph, d.faces, d.ids, &issue) && issue.reason == Error::none);
    return true;
}
#undef CHECK
} // namespace

bool checkPlaneRegions() {
    return indexedRows() && boundaries() && invalidInputs() && precision() && nested() && components() && faceErrors();
}
