#include <vortex/render/first_person/walls/moving_surfaces.h>
#include <vortex/render/first_person/walls/leaf_quads.h>
#include <cstdlib>
#include <iostream>

using namespace vortex;
using namespace vortex::world;
using namespace vortex::first_person;
namespace p = vortex::perspective;

#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << "line " << __LINE__ << " " << #x << "\n";                                           \
            std::exit(1);                                                                                    \
        }                                                                                                    \
    } while (false)

void historical(MovingSurfaces& result, const Pose& pose, Point origin, const LeafMaterials& materials) {
    auto& faces = result.faces;
    auto& caps = result.caps;
    const double sign = materials.mirror ? -1 : 1;
    const double du = sign * materials.repeatU;
    const double u = materials.offsetU + (materials.mirror ? 1 : 0);
    for (const auto& leaf : pose) {
        const auto face = [&](Point a, Point b, FaceMaterial m, double start, double span) {
            const auto ray = prepareRaySurface(a, b, origin, m.material, 1);
            if (ray.facesCamera)
                faces.push_back({ray, leaf.bottom, leaf.top, m.masked, u + du * start, du * span,
                                 materials.offsetV + materials.repeatV * leaf.v,
                                 materials.repeatV * leaf.height});
        };
        const auto ring = leaf.corners();
        face(ring[3], ring[2], materials.front, leaf.u, leaf.span);
        face(ring[1], ring[0], materials.back, 1 - leaf.u - leaf.span, leaf.span);
        if (!leaf.thickness) continue;
        face(ring[0], ring[3], materials.side, 0, 1);
        face(ring[2], ring[1], materials.side, 0, 1);
        const auto n = leaf.normal();
        const auto length = std::hypot(leaf.line.a.x - leaf.line.b.x, leaf.line.a.y - leaf.line.b.y);
        for (const auto top : {true, false})
            caps.push_back({{ring[3].x - origin.x, ring[3].y - origin.y},
                            {n.y, -n.x},
                            n,
                            length,
                            leaf.thickness,
                            top ? leaf.top : leaf.bottom,
                            top ? materials.top : materials.bottom,
                            u + du * leaf.u,
                            du * leaf.span,
                            materials.offsetV,
                            materials.repeatV,
                            top});
    }
}

bool same(Point a, Point b) {
    return a.x == b.x && a.y == b.y;
}
void verify(const MovingSurfaces& ref, const MovingSurfaces& got) {
    CHECK(ref.faces.size() == got.faces.size() && ref.caps.size() == got.caps.size());
    for (std::size_t k = 0; k < ref.faces.size(); ++k) {
        const auto& a = ref.faces[k];
        const auto& b = got.faces[k];
        const auto& x = a.surface;
        const auto& y = b.surface;
        CHECK(same(x.start, y.start) && same(x.finish, y.finish) && same(x.edge, y.edge) &&
              same(x.delta, y.delta));
        CHECK(x.numerator == y.numerator && x.material == y.material && x.textureSpan == y.textureSpan);
        CHECK(x.facesCamera == y.facesCamera && a.bottom == b.bottom && a.top == b.top &&
              a.masked == b.masked);
        CHECK(a.u == b.u && a.v == b.v && a.du == b.du && a.dv == b.dv);
    }
    for (std::size_t k = 0; k < ref.caps.size(); ++k) {
        const auto& a = ref.caps[k];
        const auto& b = got.caps[k];
        CHECK(same(a.start, b.start) && same(a.axis, b.axis) && same(a.normal, b.normal));
        CHECK(a.length == b.length && a.thickness == b.thickness && a.z == b.z && a.top == b.top);
        CHECK(a.finish.masked == b.finish.masked && a.finish.material == b.finish.material);
        CHECK(a.u == b.u && a.v == b.v && a.du == b.du && a.dv == b.dv);
    }
}
// Test-only numerical oracle for the VE-019 perspective convention.
// It never loads an editor document or calls editor code.
void corner(const p::Quad& q, int i, Point pt, double z, double u, double v) {
    const auto& a = q.corners[i];
    CHECK(same(a.position.xy(), pt) && a.position.z == z && a.u == u && a.v == v);
    CHECK(q.tile.start == 97 && q.tag == 41);
}
unsigned checkQuads(const Pose& pose, const LeafUV& uv) {
    const double du = uv.repeatU * (uv.mirror ? -1. : 1.);
    const double u = uv.offsetU + (uv.mirror ? 1 : 0);
    unsigned total = 0;
    visitLeafFaces(
        pose, uv,
        [&](const LeafWall& f) {
            CHECK(f.part < pose.count);
            const auto& leaf = pose.parts[f.part];
            const auto ring = leaf.corners();
            const int n = static_cast<int>(f.side);
            CHECK(n >= 0 && n < 4);
            constexpr int edges[][2] = {{3, 2}, {1, 0}, {0, 3}, {2, 1}};
            const double left = u + du * (n == 0 ? leaf.u : n == 1 ? 1 - leaf.u - leaf.span : 0.);
            const double right = left + du * (n < 2 ? leaf.span : 1.);
            const double top = uv.offsetV + uv.repeatV * leaf.v;
            const double bottom = top + uv.repeatV * leaf.height;
            const auto q = p::leafQuad(f, {97, 3, 7}, 41);
            corner(q, 0, ring[edges[n][0]], leaf.bottom, left, bottom);
            corner(q, 1, ring[edges[n][1]], leaf.bottom, right, bottom);
            corner(q, 2, ring[edges[n][1]], leaf.top, right, top);
            corner(q, 3, ring[edges[n][0]], leaf.top, left, top);
            ++total;
        },
        [&](const LeafCap& f) {
            CHECK(f.part < pose.count && (f.side == LeafSide::top || f.side == LeafSide::bottom));
            const auto& leaf = pose.parts[f.part];
            const auto ring = leaf.corners();
            const auto q = p::leafQuad(f, {97, 3, 7}, 41);
            const bool top = f.side == LeafSide::top;
            for (int i = 0; i < 4; ++i) {
                const int k = top ? 3 - i : i;
                corner(q, i, ring[k], top ? leaf.top : leaf.bottom,
                       u + du * (leaf.u + (k == 1 || k == 2 ? leaf.span : 0)),
                       uv.offsetV + (k < 2 ? uv.repeatV : 0));
            }
            ++total;
        });
    unsigned expected = 0;
    for (const auto& leaf : pose)
        expected += leaf.thickness ? 6 : 2;
    CHECK(total == expected);
    return total;
}

int main() {
    unsigned cases = 0, quads = 0;
    const Point eyes[] = {{-100, 10}, {64, 140}, {148, -8}, {17, -75}};
    const Motion modes[] = {Motion::vertical,      Motion::horizontal, Motion::splitHorizontal,
                            Motion::splitVertical, Motion::hinge,      Motion::translation,
                            Motion::sequence};
    for (Motion motion : modes)
        for (bool reverse : {false, true})
            for (bool mirror : {false, true})
                for (double thickness : {0., 6.})
                    for (double phase : {0., .17, .5, .75, 1.}) {
                        Door door;
                        door.frame = {{-21, 8}, {74, 30}};
                        door.thickness = thickness;
                        door.motion = motion;
                        door.reverse = reverse;
                        door.offset = {13, 16};
                        door.lift = -13;
                        door.bottom = -9;
                        door.top = 59;
                        CHECK(door.valid());
                        const auto sample = pose(door, phase);
                        LeafMaterials m{{1, true}, {2, false}, {3, true}, {4, false}, {5, true},
                                        1.7,       .74,        -.3,       .32,        mirror};
                        if (motion == Motion::sequence)
                            m.front.material = static_cast<std::uint16_t>(21 + frameIndex(phase, 5));
                        quads += checkQuads(sample, {m.repeatU, m.repeatV, m.offsetU, m.offsetV, m.mirror});
                        for (auto eye : eyes) {
                            MovingSurfaces original, revised;
                            historical(original, sample, eye, m);
                            revised.append(sample, eye, m);
                            verify(original, revised);
                            ++cases;
                        }
                    }
    std::cout << "Classic: " << cases << " comparisons, Perspective: " << quads << " verified quads\n";
}
