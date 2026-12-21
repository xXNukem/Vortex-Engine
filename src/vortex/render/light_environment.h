#pragma once

#include <vortex/render/lighting.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex::lighting {
// One diffuse exchange between adjacent volume samples. Connections use the
// field's indexed visibility. No feedback from previous frames or pulses.
class DiffuseGrid {
    struct Link {
        Color transmission{};
        Color incoming{}, reflected{};
        bool borrow{};
    };
    struct Probe {
        Environment::Cell cell{};
        std::array<Link, 4> sides{};
        std::array<unsigned, 4> corners{};
        unsigned connected{};
    };
    static constexpr int dx[]{-1, 1, 0, 0}, dy[]{0, 0, -1, 1};
    std::vector<Probe> probes_;
    std::vector<unsigned char> changed_;
    unsigned width_{}, height_{};
    Vector origin_{}, incidence_{};
    Color sky_{};
    double pitch_{}, rise_{}, bounce_{}, occlusion_{};
    std::optional<std::uint64_t> revision_;
    bool indirectOnly_{}, occlusionOnly_{};

    Vector centre(int x, int y) const {
        return origin_ + Vector{(x + .5) * pitch_, (y + .5) * pitch_, rise_ * .5};
    }
    bool inside(int x, int y) const { return unsigned(x) < width_ && unsigned(y) < height_; }
    std::size_t offset(int x, int y) const { return std::size_t(y) * width_ + x; }

public:
    bool active() const { return bool(revision_); }
    bool isolated() const { return active() && (indirectOnly_ || occlusionOnly_); }
    Vector origin() const { return origin_; }
    Vector limit() const { return origin_ + Vector{width_ * pitch_, height_ * pitch_, rise_}; }
    template <class Trace, class Moved, class Mark, class Dispatch>
    bool update(const Settings& settings, bool reset, Trace trace, Moved moved, Mark mark, Dispatch dispatch,
                bool moving) {
        if (!settings.environment) {
            revision_.reset();
            probes_.clear();
            return reset;
        }
        const auto& g = *settings.environment;
        if (!g.validLayout())
            throw std::invalid_argument("Invalid lighting environment");
        reset = reset || !revision_ || width_ != g.width || height_ != g.height || origin_.x != g.origin.x ||
                origin_.y != g.origin.y || origin_.z != g.origin.z || pitch_ != g.pitch || rise_ != g.rise;
        const bool all = reset || !(sky_ == g.sky) || bounce_ != g.bounce || occlusion_ != g.occlusion ||
                         incidence_.x != g.incidence.x || incidence_.y != g.incidence.y ||
                         incidence_.z != g.incidence.z || indirectOnly_ != settings.indirectOnly ||
                         occlusionOnly_ != settings.occlusionOnly;
        const bool ready = revision_ == g.revision;
        if (!all && !moving && ready) return false;
        revision_.reset();
        width_ = g.width;
        height_ = g.height;
        pitch_ = g.pitch;
        rise_ = g.rise;
        origin_ = g.origin;
        sky_ = g.sky;
        incidence_ = g.incidence;
        bounce_ = g.bounce;
        occlusion_ = g.occlusion;
        indirectOnly_ = settings.indirectOnly;
        occlusionOnly_ = settings.occlusionOnly;
        const Vector span{pitch_ * 1.01, pitch_ * 1.01, rise_ * .55};
        const Vector half{pitch_ * 1.501, pitch_ * 1.501, 1e30};
        probes_.resize(g.cells.size());
        changed_.assign(g.cells.size(), 0);
        // Decide dependencies against the previous snapshot before replacing it.
        for (std::size_t i = 0; i < probes_.size(); ++i) {
            const int x = int(i % width_), y = int(i / width_);
            const auto& c = g.cells[i];
            const auto& old = probes_[i].cell;
            if (!c.valid())
                throw std::invalid_argument("Invalid environment sample");
            const auto at = centre(x, y);
            const bool geometry =
                reset || old.enabled != c.enabled || (moving && moved(at - span, at + span));
            if (!geometry && !all && c.ambient == old.ambient && c.reflectance == old.reflectance &&
                c.exposure == old.exposure)
                continue;
            const auto value = static_cast<unsigned char>(geometry ? 2 : 1);
            changed_[i] = std::max(changed_[i], value);
            for (int u = x-1; u <= x+1; ++u)
                for (int v = y-1; v <= y+1; ++v)
                    if (inside(u,v)) {
                        auto& n = changed_[offset(u,v)];
                        n = std::max(n, value);
                    }
        }
        dispatch(probes_.size(), [&](std::size_t begin, std::size_t end) {
            for (auto i = begin; i < end; ++i) {
                if (!changed_[i]) continue;
                auto& p = probes_[i];
                p.cell = g.cells[i];
                if (!p.cell.enabled) continue;
                const int x = int(i % width_), y = int(i / width_);
                const auto a = centre(x, y);
                for (int j = 0; j < 4; ++j) {
                    auto& link = p.sides[j];
                    const int nx = x + dx[j], ny = y + dy[j];
                    if (!inside(nx, ny) || !g.cells[offset(nx, ny)].enabled) {
                        link = {};
                        continue;
                    }
                    const auto& q = g.cells[offset(nx, ny)];
                    if (changed_[i] == 2) {
                        link.transmission = {};
                        link.borrow = false;
                        const auto b = centre(nx, ny);
                        // Stagger the taps in width and height so split leaves
                        // carry a fraction of the open portal's energy.
                        for (double d : {-.32, 0., .32}) {
                            const Vector shift{dy[j] * pitch_ * d, dx[j] * pitch_ * d, rise_ * d};
                            // A centred partition can coincide with either
                            // endpoint. Cross it instead of ending on it.
                            const auto margin = (b - a) * .0001;
                            link.transmission =
                                link.transmission + trace(b + shift + margin, a + shift - margin) * (1. / 3);
                        }
                        // A partition at this centre (or an inset obstacle)
                        // can cut the link away from the actual shared edge.
                        // Extend only the unobstructed side into the open half.
                        if (!(link.transmission == white)) {
                            const auto mid = (a + b) * .5;
                            const auto margin = (b - a) * .0001;
                            bool clear = true;
                            for (double d : {-.32, 0., .32}) {
                                const Vector shift{dy[j] * pitch_ * d, dx[j] * pitch_ * d, rise_ * d};
                                if (!(trace(b + shift + margin, mid + shift - margin) == white) ||
                                    !(trace(mid + shift - margin, b + shift + margin) == white)) {
                                    clear = false;
                                    break;
                                }
                            }
                            link.borrow = clear;
                        }
                    }
                    const auto source = screen(q.ambient, sky_ * q.exposure);
                    link.incoming = source * link.transmission;
                    link.reflected = link.incoming * q.reflectance * (bounce_ * .25);
                }
            }
        });
        // Visibility at a joint is shared by the four incident cells.
        // On blocked links trace towards the owning side of the joint,
        // never across an untested diagonal. Cache only the visible subset.
        dispatch(probes_.size(), [&](std::size_t begin, std::size_t end) {
            for (auto i = begin; i < end; ++i) {
                auto& p = probes_[i];
                if (changed_[i] != 2 || !p.cell.enabled) continue;
                const int x = int(i % width_), y = int(i / width_);
                // A reversed one-sided mask may be fully clear in only
                // one direction. Require reciprocal access before sharing.
                const auto connected = [&](int u, int v, int side) {
                    return probes_[offset(u,v)].sides[side].transmission == white &&
                           probes_[offset(u+dx[side],v+dy[side])].sides[side^1].transmission == white;
                };
                p.connected = 0;
                for (int j = 0; j < 4; ++j)
                    if (connected(x,y,j)) p.connected |= 1u << j;
                for (int k = 0; k < 4; ++k) {
                    const int a = k & 1, b = 2 + (k >> 1);
                    auto& mask = p.corners[k];
                    const int nx = x + dx[a], ny = y + dy[b];
                    const bool openX = connected(x,y,a);
                    const bool openY = connected(x,y,b);
                    const bool acrossX = openX && connected(nx,y,b);
                    const bool acrossY = openY && connected(x,ny,a);
                    const auto enabled = [&](int u, int v) {
                        return inside(u,v) && probes_[offset(u,v)].cell.enabled;
                    };
                    if (acrossX && acrossY) {
                        mask = 15;
                        continue;
                    }
                    // At a solid inside corner all three cells see the
                    // elbow. Tracing a diagonal exactly through the vertex
                    // would give different answers on the two legs.
                    if (openX && openY && !enabled(nx,ny)) {
                        mask = 1;
                        continue;
                    }
                    if (openX && !enabled(x,ny) && (acrossX || !enabled(nx,ny))) {
                        mask = acrossX ? 2 : 3;
                        continue;
                    }
                    if (openY && !enabled(nx,y) && (acrossY || !enabled(nx,ny))) {
                        mask = acrossY ? 4 : 5;
                        continue;
                    }
                    const auto joint = centre(x,y) + Vector{dx[a] * pitch_ * .5, dy[b] * pitch_ * .5, 0};
                    // Always trace each candidate to its own side of this
                    // vertex, then test the short crossing separately. This
                    // makes a grazing hit independent of the querying face.
                    const auto target = joint + (centre(x,y) - joint) * .0002;
                    mask = 0;
                    for (unsigned j = 0; j < 4; ++j) {
                        const int u = (j & 1) ? nx : x, v = (j & 2) ? ny : y;
                        if (!enabled(u,v)) continue;
                        const auto c = centre(u,v);
                        const auto tip = joint + (c - joint) * .0002;
                        const auto source = c + (c - joint) * .0001;
                        if (!(trace(source, tip) == white && trace(tip, source) == white)) continue;
                        if (j == 3 && !enabled(nx,y) && !enabled(x,ny)) continue;
                        if (!j || (trace(tip, target) == white && trace(target, tip) == white)) mask |= 1u << j;
                    }
                    if (!mask) mask = 1;
                }
            }
        });
        if (!reset)
            for (std::size_t i = 0; i < changed_.size(); ++i)
                if (changed_[i]) {
                    const auto c = centre(int(i % width_), int(i / width_));
                    mark(c - half, c + half);
                }
        revision_ = g.revision;
        return reset;
    }

    Color sample(Vector at, Vector normal) const {
        if (!active()) return {};
        const auto local = at - origin_;
        const double x = local.x / pitch_, y = local.y / pitch_;
        if (!(x >= 0 && y >= 0 && x < width_ && y < height_)) return {};
        const int ix = int(x), iy = int(y);
        const auto& p = probes_[offset(ix, iy)];
        if (!p.cell.enabled) return {};
        const double u = x - ix, v = y - iy, h = std::clamp(local.z / rise_, 0., 1.);
        const auto angle =
            std::clamp(.8 + .19 * normal.z - .32 * spatial::dot(normal, incidence_), .25, 1.);
        // Reconstruct from the four surrounding centres in world coordinates.
        // Partial links carry filtered light in incoming, never raw neighbour RGB.
        const int a = int(u >= .5), b = 2 + int(v >= .5);
        const double sx = 2 * std::abs(u - .5), sy = 2 * std::abs(v - .5);
        // Bilinear reconstruction between centre, two edge midpoints and
        // the joint. On open ground this reduces to four-centre interpolation.
        const auto share = [&](int j) {
            return p.sides[j].borrow ? 1. : (p.connected & (1u << j)) ? .5 : 0.;
        };
        const auto mask = p.corners[a + (b - 2) * 2];
        constexpr double portion[]{0,1,1,.5,1,.5,.5,1./3,1,.5,.5,1./3,.5,1./3,1./3,.25};
        const double joint = sx * sy * portion[mask];
        const double wx = sx * (1 - sy) * share(a) + ((mask & 2) ? joint : 0);
        const double wy = sy * (1 - sx) * share(b) + ((mask & 4) ? joint : 0);
        const double wd = (mask & 8) ? joint : 0;
        auto value = evaluate(p, u, v, h, angle) * (1 - wx - wy - wd);
        const double tx = a ? 0. : 1., ty = b == 3 ? 0. : 1.;
        const int nx = ix + dx[a], ny = iy + dy[b];
        if (wx > 0) value = value + evaluate(probes_[offset(nx, iy)], tx, v, h, angle) * wx;
        if (wy > 0) value = value + evaluate(probes_[offset(ix, ny)], u, ty, h, angle) * wy;
        if (wd > 0) value = value + evaluate(probes_[offset(nx, ny)], tx, ty, h, angle) * wd;
        return value;
    }

private:
    Color evaluate(const Probe& p, double u, double v, double h, double angle) const {
        const Color sky = sky_ * (p.cell.exposure * angle);
        const auto base = screen(p.cell.ambient * (.86 + .14 * h), sky);
        double blocked = 0, total = 0;
        Color shared{}, bounce{};
        for (int j = 0; j < 4; ++j) {
            const auto& edge = p.sides[j];
            const double clear = (edge.transmission.r + edge.transmission.g + edge.transmission.b) / 3;
            const double distance = .5 + dx[j] * (u - .5) + dy[j] * (v - .5);
            // An open edge already participates in the shared interpolation.
            const double w = edge.transmission == white ? 0 : .46 * distance * distance * distance;
            total += w * clear;
            blocked += distance * distance * distance * (1 - clear);
            shared = shared + edge.incoming * w;
            bounce = bounce + edge.reflected * (.5 + distance);
        }
        const auto access = std::clamp(1 - occlusion_ * (blocked * .55 + std::abs(2 * h - 1) * .28), .25, 1.);
        if (occlusionOnly_) return white * access;
        if (indirectOnly_) return bounce;
        return screen((base * (1 - total) + shared) * access, bounce);
    }
};
}
