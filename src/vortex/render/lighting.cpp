#include "vortex/render/lighting.h"
#include "vortex/render/first_person/render_workers.h"
#include "worker_pool.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <exception>
#include <utility>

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
Color through(const Quad& q, const Catalog& atlas, spatial::Ray ray, const Surface& s, Color value) {
    if (!s.response.cast || s.billboard) return value;
    const auto& a = q.corners[0];
    for (int j = 1; j <= 2; ++j) {
        const auto& b = q.corners[j];
        const auto& c = q.corners[j + 1];
        const auto h = intersect(ray, a.position, b.position, c.position);
        if (!h || h->t <= 1e-7 || h->t >= 1 - 1e-7) continue;
        const auto u = a.u + (b.u - a.u) * h->u + (c.u - a.u) * h->v;
        const auto v = a.v + (b.v - a.v) * h->u + (c.v - a.v) * h->v;
        return (atlas.sample(q.tile, u, v) & 255) ? value * s.response.transmission : value;
    }
    return value;
}
unsigned pack(Color c) {
    const auto byte = [](float f) {
        return unsigned(std::clamp(f, 0.f, 1.f) * 255 + .5f);
    };
    return (byte(c.r) << 24) | (byte(c.g) << 16) | (byte(c.b) << 8) | 255;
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
    Vector point(double x, double y) const {
        const auto& c = q.corners;
        if (policy.billboard) return (c[0].position + c[2].position) * .5;
        const auto a = c[0].position * (1 - std::max(x, y)) + c[2].position * std::min(x, y);
        return (x > y ? a + c[1].position * (x - y) : a + c[3].position * (y - x)) + normal * 1e-5;
    }
};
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
    void visit(const Box& box, const Callback& visitFace, std::size_t id = 0) const {
        if (nodes.empty() || !nodes[id].box.meets(box)) return;
        const auto& node = nodes[id];
        if (node.right) {
            visit(box, visitFace, id + 1);
            visit(box, visitFace, node.right);
        } else {
            for (auto i = node.begin; i < node.end; ++i)
                visitFace(order[i]);
        }
    }
};
struct Contribution {
    std::size_t index{};
    Id key{};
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
Color probe(const Face& face, const Patch& p, const std::vector<Face>& faces, const Catalog& atlas, double x,
            double y, double attenuation) {
    const auto& e = p.source;
    const auto& g = e.geometry;
    const auto at = face.point(x, y);
    const auto d = at - g.position;
    if (!face.policy.billboard && dot(d, face.normal) > 0) return {};
    const auto a = e.gain(d, attenuation);
    if (!a) return {};
    if (!g.shadows || p.blockers.empty()) return white * a;
    Color sum{};
    for (unsigned j = 0; j < p.taps; ++j) {
        const auto off = p.taps > 1 ? g.softness * .35 : 0;
        const auto origin =
            g.position + e.u * (g.width * off * (j & 1 ? 1 : -1)) + e.v * (g.height * off * (j & 2 ? 1 : -1));
        const spatial::Ray ray{origin, at - origin};
        Color color = white;
        for (auto k : p.blockers) {
            const auto& b = faces[k];
            color = through(b.q, atlas, ray, b.policy, color);
            if (color == Color{}) break;
        }
        sum = sum + color;
    }
    return sum * (a / p.taps);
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
    const auto offset = words[2 * face], size = words[2 * face + 1];
    const unsigned w = size & 65535, h = size >> 16;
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
    template <class Callback> void visit(const Box& box, const Callback& callback) const {
        index.visit(box, callback);
        actors.visit(box, callback);
    }
    Map field;
    Statistics stats;
    std::optional<Id> revision;
    std::map<std::pair<Id, Id>, Contribution> cache;
    std::vector<std::vector<Contribution*>> inputs;
    std::vector<Patch> jobs;
    // Serial scratch for the visibility key. Copy only on a cache miss,
    // keeping each queued patch independent until all workers have joined.
    std::vector<std::size_t> candidates;
    std::size_t queued{};
    std::vector<unsigned char> dirty, pending;
    std::map<Id, Geometry> shapes;
    std::map<Id, Color> energies;
    Color ambient{};
    Mode mode{};
    double spacing{}, attenuation{};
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
    bool prepare(const Batch& fixed, const Batch& moving, const Catalog& atlas,
                 const std::vector<Surface>& rules, std::optional<Id> identity) {
        const bool shared = identity && identity == fixedRevision && fixedCount == fixed.size();
        fixedRevision.reset();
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
            fixedCount = fixed.size();
            fixedMaterials = materials.size();
        }
        append(moving, actors, 2);
        nextMasks.clear();
        for (auto k = fixedCount; k < faces.size(); ++k)
            if (faces[k].mask) nextMasks.push_back({faces[k].mask, faces[k].box});
        changedMasks.reset();
        const auto include = [&](const Box& box) {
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

    void collect(const Light& light, Color energy, bool moved, const Settings& settings,
                 std::size_t& memory, bool reuseVisibility) {
        if (settings.isolate && light.id != settings.isolate) return;
        const Emitter e(light);
        const auto radius = light.radius + std::hypot(light.width, light.height);
        const Vector span{radius, radius, radius};
        const Box reach{light.position - span, light.position + span};
        reuseVisibility = reuseVisibility && (!changedMasks || !changedMasks->meets(reach));
        bool affects = false;
        visit(reach, [&](std::size_t i) {
            auto& f = faces[i];
            if (!f.box.meets(reach) || !f.policy.response.receive) return;
            if (!f.policy.billboard && dot(light.position - f.q.corners[0].position, f.normal) < 0) return;
            affects = true;
            const auto& c = f.q.corners;
            const auto size = [&](int a, int b, int x, int y) {
                if (f.policy.billboard) return 1u;
                const auto d =
                    std::max(length(c[a].position - c[b].position), length(c[x].position - c[y].position));
                return 1u + unsigned(std::clamp(std::ceil(d / settings.spacing), 1., 1024.));
            };
            f.w = size(0, 1, 2, 3);
            f.h = size(0, 3, 1, 2);
            const auto count = std::size_t(f.w) * f.h;
            memory += count * sizeof(Color);
            if (memory > settings.cacheBytes)
                throw std::length_error("Light cache budget reached. Increase spacing.");
            auto& entry = cache[{light.id, f.key}];
            const unsigned taps = light.softness > 0 ? 4u : 1u;
            candidates.clear();
            Id key = f.key;
            if (reuseVisibility && !moved && entry.samples.size() == count) {
                // Both the light geometry and this receiver key are unchanged.
                // Reuse only completed work. No traversal or blocker sort needed.
                key = entry.key;
            } else if (light.shadows) {
                // The path cannot leave the source's volume of influence.
                const auto clip = [&](Vector p) {
                    return Vector{std::clamp(p.x, reach.lo.x, reach.hi.x),
                                  std::clamp(p.y, reach.lo.y, reach.hi.y),
                                  std::clamp(p.z, reach.lo.z, reach.hi.z)};
                };
                Box b{clip(f.box.lo), clip(f.box.hi)};
                const auto r = std::hypot(light.width, light.height) * light.softness;
                b.add(light.position - Vector{r, r, r});
                b.add(light.position + Vector{r, r, r});
                visit(b, [&](std::size_t k) {
                    const auto& other = faces[k];
                    if (k == i || !other.mask || !other.box.meets(b)) return;
                    if (dot(light.position - other.q.corners[0].position, other.normal) < -r) return;
                    candidates.push_back(k);
                });
                std::sort(candidates.begin(), candidates.end());
                for (auto k : candidates)
                    mix(key, faces[k].mask);
            }
            if (moved || entry.key != key || entry.samples.size() != count) {
                if (settings.work && stats.rays && stats.rays + count * taps > settings.work) {
                    ++stats.pending;
                    pending[i] = 1;
                    dirty[i] = true;
                    return;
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
            if (entry.index != i || !(energy == entry.energy)) dirty[i] = true;
            entry.index = i;
            entry.energy = energy;
            entry.used = true;
            inputs[i].push_back(&entry);
        });
        if (affects) ++stats.influencing;
    }
    void compose(std::size_t i) {
        auto& f = faces[i];
        const auto& response = f.policy.response;
        const auto base = response.receive ? f.policy.ambient.value_or(ambient) : white;
        auto* output = field.words.data() + f.offset;
        const auto size = std::size_t(f.w) * f.h;
        for (std::size_t j = 0; j < size; ++j) {
            Color c = mode == Mode::Visibility ? Color{} : screen(base, response.self);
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
bool Field::visible(Vector from, Vector to, const Catalog& atlas) const {
    const auto& s = *state_;
    if (!s.revision) return false;
    Box box{from, from};
    box.add(to);
    bool clear = true;
    s.visit(box, [&](std::size_t i) {
        const auto& f = s.faces[i];
        if (clear && !f.policy.billboard && f.box.meets(box))
            clear = !(through(f.q, atlas, {from, to - from}, {}, white) == Color{});
    });
    return clear;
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
    const bool resize = settings.spacing != s.spacing || settings.attenuation != s.attenuation;
    bool rebuild = reset || resize || settings.isolate != s.isolate || s.stats.pending;
    const auto count = s.faces.size();
    s.dirty.assign(count, (reset && !shared) || !(s.ambient == settings.ambient) || s.mode != settings.mode ||
                              s.mode == Mode::Pending);
    if (shared) std::fill(s.dirty.begin() + s.fixedCount, s.dirty.end(), 1);
    s.ambient = settings.ambient;
    s.mode = settings.mode;
    s.isolate = settings.isolate;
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
        s.stats = {};
        s.queued = 0;
        if (reset && !shared) {
            s.jobs.clear();
            s.candidates.clear();
        }
        s.pending.assign(count, 0);
        s.inputs.resize(count);
        for (auto& list : s.inputs)
            list.clear();
        for (auto& f : s.faces)
            f.w = f.h = 1;
        for (auto& item : s.cache)
            item.second.used = false;
        std::map<Id, Geometry> next;
        std::size_t memory = 0;
        for (const auto& item : sources) {
            const auto& l = *item.second.first;
            const auto old = s.shapes.find(l.id);
            s.collect(l, item.second.second, resize || old == s.shapes.end() || old->second.key() != l.key(),
                      settings, memory, reuseVisibility);
            next.emplace(l.id, l);
        }
        s.jobs.erase(s.jobs.begin() + s.queued, s.jobs.end());
        for (auto it = s.cache.begin(); it != s.cache.end();) {
            if (!it->second.used) {
                if (it->second.index < count) s.dirty[it->second.index] = 1;
                it = s.cache.erase(it);
            } else
                ++it;
        }
        // Split large patches into rows, keeping the worker queue allocation-free.
        std::vector<std::pair<const Patch*, unsigned>> rows;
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
                                      const auto u =
                                          f.w == 1 ? .5 : std::clamp(double(x) / (f.w - 1), .00001, .99999);
                                      const auto v =
                                          f.h == 1 ? .5 : std::clamp(double(y) / (f.h - 1), .00001, .99999);
                                      p.result->samples[y * f.w + x] =
                                          probe(f, p, s.faces, atlas, u, v, settings.attenuation);
                                  }
                              }
                          });
        s.shapes.swap(next);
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
        s.stats.bytes = memory + offset * 4;
        s.revision = scene;
    } else {
        for (auto& entry : s.cache) {
            auto& c = entry.second;
            const auto energy = sources.at(entry.first.first).second;
            if (!(energy == c.energy)) {
                c.energy = energy;
                s.dirty[c.index] = 1;
            }
        }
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
    std::vector<Patch> lamps;
    for (const auto& [id, shape] : s.shapes) {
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
                    auto color = s.ambient;
                    auto energy = s.energies.begin();
                    for (const auto& lamp : lamps) {
                        const auto f = probe(point, lamp, s.faces, atlas, 0, 0, s.attenuation);
                        color = screen(color, f * energy->second);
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
