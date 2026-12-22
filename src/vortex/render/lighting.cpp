#include "vortex/render/lighting.h"
#include "vortex/render/first_person/render_workers.h"
#include "worker_pool.h"
#include "light_environment.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <exception>
#include <utility>
#include <unordered_map>

namespace vortex::lighting {
namespace {
using namespace perspective;
using spatial::cross;
using spatial::dot;
using spatial::length;
using spatial::unit;
using Id = std::uint64_t;
struct Box {
    Vector lo, hi;
    void add(Vector p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    bool meets(const Box& b) const {
        return hi.x >= b.lo.x && hi.y >= b.lo.y && hi.z >= b.lo.z && lo.x <= b.hi.x && lo.y <= b.hi.y &&
               lo.z <= b.hi.z;
    }
};
// Build both corners from the endpoints. In an inlined point query MSVC
// 19.52 can read the previous stack contents when expanding a one-point box.
Box bounds(Vector a, Vector b) {
    return {{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)},
            {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}};
}
Box bounds(const Quad& q) {
    Box b{q.corners[0].position, q.corners[0].position};
    for (const auto& v : q.corners)
        b.add(v.position);
    return b;
}
struct Emitter {
    Geometry geometry;
    Vector n, u, v;
    explicit Emitter(const Geometry& g)
        : geometry(g), n(g.direction()), u{-std::sin(g.yaw), std::cos(g.yaw), 0}, v(cross(n, u)) {}
    // Bound the rectangular aperture along each world axis. Inflating Z
    // by the full diagonal would collect many unreachable receivers.
    Box reach() const {
        const auto& g=geometry;
        if (g.shape != Shape::Rectangle) {
            const double r=g.radius+std::hypot(g.width,g.height);
            const Vector span{r,r,r};
            return {g.position-span,g.position+span};
        }
        const auto extent=[&](double a,double b) {
            return g.radius+.5*(std::abs(a)*g.width+std::abs(b)*g.height);
        };
        const Vector span{extent(u.x,v.x),extent(u.y,v.y),extent(u.z,v.z)};
        return {g.position-span,g.position+span};
    }
    // Lower bound on distance to the aperture. The enclosing box is
    // conservative for tilted rectangles and exact for point sources.
    bool reaches(const Box& box) const {
        const auto& g = geometry;
        const auto gap = [&](double lo, double hi, double p, double a, double b) {
            const double extent = g.shape == Shape::Rectangle
                ? .5 * (std::abs(a) * g.width + std::abs(b) * g.height) : 0.;
            return std::max(0., std::max(lo - p, p - hi) - extent);
        };
        const auto x = gap(box.lo.x, box.hi.x, g.position.x, u.x, v.x);
        const auto y = gap(box.lo.y, box.hi.y, g.position.y, u.y, v.y);
        const auto z = gap(box.lo.z, box.hi.z, g.position.z, u.z, v.z);
        // Receivers are biased by 1e-5 along the normal.
        const auto radius = g.radius + 2e-5;
        return x*x + y*y + z*z <= radius*radius;
    }
    double gain(Vector d, double attenuation) const {
        const auto& g = geometry;
        if (g.shape == Shape::Rectangle) {
            d = d - u * std::clamp(dot(d, u), -g.width * .5, g.width * .5);
            d = d - v * std::clamp(dot(d, v), -g.height * .5, g.height * .5);
        }
        const auto r = length(d);
        if (r >= g.radius) return 0;
        const double a = std::pow(1 - r / g.radius, g.falloff * attenuation);
        if (r < 1e-10 || g.shape == Shape::Omni) return a;
        const auto z = dot(d, n);
        if (z <= 0) return 0;
        if (g.shape == Shape::Directional || g.shape == Shape::Rectangle)
            return a * (z / r) * (g.side + (1 - g.side) * std::pow(z / r, g.power));
        const double x = dot(d, u) / std::tan(.5 * g.horizontal);
        const double y = dot(d, v) / std::tan(.5 * g.vertical);
        const double f = std::sqrt(x * x + y * y) / z;
        if (f >= 1) return 0;
        const auto p = std::min(1., (1 - f) / std::max(1e-9, 1 - g.inner));
        return a * p * p * (3 - 2 * p) * (g.shape == Shape::Beam ? std::pow(1 - f * f, g.power) : 1.);
    }
};
Color through(const Quad& q, const Catalog& atlas, spatial::Ray ray, const Surface& s, Color value,
              bool includeEnd = false) {
    if (!s.response.cast || s.billboard) return value;
    const auto& a = q.corners[0];
    for (int j = 1; j <= 2; ++j) {
        const auto& b = q.corners[j];
        const auto& c = q.corners[j + 1];
        const auto h = intersect(ray, a.position, b.position, c.position);
        if (!h || h->t <= 1e-7 || h->t >= (includeEnd ? 1 + 1e-7 : 1 - 1e-7)) continue;
        const auto u = a.u + (b.u - a.u) * h->u + (c.u - a.u) * h->v;
        const auto v = a.v + (b.v - a.v) * h->u + (c.v - a.v) * h->v;
        return (atlas.sample(q.tile, u, v) & 255) ? value * s.response.transmission : value;
    }
    return value;
}
unsigned pack(Color c) {
    return (c.rgb() << 8) | 255;
}
Color unpack(unsigned c) {
    return {float(c >> 24) / 255, float((c >> 16) & 255) / 255, float((c >> 8) & 255) / 255};
}
void mix(Id& value, Id n) {
    value = (value ^ n) * 1099511628211ULL;
}
void mixPoint(Id& key, Vector p) {
    for (auto v : {p.x, p.y, p.z})
        mix(key, std::hash<double>{}(v));
}
struct Face {
    Quad q;
    Surface policy;
    Box box;
    Vector normal;
    Id key{}, mask{};
    unsigned w{}, h{};
    std::size_t offset{};
    unsigned sharedJoints{};
    Vector point(double x, double y) const {
        const auto& c = q.corners;
        if (policy.billboard) return (c[0].position + c[2].position) * .5;
        return perspective::point(q, x, y) + normal * 1e-5;
    }
};
// Exact, coplanar grid corners surrounded on both tangents have no
// unambiguous "inside" direction. Keep their direct-light probe on the
// shared vertex. Only the normal offset remains, so transverse partitions
// still occlude. Keep the inward bias on the perimeter of the mesh.
void alignJoints(std::vector<Face>& faces) {
    struct Hash {
        std::size_t operator()(const std::array<double,6>& key) const {
            Id hash=0;
            for (auto v:key) mix(hash,std::hash<double>{}(v));
            return hash;
        }
    };
    using Key=std::array<double,6>;
    std::unordered_map<Key,unsigned,Hash> sides;
    sides.reserve(faces.size());
    const auto key=[](const Face& f, Vector p) {
        return Key{p.x,p.y,p.z,f.normal.x,f.normal.y,f.normal.z};
    };
    for (const auto& f:faces) {
        if (f.policy.billboard) continue;
        const auto middle = (f.q.corners[0].position+f.q.corners[2].position)*.5;
        for (const auto& vertex:f.q.corners) {
            const auto v = middle-vertex.position;
            auto& mask=sides[key(f,vertex.position)];
            mask |= (v.x>0) | (v.x<0)<<1 | (v.y>0)<<2 | (v.y<0)<<3 | (v.z>0)<<4 | (v.z<0)<<5;
        }
    }
    for (auto& f:faces) {
        if (f.policy.billboard) continue;
        for (unsigned j=0;j<4;++j) {
            const auto mask=sides.at(key(f,f.q.corners[j].position));
            if (mask==15 || mask==51 || mask==60) f.sharedJoints |= 1u<<j;
        }
        if (f.sharedJoints) mix(f.key,f.sharedJoints);
    }
}
struct Node {
    Box box;
    std::size_t begin, end, right{};
};
// Median-split tree over actual surface boxes, including caps and sloping XY edges.
struct Index {
    std::vector<std::size_t> order;
    std::vector<Node> nodes;
    void build(const std::vector<Face>& faces, std::size_t begin, std::size_t end) {
        if (begin == end) return;
        auto box = faces[order[begin]].box;
        for (auto i = begin + 1; i < end; ++i) {
            box.add(faces[order[i]].box.lo);
            box.add(faces[order[i]].box.hi);
        }
        const auto id = nodes.size();
        nodes.push_back({box, begin, end});
        if (end - begin <= 6) return;
        const auto d = box.hi - box.lo;
        auto centre = [&](auto i) {
            const auto v = faces[i].box.lo + faces[i].box.hi;
            return d.x >= d.y && d.x >= d.z ? v.x : d.y >= d.z ? v.y : v.z;
        };
        const auto middle = (begin + end) / 2;
        std::nth_element(order.begin() + begin, order.begin() + middle, order.begin() + end,
                         [&](auto i, auto j) { return centre(i) < centre(j); });
        build(faces, begin, middle);
        nodes[id].right = nodes.size();
        build(faces, middle, end);
    }
    template <class Callback>
    bool visitWhile(const Box& box, const Callback& visitFace, std::size_t id = 0) const {
        if (nodes.empty() || !nodes[id].box.meets(box)) return true;
        const auto& node = nodes[id];
        if (node.right)
            return visitWhile(box, visitFace, id + 1) && visitWhile(box, visitFace, node.right);
        for (auto i = node.begin; i < node.end; ++i)
            if (!visitFace(order[i])) return false;
        return true;
    }
};
struct Contribution {
    std::size_t index{};
    Id key{}, source{};
    Color energy{};
    std::vector<Color> samples;
    bool used{};
};
struct Patch {
    std::size_t face;
    Emitter source;
    Contribution* result;
    std::vector<std::size_t> blockers;
    unsigned taps;
};
template <class Trace>
Color incoming(const Emitter& e, Vector at, double attenuation, bool occluded, Trace trace) {
    const auto& g = e.geometry;
    const auto d = at - g.position;
    const auto a = e.gain(d, attenuation);
    if (!a) return {};
    if (!g.shadows || !occluded) return white * a;
    const unsigned taps = g.softness > 0 ? 4u : 1u;
    Color sum{};
    for (unsigned j = 0; j < taps; ++j) {
        const auto off = taps > 1 ? g.softness * .35 : 0;
        const auto origin =
            g.position + e.u * (g.width * off * (j & 1 ? 1 : -1)) + e.v * (g.height * off * (j & 2 ? 1 : -1));
        sum = sum + trace(origin);
    }
    return sum * (a / taps);
}
// Strict separating-axis test between a vertical segment and the part of
// the floor/ceiling influenced by this probe. A wall on the tile boundary
// does not cut its interior. U and V follow X and +/-Y respectively.
bool cutsFootprint(const Face& floor, const Face& wall, Vector at) {
    if (wall.normal.z != 0 || wall.box.lo.z > at.z || wall.box.hi.z < at.z) return false;
    const auto& box = floor.box;
    const double dx = (box.hi.x - box.lo.x) / std::max(1u, floor.w - 1);
    const double dy = (box.hi.y - box.lo.y) / std::max(1u, floor.h - 1);
    const double x0 = std::max(box.lo.x, at.x - dx), x1 = std::min(box.hi.x, at.x + dx);
    const double y0 = std::max(box.lo.y, at.y - dy), y1 = std::min(box.hi.y, at.y + dy);
    if (wall.box.lo.x >= x1 || wall.box.hi.x <= x0 || wall.box.lo.y >= y1 || wall.box.hi.y <= y0)
        return false;
    const auto n = wall.normal;
    const auto centre = Vector{(x0+x1)*.5, (y0+y1)*.5, at.z};
    const auto radius = (std::abs(n.x)*(x1-x0) + std::abs(n.y)*(y1-y0))*.5;
    return std::abs(dot(n, centre-wall.q.corners[0].position)) < radius;
}

Color probe(const Face& face, const Patch& p, const std::vector<Face>& faces, const Catalog& atlas, double x,
            double y, double attenuation) {
    const auto& e = p.source;
    const auto& g = e.geometry;
    const auto at = face.point(x, y);
    if (!face.policy.billboard && dot(at - g.position, face.normal) > 0) return {};
    return incoming(e, at, attenuation, !p.blockers.empty(), [&](Vector origin) {
        const spatial::Ray ray{origin, at - origin};
        // Include the endpoint tolerance used by through(). A blocker can
        // still cut the wider interpolation footprint outside this segment.
        const auto end = at + ray.direction * 1e-7;
        const auto path = bounds(origin, end);
        Color color = white;
        for (auto k : p.blockers) {
            const auto& b = faces[k];
            // Cutouts have real holes and finite silhouettes. Only solid
            // partitions can conservatively reject an entire probe footprint.
            if (face.policy.guardXY && !b.q.tile.width && cutsFootprint(face, b, at)) return Color{};
            // The receiver was removed from the candidate set. A different
            // surface touching this probe (a sliding leaf, for example) must
            // still stop bilinear interpolation into the adjacent half-cell.
            if (!b.box.meets(path)) continue;
            color = through(b.q, atlas, ray, b.policy, color, !face.policy.billboard);
            if (color == Color{}) break;
        }
        return color;
    });
}
}
Color transmission(Vector from, Vector to, const Batch& faces, const Catalog& atlas,
                   const std::vector<Surface>& surfaces) {
    Color gain = white;
    for (const auto& q : faces) {
        gain =
            through(q, atlas, {from, to - from}, q.tag < surfaces.size() ? surfaces[q.tag] : Surface{}, gain);
        if (gain == Color{}) break;
    }
    return gain;
}
double weight(const Geometry& g, Vector target, double attenuation) {
    return Emitter(g).gain(target - g.position, attenuation);
}
std::uint32_t Map::shade(std::size_t face, double u, double v, std::uint32_t rgba) const {
    const auto offset = words[2 * face];
    const auto size = dimensions(face);
    const auto w = size[0], h = size[1];
    const double x = std::clamp(u, 0., 1.) * (w - 1), y = std::clamp(v, 0., 1.) * (h - 1);
    const unsigned i = unsigned(x), j = unsigned(y), k = offset + i + j * w;
    const double a = x - i, b = y - j;
    const auto row = [&](unsigned index) {
        return unpack(words[index]) * (1 - a) + unpack(words[index + (i + 1 < w)]) * a;
    };
    return pack((energyOnly ? white : unpack(rgba)) * (row(k) * (1 - b) + row(k + (j + 1 < h ? w : 0)) * b));
}

struct Field::State {
    std::vector<Face> faces;
    Index index, actors;
    std::optional<Id> fixedRevision;
    Id selectionRevision{};
    std::size_t fixedCount{}, fixedMaterials{};
    template <class Callback> void visitWhile(const Box& box, const Callback& callback) const {
        if (index.visitWhile(box, callback)) actors.visitWhile(box, callback);
    }
    template <class Callback> void visit(const Box& box, const Callback& callback) const {
        visitWhile(box, [&](std::size_t i) {
            callback(i);
            return true;
        });
    }
    Map field;
    Statistics stats;
    std::optional<Id> revision;
    std::map<std::pair<Id, Id>, Contribution> cache;
    std::vector<std::vector<Contribution*>> inputs;
    std::vector<Patch> jobs;
    // Serial scratch for the visibility key. Copy only on a cache miss,
    // keeping each queued patch independent until all workers have joined.
    struct Blocker {
        std::size_t index;
        Box box;
        Id mask;
    };
    std::vector<Blocker> nearby;
    std::vector<std::size_t> candidates;
    std::vector<std::pair<const Patch*, unsigned>> rows;
    std::size_t queued{};
    std::vector<unsigned char> dirty, pending;
    std::map<Id, Geometry> shapes;
    std::map<Id, Color> energies;
    Color ambient{};
    DiffuseGrid environment;
    Mode mode{};
    double spacing{}, attenuation{};
    bool stableLayout{};
    Id isolate{};
    std::vector<Light> materials;
    // The mask identity includes oriented geometry, transmission and UV cutouts.
    // Compare the ordered list, ignoring all non-occluding actors.
    struct Occluder {
        Id mask;
        Box box;
    };
    std::vector<Occluder> movingMasks, nextMasks;
    std::optional<Box> changedMasks;
    std::vector<Box> changes;
    bool affected(const Box& box) const {
        if (!changedMasks || !changedMasks->meets(box)) return false;
        // Bound the scan for a wholesale scene replacement.
        return changes.size()>128 || std::any_of(changes.begin(),changes.end(),
                                                [&](const Box& b){return b.meets(box);});
    }
    std::vector<Face> previous;
    bool sameReceivers{};
    bool prepare(const Batch& fixed, const Batch& moving, const Catalog& atlas,
                 const std::vector<Surface>& rules, std::optional<Id> identity) {
        const bool shared = identity && identity == fixedRevision && fixedCount == fixed.size();
        fixedRevision.reset();
        previous.clear();
        if (shared) previous.assign(faces.begin() + fixedCount, faces.end());
        faces.resize(shared ? fixedCount : 0);
        materials.resize(shared ? fixedMaterials : 0);
        faces.reserve(fixed.size() + moving.size());
        std::map<std::tuple<unsigned, unsigned, unsigned>, Id> masks;
        std::map<Id, unsigned> occurrences;
        const auto signature = [&](const Face& f) {
            const auto t = f.q.tile;
            if (t.width && (!t.height || t.start > atlas.rgba.size() ||
                            std::uint64_t(t.width) * t.height > atlas.rgba.size() - t.start))
                throw std::invalid_argument("Invalid light mask tile");
            auto it = masks.try_emplace({t.start, t.width, t.height}, 0);
            if (it.second) {
                auto& hash = it.first->second;
                for (std::size_t k = 0; k < std::size_t(t.width) * t.height; ++k)
                    if (!(atlas.rgba[t.start + k] & 255)) mix(hash, k + 1);
                if (hash) {
                    mix(hash, t.width);
                    mix(hash, t.height);
                }
            }
            Id stamp = f.key;
            if (it.first->second) {
                mix(stamp, it.first->second);
                for (const auto& v : f.q.corners)
                    mixPoint(stamp, {v.u, v.v, 0});
            }
            mixPoint(stamp, {f.policy.response.transmission.r, f.policy.response.transmission.g, f.policy.response.transmission.b});
            return stamp;
        };
        const auto append = [&](const Batch& batch, Index& tree, Id domain) {
            occurrences.clear();
            const auto first = faces.size();
            for (const auto& q : batch) {
                const auto& c = q.corners;
                const auto rule = q.tag < rules.size() ? rules[q.tag] : Surface{};
                const auto& m = rule.response;
                const auto normal = unit(cross(c[2].position - c[0].position, c[3].position - c[1].position));
                Face f{q, rule, bounds(q), normal};
                if (rule.billboard) {
                    const auto centre = f.point(.5, .5);
                    f.box = {centre, centre};
                    mixPoint(f.key, centre);
                } else {
                    for (auto v : c)
                        mixPoint(f.key, v.position);
                }
                mix(f.key, domain);
                mix(f.key, rule.billboard);
                if (rule.guardXY) mix(f.key, 1);
                mix(f.key, occurrences[f.key]++);
                if (m.cast && !rule.billboard && !(m.transmission == white)) {
                    f.mask = signature(f);
                }
                if (!(m.emission == Color{})) {
                    Light l;
                    l.id = f.key | (Id{1} << 63);
                    l.position = f.point(.5, .5) + normal * .01;
                    l.color = m.emission;
                    l.radius = m.range;
                    l.width = l.height = 0;
                    if (!rule.billboard) {
                        l.shape = Shape::Directional;
                        l.yaw = std::atan2(normal.y, normal.x);
                        l.pitch = std::asin(std::clamp(normal.z, -1., 1.));
                    }
                    materials.push_back(l);
                }
                faces.push_back(f);
            }
            tree.nodes.clear();
            tree.order.resize(batch.size());
            std::iota(tree.order.begin(), tree.order.end(), first);
            tree.build(faces, 0, batch.size());
        };
        if (!shared) {
            append(fixed, index, 1);
            alignJoints(faces);
            fixedCount = fixed.size();
            fixedMaterials = materials.size();
        }
        append(moving, actors, 2);
        sameReceivers = shared && previous.size() == moving.size();
        for (std::size_t i = 0; sameReceivers && i < previous.size(); ++i) {
            const auto& old = previous[i];
            auto& current = faces[fixedCount + i];
            // A moved shadow-only face still reserves exactly one word.
            // Its mask bounds, not its receiver key, invalidate incident paths.
            sameReceivers = old.policy.response.receive == current.policy.response.receive &&
                            (!current.policy.response.receive || old.key == current.key);
            current.w = old.w;
            current.h = old.h;
            current.offset = old.offset;
        }
        nextMasks.clear();
        for (auto k = fixedCount; k < faces.size(); ++k)
            if (faces[k].mask) nextMasks.push_back({faces[k].mask, faces[k].box});
        changedMasks.reset();
        changes.clear();
        const auto include = [&](const Box& box) {
            changes.push_back(box);
            if (!changedMasks) changedMasks = box;
            changedMasks->add(box.lo);
            changedMasks->add(box.hi);
        };
        if (shared && selectionRevision!=atlas.selectionRevision) {
            for (std::size_t i=0;i<fixedCount;++i) {
                auto& f=faces[i];
                const auto t=fixed[i].tile;
                auto& old=f.q.tile;
                if (old.start==t.start && old.width==t.width && old.height==t.height) continue;
                if (!f.mask) {
                    old = t; // visible() can also query non-shadow-casting faces.
                    continue;
                }
                // Keep the receiver key, static BVH and light probes. Only
                // contributions crossing a changed cutout can be stale.
                old = t;
                const auto stamp = signature(f);
                if (f.mask != stamp) {
                    f.mask = stamp;
                    include(f.box);
                }
            }
        }
        selectionRevision=atlas.selectionRevision;
        // Include both ends of a move, including disappearing leaves. Reordering
        // or a changed count only makes the bounds more conservative.
        for (std::size_t k = 0; k < std::max(movingMasks.size(), nextMasks.size()); ++k) {
            const bool before = k < movingMasks.size(), after = k < nextMasks.size();
            if (before && after && movingMasks[k].mask == nextMasks[k].mask) continue;
            if (before) include(movingMasks[k].box);
            if (after) include(nextMasks[k].box);
        }
        movingMasks.swap(nextMasks);
        fixedRevision = identity;
        return shared;
    }

    void dimensions(Face& f) const {
        const auto& c = f.q.corners;
        const auto size = [&](int a, int b, int x, int y) {
            if (f.policy.billboard) return 1u;
            const auto d =
                std::max(length(c[a].position - c[b].position), length(c[x].position - c[y].position));
            return 1u + unsigned(std::clamp(std::ceil(d / spacing), 1., 1024.));
        };
        f.w = size(0, 1, 2, 3);
        f.h = size(0, 3, 1, 2);
    }
    void changeEnergy(Id id, Color energy) {
        for (auto it = cache.lower_bound({id, 0}); it != cache.end() && it->first.first == id; ++it) {
            auto& entry = it->second;
            entry.energy = energy;
            dirty[entry.index] = 1;
        }
    }
    // Detach only one source's contributions. Leave its visibility keys
    // resident until collect has matched unchanged source-receiver paths.
    void detach(Id id, std::size_t& memory) {
        auto it = cache.lower_bound({id, 0});
        if (it == cache.end() || it->first.first != id) return;
        --stats.influencing;
        for (; it != cache.end() && it->first.first == id; ++it) {
            auto& entry = it->second;
            auto& list = inputs[entry.index];
            list.erase(std::remove(list.begin(), list.end(), &entry), list.end());
            entry.used = false;
            memory -= entry.samples.size() * sizeof(Color);
            dirty[entry.index] = 1;
        }
    }
    // One ordered list for the light, then narrow it to each receiver.
    // Preserve the original face order for transmission and cache keys.
    void gather(const Light& light, Box reach) {
        nearby.clear();
        if (!light.shadows) return;
        const auto r = std::hypot(light.width, light.height) * light.softness;
        reach.add(light.position - Vector{r, r, r});
        reach.add(light.position + Vector{r, r, r});
        visit(reach, [&](std::size_t i) {
            const auto& f = faces[i];
            if (f.mask && f.box.meets(reach) &&
                dot(light.position - f.q.corners[0].position, f.normal) >= -r)
                nearby.push_back({i, f.box, f.mask});
        });
        std::sort(nearby.begin(), nearby.end(),
                  [](const Blocker& a, const Blocker& b) { return a.index < b.index; });
    }
    bool schedule(const Emitter& e, const Box& reach, std::size_t i, Contribution& entry,
                  bool moved, bool reuseVisibility, const Settings& settings) {
        const auto& light = e.geometry;
        const auto& f = faces[i];
        const auto count = std::size_t(f.w) * f.h;
        const unsigned taps = light.softness > 0 ? 4u : 1u;
        candidates.clear();
        Id key = f.key;
        if (reuseVisibility && !moved && entry.samples.size() == count) {
            key = entry.key;
        } else if (light.shadows) {
            const auto clip = [&](Vector p) {
                return Vector{std::clamp(p.x, reach.lo.x, reach.hi.x),
                              std::clamp(p.y, reach.lo.y, reach.hi.y),
                              std::clamp(p.z, reach.lo.z, reach.hi.z)};
            };
            Box path{clip(f.box.lo), clip(f.box.hi)};
            const auto r = std::hypot(light.width, light.height) * light.softness;
            path.add(light.position - Vector{r, r, r});
            path.add(light.position + Vector{r, r, r});
            for (const auto& blocker : nearby) {
                if (blocker.index == i || !blocker.box.meets(path)) continue;
                candidates.push_back(blocker.index);
                mix(key, blocker.mask);
            }
        }
        if (moved || entry.key != key || entry.samples.size() != count) {
            if (settings.work && stats.rays && stats.rays + count * taps > settings.work) {
                ++stats.pending;
                pending[i] = 1;
                dirty[i] = true;
                return false;
            }
            entry.samples.resize(count);
            entry.key = key;
            stats.rays += count * taps;
            if (queued == jobs.size()) jobs.push_back({i, e, &entry, {}, taps});
            auto& job = jobs[queued++];
            job.face = i;
            job.source = e;
            job.result = &entry;
            job.taps = taps;
            job.blockers.assign(candidates.begin(), candidates.end());
            ++stats.misses;
            dirty[i] = true;
        } else
            ++stats.hits;
        return true;
    }
    // A changed blocker cannot move the receivers or alter source reach.
    // Keep contribution pointers, offsets and sorted receiver lists intact.
    void refreshShadows(const Light& light, const Settings& settings) {
        if (!light.shadows) return;
        const Emitter emitter(light);
        const auto reach = emitter.reach();
        gather(light, reach);
        auto it = cache.lower_bound({light.id, 0});
        for (; it != cache.end() && it->first.first == light.id; ++it) {
            auto& entry = it->second;
            schedule(emitter, reach, entry.index, entry, false, false, settings);
        }
    }
    void collect(const Light& light, Color energy, bool moved, const Settings& settings,
                 std::size_t& memory, bool reuseVisibility) {
        if (settings.isolate && light.id != settings.isolate) return;
        const Emitter e(light);
        const auto reach = e.reach();
        gather(light, reach);
        reuseVisibility = reuseVisibility && (!changedMasks || !changedMasks->meets(reach));
        bool affects = false;
        visit(reach, [&](std::size_t i) {
            auto& f = faces[i];
            if (!f.box.meets(reach) || !f.policy.response.receive) return;
            // Compact maps derive their offsets from the original receiver set.
            if (settings.stableLayout && !e.reaches(f.box)) return;
            if (!f.policy.billboard && dot(light.position - f.q.corners[0].position, f.normal) < 0) return;
            affects = true;
            dimensions(f);
            const auto count = std::size_t(f.w) * f.h;
            memory += count * sizeof(Color);
            if (memory > settings.cacheBytes)
                throw std::length_error("Light cache budget reached. Increase spacing.");
            auto& entry = cache[{light.id, f.key}];
            if (!schedule(e, reach, i, entry, moved, reuseVisibility, settings)) return;
            if (entry.index != i || !(energy == entry.energy)) dirty[i] = true;
            entry.index = i;
            entry.energy = energy;
            entry.used = true;
            entry.source = light.id;
            auto& list = inputs[i];
            const auto position =
                std::lower_bound(list.begin(), list.end(), light.id,
                                 [](const Contribution* left, Id id) { return left->source < id; });
            list.insert(position, &entry);
        });
        if (affects) ++stats.influencing;
    }
    Color trace(Vector from, Vector to, const Catalog& atlas) const {
        const auto box = bounds(from, to);
        const spatial::Ray segment{from, to - from};
        Color value = white;
        visitWhile(box, [&](std::size_t i) {
            const auto& f = faces[i];
            if (f.mask && f.box.meets(box))
                value = through(f.q, atlas, segment, f.policy, value);
            // Only complete occlusion makes all remaining intersections irrelevant.
            return !(value == Color{});
        });
        return value;
    }
    void compose(std::size_t i) {
        auto& f = faces[i];
        const auto& response = f.policy.response;
        const auto base = response.receive ? f.policy.ambient.value_or(ambient) : white;
        auto* output = field.words.data() + f.offset;
        const auto size = std::size_t(f.w) * f.h;
        for (std::size_t j = 0; j < size; ++j) {
            Color c = mode == Mode::Visibility ? Color{} : screen(base, response.self);
            const bool isolated = environment.isolated();
            if (isolated || (environment.active() && response.receive && mode != Mode::Visibility)) {
                const auto row = j / f.w;
                const double u = f.w > 1 ? double(j % f.w) / (f.w - 1) : .5;
                const double v = f.h > 1 ? double(row) / (f.h - 1) : .5;
                // Keep samples on the owning side of a cell boundary.
                const auto at = f.point(std::clamp(u, .0001, .9999), std::clamp(v, .0001, .9999));
                const auto fill = environment.sample(at, f.policy.billboard ? Vector{} : f.normal);
                c = isolated ? fill : screen(c, fill);
            }
            if (!isolated)
                for (auto* input : inputs[i]) {
                    const auto gain = input->samples[j];
                    c = screen(c, mode == Mode::Visibility ? gain : gain * input->energy);
                }
            if (mode == Mode::Pending && pending[i]) c = {1, .25f, .04f};
            const auto value = pack(c);
            if (output[j] != value) {
                dirty[i] = 2;
                output[j] = value;
            }
        }
    }
};

Field::Field() : state_(std::make_unique<State>()) {}
Field::~Field() = default;
Field::Field(Field&&) noexcept = default;
Field& Field::operator=(Field&&) noexcept = default;
Color Field::throughput(Vector from, Vector to, const Catalog& atlas) const {
    const auto& s = *state_;
    return s.revision ? s.trace(from, to, atlas) : Color{};
}
bool Field::visible(Vector from, Vector to, const Catalog& atlas) const {
    return !(throughput(from,to,atlas) == Color{});
}
Color Field::sample(Vector at, const Catalog& atlas) const {
    const auto& s = *state_;
    if (!s.revision || !std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z)) return {};
    const auto ambient = s.environment.sample(at, {});
    if (s.environment.isolated()) return ambient;
    Color result = s.mode == Mode::Visibility ? Color{} : screen(s.ambient, ambient);
    for (const auto& [id, g] : s.shapes) {
        if (s.isolate && id != s.isolate) continue;
        const auto d = at - g.position;
        const auto reach = g.radius + (g.shape == Shape::Rectangle ? g.width + g.height : 0);
        if (dot(d, d) >= reach * reach) continue;
        const auto energy = s.mode == Mode::Visibility ? white : s.energies.at(id);
        if (energy == Color{}) continue;
        const auto gain = incoming(Emitter(g), at, s.attenuation, true,
                                   [&](Vector origin) { return s.trace(origin, at, atlas); });
        result = screen(result, energy * gain);
    }
    return result;
}
const Statistics& Field::stats() const {
    return state_->stats;
}
const Map& Field::map() const {
    return state_->field;
}
void Field::update(const Batch& fixed, const Batch& moving, const Catalog& atlas,
                   const std::vector<Surface>& rules, Id scene, const std::vector<Light>& lights,
                   double seconds, const Settings& settings, first_person::RenderWorkers* workers) {
    if (!(settings.spacing > 0 && std::isfinite(settings.spacing) && settings.ambient.valid() &&
          settings.attenuation >= 0 && settings.attenuation <= 32 && std::isfinite(seconds)))
        throw std::invalid_argument("Invalid light settings");
    auto& s = *state_;
    const bool reset = s.revision != scene || s.fixedRevision != settings.fixedRevision;
    // Failed publication invalidates all dependencies touched by this call.
    struct Guard {
        State& data;
        int depth = std::uncaught_exceptions();
        ~Guard() {
            if (std::uncaught_exceptions() > depth) {
                data.revision.reset();
                data.fixedRevision.reset();
                data.cache.clear();
                data.field.words.clear();
                ++data.field.revision;
            }
        }
    } guard{s};
    const bool shared = reset && s.prepare(fixed, moving, atlas, rules, settings.fixedRevision);
    const bool envSwitch = s.environment.active() != bool(settings.environment);
    const bool resize = s.stableLayout != settings.stableLayout || settings.spacing != s.spacing || settings.attenuation != s.attenuation || envSwitch;
    const bool incremental = (settings.stableLayout || settings.environment) && (!reset || (shared && s.sameReceivers)) && !resize &&
                             settings.isolate == s.isolate && !s.stats.pending && !settings.work &&
                             s.revision;
    bool rebuild = reset || resize || settings.isolate != s.isolate || s.stats.pending;
    const auto count = s.faces.size();
    s.dirty.assign(count, (reset && !shared) || !(s.ambient == settings.ambient) || s.mode != settings.mode ||
                              s.mode == Mode::Pending);
    if (shared) std::fill(s.dirty.begin() + s.fixedCount, s.dirty.end(), 1);
    const bool fullEnvironment = envSwitch || (reset && !shared) || resize;
    const auto region = shared ? s.changedMasks : std::nullopt;
    const bool resetGrid = s.environment.update(
        settings, fullEnvironment, [&](Vector a, Vector b) { return s.trace(a, b, atlas); },
        [&](Vector a, Vector b) { return region && region->meets({a, b}); },
        [&](Vector a, Vector b) { s.visit({a, b}, [&](std::size_t i) { s.dirty[i] = 1; }); },
        [&](std::size_t count, const auto& fn) {
            detail::forRanges(workers ? workers->pool_.get() : nullptr, count, 64, fn);
        },
        bool(region));
    if (fullEnvironment || resetGrid) std::fill(s.dirty.begin(), s.dirty.end(), 1);
    s.ambient = settings.ambient;
    s.mode = settings.mode;
    s.isolate = settings.isolate;
    s.stableLayout = settings.stableLayout;
    s.spacing = settings.spacing;
    s.attenuation = settings.attenuation;
    std::map<Id, std::pair<const Light*, Color>> sources;
    for (const auto* group : {&lights, static_cast<const std::vector<Light>*>(&s.materials)}) {
        for (const auto& l : *group) {
            if (!l.valid() || !sources.emplace(l.id, std::make_pair(&l, l.energy(seconds))).second)
                throw std::invalid_argument("Invalid or duplicate light");
            const auto it = s.shapes.find(l.id);
            if (it == s.shapes.end() || it->second.key() != l.key()) rebuild = true;
        }
    }
    if (incremental || !rebuild) {
        for (const auto& pair : sources) {
            const auto old = s.energies.find(pair.first);
            if (old != s.energies.end() && !(old->second == pair.second.second))
                s.changeEnergy(pair.first, pair.second.second);
        }
    }
    s.energies.clear();
    for (const auto& pair : sources)
        s.energies.emplace(pair.first, pair.second.second);
    if (s.shapes.size() != sources.size()) rebuild = true;
    if (!reset) s.changedMasks.reset();
    const bool reuseVisibility = (!reset || shared) && !s.stats.pending;
    s.stats.rays = s.stats.misses = s.stats.hits = s.stats.transferred = 0;
    auto& map = s.field;
    bool headerChanged = false;
    if (rebuild) {
        s.revision.reset();
        std::size_t memory = 0;
        if (incremental)
            memory = s.stats.bytes - map.words.size() * sizeof(unsigned);
        else
            s.stats = {};
        s.queued = 0;
        if (reset && !shared) {
            s.jobs.clear();
            s.candidates.clear();
        }
        s.pending.assign(count, 0);
        s.inputs.resize(count);
        if (incremental) {
            for (auto it = s.shapes.begin(); it != s.shapes.end();) {
                if (sources.count(it->first)) {
                    ++it;
                    continue;
                }
                s.detach(it->first, memory);
                s.cache.erase(s.cache.lower_bound({it->first, 0}),
                              s.cache.upper_bound({it->first, UINT64_MAX}));
                it = s.shapes.erase(it);
            }
            for (const auto& [id, data] : sources) {
                const auto& l = *data.first;
                const auto old = s.shapes.find(id);
                const bool moved = old == s.shapes.end() || old->second.key() != l.key();
                const auto range = l.radius + std::hypot(l.width, l.height);
                const Vector extent{range, range, range};
                if (!moved) {
                    if (region && s.affected({l.position - extent, l.position + extent}))
                        s.refreshShadows(l, settings);
                    continue;
                }
                s.detach(id, memory);
                s.collect(l, data.second, moved, settings, memory, reuseVisibility);
                s.shapes[id] = l;
                auto it = s.cache.lower_bound({id, 0});
                while (it != s.cache.end() && it->first.first == id) {
                    if (it->second.used)
                        ++it;
                    else
                        it = s.cache.erase(it);
                }
            }
            s.stats.hits = s.cache.size() - s.stats.misses;
        } else {
            for (auto& list : s.inputs)
                list.clear();
            for (auto& f : s.faces) {
                f.w = f.h = 1;
                if ((s.stableLayout || s.environment.active()) && !f.policy.billboard && f.policy.response.receive) {
                    // Keep offsets stable when a light crosses into a new cell.
                    s.dimensions(f);
                }
            }
            for (auto& item : s.cache)
                item.second.used = false;
            std::map<Id, Geometry> next;
            for (const auto& item : sources) {
                const auto& l = *item.second.first;
                const auto old = s.shapes.find(l.id);
                s.collect(l, item.second.second,
                          resize || old == s.shapes.end() || old->second.key() != l.key(), settings, memory,
                          reuseVisibility);
                next.emplace(l.id, l);
            }
            for (auto it = s.cache.begin(); it != s.cache.end();) {
                if (!it->second.used) {
                    if (it->second.index < count) s.dirty[it->second.index] = 1;
                    it = s.cache.erase(it);
                } else
                    ++it;
            }
            s.shapes.swap(next);
        }
        s.jobs.erase(s.jobs.begin() + s.queued, s.jobs.end());
        // Split large patches into rows, keeping the worker queue allocation-free.
        auto& rows = s.rows;
        rows.clear();
        for (const auto& p : s.jobs)
            for (unsigned j = 0; j < s.faces[p.face].h; ++j)
                rows.emplace_back(&p, j);
        detail::forRanges(workers ? workers->pool_.get() : nullptr, rows.size(), 8,
                          [&](std::size_t first, std::size_t last) {
                              for (auto k = first; k < last; ++k) {
                                  const auto& p = *rows[k].first;
                                  const auto y = rows[k].second;
                                  const auto& f = s.faces[p.face];
                                  for (unsigned x = 0; x < f.w; ++x) {
                                      const auto corner = y ? (x ? 2 : 3) : (x ? 1 : 0);
                                      const bool snap = (f.sharedJoints & (1u << corner)) &&
                                          (!x || x+1 == f.w) && (!y || y+1 == f.h);
                                      const double edge = snap ? 0 : .00001;
                                      const auto u = f.w == 1 ? .5 : std::clamp(double(x)/(f.w-1),edge,1-edge);
                                      const auto v = f.h == 1 ? .5 : std::clamp(double(y)/(f.h-1),edge,1-edge);
                                      p.result->samples[y * f.w + x] =
                                          probe(f, p, s.faces, atlas, u, v, settings.attenuation);
                                  }
                              }
                          });
        if (!incremental) {
            std::size_t offset = count * 2;
            for (auto& f : s.faces) {
                f.offset = offset;
                offset += std::size_t(f.w) * f.h;
            }
            if (offset > UINT32_MAX / 4 || offset * sizeof(unsigned) > settings.cacheBytes)
                throw std::length_error("Lightmap exceeds storage budget");
            headerChanged = offset != map.words.size();
            map.words.resize(offset);
            for (std::size_t i = 0; i < count; ++i) {
                const auto& f = s.faces[i];
                if (map.words[i * 2] != f.offset || map.words[i * 2 + 1] != (f.w | (f.h << 16))) {
                    headerChanged = true;
                    s.dirty[i] = 1;
                }
                map.words[i * 2] = unsigned(f.offset);
                map.words[i * 2 + 1] = f.w | (f.h << 16);
            }
        }
        s.stats.bytes = memory + map.words.size() * sizeof(unsigned);
        if (s.stats.bytes - memory > settings.cacheBytes || memory > settings.cacheBytes)
            throw std::length_error("Lightmap exceeds storage budget");
        s.revision = scene;
    } else {
        s.stats.hits = s.cache.size();
    }
    map.energyOnly = settings.mode != Mode::Normal;
    if (!rebuild && std::none_of(s.dirty.begin(), s.dirty.end(), [](auto n) { return n; })) return;
    detail::forRanges(workers ? workers->pool_.get() : nullptr, count, 4,
                      [&](std::size_t first, std::size_t last) {
                          for (auto i = first; i < last; ++i)
                              if (s.dirty[i]) s.compose(i);
                      });
    if (headerChanged)
        map.changes = {{0, map.words.size()}};
    else {
        map.changes.clear();
        for (std::size_t i = 0; i < count; ++i)
            if (s.dirty[i] == 2) {
                const auto& f = s.faces[i];
                const auto end = f.offset + std::size_t(f.w) * f.h;
                if (!map.changes.empty() && map.changes.back().end == f.offset)
                    map.changes.back().end = end;
                else
                    map.changes.push_back({f.offset, end});
            }
    }
    for (auto r : map.changes)
        s.stats.transferred += 4 * (r.end - r.start);
    ++map.revision;
}
}

namespace vortex::lighting {
IndexedLightField Field::slice(const Catalog& atlas, double z, double pitch, double units, bool invertY,
                               first_person::RenderWorkers* workers) const {
    const auto& s = *state_;
    if (!s.revision || !std::isfinite(z) || !(pitch > 0 && units > 0 && std::isfinite(pitch * units)))
        throw std::invalid_argument("Invalid light slice");
    Box extent{};
    bool first = true;
    if (s.environment.active()) {
        first = false;
        extent = {s.environment.origin(), s.environment.limit()};
    }
    std::vector<Patch> lamps;
    std::vector<Color> energies;
    for (const auto& [id, shape] : s.shapes) {
        if (s.environment.isolated() || (s.isolate && id != s.isolate)) continue;
        energies.push_back(s.mode == Mode::Visibility ? white : s.energies.at(id));
        const double r = shape.radius + std::hypot(shape.width, shape.height);
        const auto p = shape.position;
        Box b{p - Vector{r, r, r}, p + Vector{r, r, r}};
        if (first) extent = b;
        first = false;
        extent.add(b.lo);
        extent.add(b.hi);
        Patch job{0, Emitter(shape), nullptr, {}, shape.softness > 0 ? 4u : 1u};
        if (shape.shadows)
            s.visit(b, [&](auto i) {
                if (s.faces[i].mask && s.faces[i].box.meets(b)) job.blockers.push_back(i);
            });
        lamps.push_back(std::move(job));
    }
    const double x = std::floor(extent.lo.x / pitch) * pitch;
    const double y = std::floor((invertY ? -extent.hi.y : extent.lo.y) / pitch) * pitch;
    const double w = 1 + std::ceil((extent.hi.x - x) / pitch);
    const double h = 1 + std::ceil(((invertY ? -extent.lo.y : extent.hi.y) - y) / pitch);
    if (!(w >= 1 && h >= 1 && w * h <= 16777216))
        throw std::length_error("Native exposure exceeds slice budget");
    const auto gray = [](Color c) {
        return std::uint8_t(std::clamp(.2126 * c.r + .7152 * c.g + .0722 * c.b, 0., 1.) * 255 + .5);
    };
    const LightGrid grid{int(w), int(h), int(w), pitch * units, x * units, y * units, gray(s.ambient)};
    std::vector<std::uint8_t> data(std::size_t(grid.width) * grid.height);
    detail::forRanges(
        workers ? workers->pool_.get() : nullptr, grid.height, 4, [&](std::size_t a, std::size_t b) {
            Face point{};
            point.policy.billboard = true;
            for (auto j = a; j < b; ++j)
                for (int i = 0; i < grid.width; ++i) {
                    const Vector p{x + (i + .5) * pitch, (y + (j + .5) * pitch) * (invertY ? -1 : 1), z};
                    point.q.corners[0].position = point.q.corners[2].position = p;
                    const auto fill = s.environment.sample(p, {});
                    auto color = s.mode == Mode::Visibility ? Color{}
                                 : s.environment.isolated() ? fill
                                                            : screen(s.ambient, fill);
                    auto energy = energies.begin();
                    for (const auto& lamp : lamps) {
                        const auto f = probe(point, lamp, s.faces, atlas, 0, 0, s.attenuation);
                        color = screen(color, f * *energy);
                        ++energy;
                    }
                    data[j * grid.width + i] = gray(color);
                }
        });
    IndexedLightField output;
    output.publish(grid, data.data(), std::array<LightEmitter, 0>{});
    return output;
}
}
