#pragma once

#include "vortex/effects/effect_system.h"
#include "vortex/render/first_person/sprites/sprite_types.h"

#include <cstddef>
#include <vector>

namespace vortex::effects {

// Optional world-space visualization for particles. Vortex's existing sprite
// renderer supplies depth tests, frustum clipping and multithreaded drawing.
// Games configure colors and world-space diameters; no textures are rebuilt
// during simulation or rendering.
struct ParticleVisualMaterial {
    Rgb primary{}, secondary{};
    double diameter = 12.0;
    unsigned trailPieces = 0; // Additional, smaller billboards behind a moving particle (0..2).
    double trailSeconds = .035;
    unsigned shapeVariants = 1; // 1..4 prebuilt asymmetric shapes per material.
};

class ParticleVisuals {
public:
    void configure(const std::vector<ParticleVisualMaterial>& materials);
    void update(const std::vector<Particle>& particles);
    void clear() { instances_.clear(); }
    const sprites::Bank& bank() const { return bank_; }
    const std::vector<sprites::Instance>& instances() const { return instances_; }

private:
    sprites::Bank bank_;
    std::vector<double> diameters_;
    std::vector<std::size_t> imageOffsets_;
    std::vector<unsigned> variantCounts_;
    std::vector<unsigned> trailPieces_;
    std::vector<double> trailSeconds_;
    std::vector<sprites::Instance> instances_;
};

// Optional simulation and sprite publication for one particle scene. Mutations
// and draws are serialized by the host. A borrowed visual reference is current
// until the next mutation. Repeated reads never step particles or rebuild banks.
class ParticleScene {
public:
    explicit ParticleScene(Limits limits={},bool enabled=true) : system_(limits),enabled_(enabled) {}
    // Disabling drops live particles and marks immediately. The configured
    // visual bank survives and can be reused without another upload.
    Statistics statistics() const { return system_.statistics(); }
    bool enabled() const { return enabled_; }
    void setEnabled(bool value) {
        if (enabled_ && !value) clear();
        enabled_=value;
    }
    void configure(const std::vector<ParticleVisualMaterial>& materials) {
        dirty_=true;
        visuals_.configure(materials);
    }
    unsigned emit(const Burst& burst) {
        if (!enabled_) return 0;
        dirty_=true;
        return system_.emit(burst);
    }
    // A native event may produce multiple configured bursts or impact
    // presets. Borrow the emitter during the callback only.
    template<class Emit> void emissionBatch(Emit emit) {
        if (!enabled_) return;
        dirty_=true;
        emit(system_);
    }
    void update(double seconds,CollisionQuery query={}) {
        if (system_.particles().empty()) return;
        dirty_=true;
        system_.update(seconds,query);
    }
    // Same borrowing and lifetime rules as System::step. An optional
    // secondary System may be borrowed inside its scene's emissionBatch.
    StepReport step(double seconds,CollisionQuery query,const ContactProfile& profile) {
        if (!enabled_) return {};
        const bool active=!system_.particles().empty();
        const auto report=system_.step(seconds,query,profile);
        if (active && report.accepted) dirty_=true;
        return report;
    }
    void updateSurfaces(SurfaceQuery query) { system_.updateSurfaces(query); }
    // Run after publishing geometry. First move live particles and deposit
    // contacts, then resolve all attached marks, including new ones. A zero
    // interval still tracks moving surfaces. Queries are borrowed until return.
    // Use update and updateSurfaces separately when the clocks are independent.
    void advance(double seconds,CollisionQuery collision,SurfaceQuery surfaces) {
        update(seconds,collision);
        updateSurfaces(surfaces);
    }
    void clear() { system_.clear(); visuals_.clear(); dirty_=false; }
    const auto& particles() const { return system_.particles(); }
    const auto& decals() const { return system_.decals(); }
    const ParticleVisuals& visuals() const {
        if (dirty_) { visuals_.update(system_.particles()); dirty_=false; }
        return visuals_;
    }
private:
    System system_;
    bool enabled_;
    mutable ParticleVisuals visuals_;
    mutable bool dirty_{};
};

} // namespace vortex::effects
