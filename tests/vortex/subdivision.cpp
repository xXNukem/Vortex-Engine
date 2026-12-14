#include <vortex/core/geometry/planar_subdivision.h>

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
using Points = std::vector<Point>;
using Lines = std::vector<IndexedSegment>;
using Indices = std::vector<std::size_t>;

#define CHECK(...) do { if (!(__VA_ARGS__)) { \
    std::cerr << "Subdivision check failed at " << __LINE__ << ": " #__VA_ARGS__ << '\n'; \
    return false; \
} } while (false)

bool sameGeometry(const PlanarSubdivision& a, const PlanarSubdivision& b) {
    if (a.vertices.size() != b.vertices.size() || a.edges.size() != b.edges.size()) return false;
    for (std::size_t i = 0; i < a.vertices.size(); ++i)
        if (a.vertices[i].x != b.vertices[i].x || a.vertices[i].y != b.vertices[i].y) return false;
    for (std::size_t i = 0; i < a.edges.size(); ++i)
        if (a.edges[i].a != b.edges[i].a || a.edges[i].b != b.edges[i].b) return false;
    return true;
}

bool checkUses(const PlanarSubdivision& result, const Lines& input) {
    CHECK(result.fragments.size() == input.size());
    std::vector<Indices> sources(result.edges.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        auto vertex = result.inputVertices.at(input[i].a);
        for (const auto& fragment : result.fragments[i]) {
            const auto& edge = result.edges.at(fragment.edge);
            CHECK(edge.a < edge.b && edge.b < result.vertices.size());
            CHECK(vertex == (fragment.reversed ? edge.b : edge.a));
            vertex = fragment.reversed ? edge.a : edge.b;
            sources[fragment.edge].push_back(i);
        }
        CHECK(vertex == result.inputVertices.at(input[i].b));
    }
    Lines normalized;
    for (std::size_t i = 0; i < result.edges.size(); ++i) {
        const auto& edge = result.edges[i];
        CHECK(!sources[i].empty() && edge.sources == sources[i]);
        normalized.push_back({edge.a, edge.b});
    }
    PlanarSubdivision repeated;
    CHECK(buildPlanarSubdivision(result.vertices, normalized, repeated));
    CHECK(sameGeometry(result, repeated));
    return true;
}

bool drawings() {
    CHECK(segmentContact({0,0},{1,0},{2,0},{3,0}) == SegmentContact::disjoint);
    CHECK(segmentContact({0,0},{1,0},{1,0},{1,1}) == SegmentContact::endpoint);
    CHECK(segmentContact({0,0},{1,0},{1,0},{0,0}) == SegmentContact::reversed);
    CHECK(segmentContact({0,0},{1,0},{0,0},{1,0}) == SegmentContact::identical);
    CHECK(segmentContact({0,0},{2,0},{3,0},{1,0}) == SegmentContact::interiorEndpoint);
    CHECK(segmentContact({0,0},{2,0},{1,0},{1,1}) == SegmentContact::interiorEndpoint);
    CHECK(segmentContact({0,0},{2,0},{1,-1},{1,1}) == SegmentContact::crossing);
    PlanarSubdivision out;
    CHECK(buildPlanarSubdivision({}, {}, out) && out.edges.empty() && out.vertices.empty());
    const auto check = [&](const Points& points, const Lines& lines, std::size_t v, std::size_t e) {
        CHECK(buildPlanarSubdivision(points, lines, out));
        CHECK(out.vertices.size() == v && out.edges.size() == e && checkUses(out, lines));
        auto reverse = lines;
        std::reverse(reverse.begin(), reverse.end());
        for (auto& line : reverse) std::swap(line.a, line.b);
        PlanarSubdivision other;
        CHECK(buildPlanarSubdivision(points, reverse, other) && sameGeometry(out, other));
        return checkUses(other, reverse);
    };
    CHECK(check({{0,0},{1,1}}, {{0,1}}, 2, 1));
    CHECK(check({{-2,0},{-1,0},{-1,2},{0,0},{2,0},{-1,-0.0}}, {{0,1},{5,2},{3,4}}, 5, 3));
    CHECK(out.inputVertices[1] == out.inputVertices[5]);
    const Points square{{0,0},{10,0},{10,10},{0,10}};
    CHECK(check(square, {{0,2},{3,1}}, 5, 4));
    CHECK(out.vertices[2].x == 5 && out.vertices[2].y == 5);
    CHECK(out.fragments[0].size() == 2 && out.fragments[1].size() == 2);
    CHECK(out.edges[0].b == 2 && out.edges[1].b == 2 && out.edges[2].a == 2 && out.edges[3].a == 2);
    CHECK(check(square, {{0,1},{1,2},{2,3},{3,0},{0,2}}, 4, 5));
    CHECK(check(square, {{0,1},{1,2},{2,3},{3,0},{0,2},{3,1}}, 5, 8));
    CHECK(check({{0,0},{10,0},{5,0},{5,5}}, {{0,1},{2,3}}, 4, 3));
    CHECK(out.inputVertices[2] == 1 && out.fragments[0].size() == 2 && out.fragments[1].size() == 1);
    CHECK(check({{0,0},{10,0},{5,0},{15,0}}, {{0,1},{2,3}}, 4, 3));
    CHECK(out.edges[0].sources == Indices{0} && out.edges[1].sources == Indices{0,1}
          && out.edges[2].sources == Indices{1});
    CHECK(check({{0,0},{10,0}}, {{0,1},{0,1},{1,0}}, 2, 1));
    CHECK(out.edges[0].sources == Indices{0,1,2} && out.fragments[2][0].reversed);
    CHECK(check({{0,0},{10,0},{5,0},{15,0},{7,-1},{7,1},{7,0},{8,1}},
                {{0,1},{3,2},{1,0},{4,5},{6,7}}, 8, 7));
    CHECK(out.edges[1].sources == Indices{0,1,2});
    CHECK(check({{0,0},{5,0},{2,0}}, {{0,1}}, 3, 2));
    return true;
}

bool numeric() {
    const Points concurrent{{0,0},{1,1},{0,1},{1,-1},{-1,1},{1,0}};
    Lines lines{{0,1},{2,3},{4,5}};
    PlanarSubdivision base;
    CHECK(buildPlanarSubdivision(concurrent, lines, base));
    CHECK(base.vertices.size() == 7 && base.edges.size() == 6);
    CHECK(base.vertices[3].x == 1.0 / 3 && base.vertices[3].y == 1.0 / 3);
    const auto verify = [&]() {
        auto order = lines;
        std::mt19937 rng(1202);
        for (int k = 0; k < 48; ++k) {
            std::shuffle(order.begin(), order.end(), rng);
            for (auto& segment : order) if (rng() & 1) std::swap(segment.a, segment.b);
            PlanarSubdivision out;
            CHECK(buildPlanarSubdivision(concurrent, order, out));
            CHECK(sameGeometry(base, out) && checkUses(out, order));
        }
        return true;
    };
    bool parallel = false;
    std::thread reader([&] { parallel = verify(); });
    const auto local = verify();
    reader.join();
    CHECK(local && parallel);

    PlanarSubdivision out;
    const auto near = std::nextafter(1., 2.);
    CHECK(buildPlanarSubdivision({{0,0},{1,0},{near,0},{2,0}}, {{0,1},{2,3}}, out));
    CHECK(out.vertices.size() == 4 && out.edges.size() == 2 && out.vertices[2].x == near);
    CHECK(buildPlanarSubdivision({{0,0},{1,1},{0,0x1p-52},{1,1-0x1p-52}}, {{0,1},{2,3}}, out));
    CHECK(out.vertices[2].x == .5 && out.vertices[2].y == .5);
    const double m = 0x1p240;
    CHECK(buildPlanarSubdivision({{-m,-m},{m,m},{-m,m},{m,-m}}, {{0,1},{2,3}}, out));
    CHECK(out.vertices[2].x == 0 && out.vertices[2].y == 0);
    // Exact half-ulp ties, with the even significand on alternating sides.
    for (double x : {1., near}) {
        const auto next = std::nextafter(x, 2.);
        CHECK(buildPlanarSubdivision({{0,0},{2,0},{x,-1},{next,1}}, {{0,1},{2,3}}, out));
        const auto& edge = out.edges.at(out.fragments[0][0].edge);
        CHECK(out.vertices.at(edge.b).x == (x == 1 ? x : next));
    }
    return true;
}

bool contactsAndFailures() {
    PlanarSubdivision out;
    SubdivisionIssue issue;
    const Lines lines{{0,1},{2,3}};
    CHECK(buildPlanarSubdivision({{0,0},{1,2},{1,2},{0,0}}, lines, out, &issue,
                                 {{0,{1,0}},{1,{1,0}},{0,{-3,0}},{0,{4,4}}}));
    CHECK(out.vertices.size() == 3 && out.edges.size() == 2);
    CHECK(out.contactVertices == Indices{1,1,0,2} && checkUses(out, lines));
    CHECK(out.vertices[1].x == .2 && out.vertices[1].y == .4);
    // A non-dyadic projection need not be exactly collinear in binary64.
    // Reuse its shared index to connect a third segment without a tolerance.
    CHECK(buildPlanarSubdivision({{0,0},{1,3},{1,0}}, {{0,1}}, out, &issue, {{0,{1,0}}}));
    CHECK(out.vertices[1].x == .1 && out.vertices[1].y == .3 && out.contactVertices.at(0) == 1);
    PlanarSubdivision attached;
    CHECK(buildPlanarSubdivision(out.vertices, {{0,1},{1,out.inputVertices[1]},{out.inputVertices[2],1}}, attached));
    CHECK(attached.vertices.size() == 4 && attached.edges.size() == 3);
    const auto before = out;
    const auto reject = [&](const Points& points, const Lines& segments, SubdivisionError error) {
        CHECK(!buildPlanarSubdivision(points, segments, out, &issue));
        CHECK(issue.reason == error && sameGeometry(before, out) && before.contactVertices == out.contactVertices);
        return true;
    };
    using Error = SubdivisionError;
    CHECK(reject({{0,0}}, {{0,1}}, Error::invalidEndpoint));
    CHECK(issue.segment == 0 && issue.point == 1);
    CHECK(reject({{0,0},{0,0}}, {{0,1}}, Error::degenerate));
    CHECK(reject({{std::numeric_limits<double>::quiet_NaN(),0}}, {}, Error::nonFinite));
    CHECK(reject({{0,std::numeric_limits<double>::infinity()}}, {}, Error::nonFinite));
    CHECK(reject({{0x1p241,1}}, {}, Error::numericRange));
    CHECK(reject({{0x1p-241,1}}, {}, Error::numericRange));
    const auto tiny = 0x1p-240;
    CHECK(reject({{0,0},{tiny,tiny},{0,tiny},{tiny,0}}, lines, Error::unrepresentable));
    CHECK(reject({{0,0},{2,0},{1,-1},{std::nextafter(1.,2.),1},{1,0}}, lines, Error::collapsed));
    CHECK(reject({{0,0},{2,0},{1,-1},{std::nextafter(1.,2.),1},{1,-1},{1,1}},
                 {{0,1},{2,3},{4,5}}, Error::collapsed));
    CHECK(issue.segment == 2 && issue.otherSegment == 1);
    // The rounded (1/3,1) would make (1/6,1/2) lie on a previously disjoint piece.
    CHECK(reject({{0,0},{1,3},{0,1},{1,1},{1./6,.5}}, lines, Error::inconsistent));
    CHECK(!buildPlanarSubdivision({}, {}, out, &issue, {{0,{0,0}}}));
    CHECK(issue.reason == Error::invalidContact && issue.contact == 0);
    CHECK(!buildPlanarSubdivision({{0,0},{10,10},{0,10},{10,0}}, lines, out, &issue, {}, 3));
    CHECK(issue.reason == Error::capacity && sameGeometry(out, before));
    CHECK(buildPlanarSubdivision({}, {}, out, &issue, {}, 0));
    CHECK(issue.reason == Error::none && !issue.segment && out.vertices.empty());
    return true;
}

// Independent integer oracle. Each slanted line goes from (x,-a) to
// (x+1,b), so its intercept is (x(a+b)+a)/(a+b), rounded in one division.
bool generated() {
    std::mt19937 random(0x12d2a);
    for (int pass = 0; pass < 60; ++pass) {
        Points points{{-20,0},{20,0}};
        Lines lines{{0,1}};
        std::vector<double> expected;
        for (int x = -18; x < 19; x += 3) {
            const int a = 1 + int(random() % 997), b = 1 + int(random() % 997);
            expected.push_back(double(x * (a + b) + a) / (a + b));
            lines.push_back({points.size(), points.size() + 1});
            points.push_back({double(x), -double(a)});
            points.push_back({double(x + 1), double(b)});
        }
        PlanarSubdivision out;
        CHECK(buildPlanarSubdivision(points, lines, out) && checkUses(out, lines));
        CHECK(out.fragments[0].size() == expected.size() + 1);
        for (std::size_t i = 0; i < expected.size(); ++i) {
            const auto p = out.vertices.at(out.edges.at(out.fragments[0][i].edge).b);
            CHECK(p.x == expected[i] && p.y == 0);
        }
    }
    return true;
}
#undef CHECK
} // namespace

bool checkSubdivision() {
    return drawings() && numeric() && contactsAndFailures() && generated();
}
