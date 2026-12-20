#pragma once
#include "vortex/render/first_person/animation.h"
#include "vortex/render/lighting.h"
#include "vortex/render/first_person/render_workers.h"
#include "vortex/render/first_person/walls/leaf_quads.h"
#include "vortex/world/walker.h"
#include <array>
#include <memory>
#include <optional>
#include <map>
#include <string>

namespace vortex::perspective {
// Data values, independent of tools and devices. All lengths in world units.
// Snapshot includes fixed lighting policies indexed by tag, with 0 for sprites.
struct Finish {
    Tile tile;
    lighting::Surface policy;
    animation::Id track{};
};
struct Skin {
    first_person::LeafUV uv;
    std::array<Finish, 5> slots;
    std::vector<Finish> frames;
};
struct Emitter {
    lighting::Light light;
    std::optional<world::DoorSystem::Id> door;
    std::size_t part{};
};
struct SpritePanel {
    Quad quad;
    Vector base;
    double left, width;
};
inline void orientPanel(Quad& q, Vector base, double left, double width, Vector right) {
    for (int i = 0; i < 4; ++i) {
        const auto v = base + right * ((i == 1 || i == 2 ? width : 0) - left);
        q.corners[i].position.x = v.x;
        q.corners[i].position.y = v.y;
    }
}
struct SceneData {
    std::vector<SpritePanel> sprites;
    Catalog atlas;
    Batch fixed;
    std::vector<lighting::Surface> policies;
    std::map<world::DoorSystem::Id, Skin> skins;
    bool enabled = false;
    lighting::Color ambient;
    double attenuation = 1;
    std::vector<Emitter> emitters;
    Tracks tracks;
    std::map<std::uint32_t,animation::Id> bindings; // stable surface tag to track

};

inline lighting::Transform leafFrame(const world::Door& d, const world::Pose& pose, std::size_t part) {
    auto line = d.frame;
    auto z = d.bottom;
    if (pose.count) {
        const auto& leaf = pose.parts[std::min(part, pose.count - 1)];
        line = leaf.line;
        z = leaf.bottom;
    }
    return {spatial::at(segmentPoint(line.a, line.b, .5), z),
            std::atan2(line.b.y - line.a.y, line.b.x - line.a.x)};
}

// Serialized per scene. Bind once per data replacement. Sync before appending
// temporary geometry. Lights and data are borrowed for each synchronous call.
struct Scene {
    using Batch = perspective::Batch;
    using Tile = perspective::Tile;
    using Tint = perspective::Tint;
    Catalog atlas;
    Batch fixed, actors;
    lighting::Field illumination;
    std::string lightError;
    bool lit = false;
    std::uint64_t geometry{}, motion{}, images{};

protected:
    bool bound_{};
    AnimationBatch playback_;
    std::map<std::uint64_t,double> phases_;
    std::vector<Vector> centres_;
    std::unique_ptr<first_person::RenderWorkers> workers_;
    std::uint64_t shapeStamp_{}, lightStamp_{}, doorRevision_{};
    std::vector<lighting::Surface> policies_;
    std::vector<lighting::Light> lamps_;
    std::size_t dynamicCount_{};
    Vector direction_{};
    ParallelLayers layers_;
    void orient(const SceneData& data, Vector right) {
        if (data.sprites.empty()) return;
        const auto first = actors.size() - data.sprites.size();
        auto i = first;
        for (const auto& b : data.sprites)
            orientPanel(actors[i++], b.base, b.left, b.width, right);
        layers_.assign(actors, first, {-right.y, right.x, 0});
        direction_ = right;
        ++motion;
    }

public:
    void bind(const SceneData& data) {
        bound_=false;
        playback_={};
        phases_.clear();
        fixed = data.fixed;
        atlas = data.atlas;
        policies_ = data.policies;
        actors.clear();
        dynamicCount_ = doorRevision_ = 0;
        ++images;
        ++geometry;
        ++motion;
        ++shapeStamp_;
    }
    void sync(const SceneData& data, const world::Mechanisms& doors, const Camera& view) {
        actors.resize(dynamicCount_);
        if (bound_ && doorRevision_ == doors.revision) {
            if (direction_.x != view.right.x || direction_.y != view.right.y) orient(data, view.right);
            return;
        }
        actors.clear();
        auto bindings=data.bindings;
        policies_.resize(data.policies.size());
        for (const auto& pair : data.skins) {
            const auto id = pair.first;
            const auto& skin = pair.second;
            const auto frame = world::frameIndex(doors.system.state(id).fraction, skin.frames.size() + 1);
            appendLeaves(actors, doors.pose(id), skin.uv, [&](std::size_t, auto, unsigned slot) {
                const auto& finish = frame && slot < 2 ? skin.frames.at(frame - 1) : skin.slots.at(slot);
                if (finish.track) bindings[std::uint32_t(policies_.size())]=finish.track;
                policies_.push_back(finish.policy);
                return std::make_pair(finish.tile, std::uint32_t(policies_.size() - 1));
            });
        }
        for (const auto& b : data.sprites)
            actors.push_back(b.quad);
        orient(data, view.right);
        const auto key=[&](const Quad& q) {
            const auto it=bindings.find(q.tag);
            return it==bindings.end()?0u:it->second;
        };
        playback_.bind(data.tracks,fixed,actors,key,key);
        bound_=true;
        dynamicCount_ = actors.size();
        doorRevision_ = doors.revision;
        ++motion;
        ++shapeStamp_;
    }
    // Call after sync, before draw. illuminate does this even for unlit scenes.
    void sampleAnimations(const SceneData& data,double seconds) {
        if (data.tracks.empty()) return;
        for (const auto& emitter:data.emitters)
            phases_[emitter.light.id]=emitter.light.animation.cycle(seconds-emitter.light.birth);
        if (playback_.publish(fixed,actors,atlas,seconds,{0,0,&phases_})) ++shapeStamp_;
    }
    void appendTransient(const Batch& extra) {
        // All untagged transient quads are shaded at their centre. Rotation and
        // animation frame changes alone have no effect on the light field.
        bool moved = centres_.size() != extra.size();
        centres_.resize(extra.size());
        for (std::size_t i = 0; i < extra.size(); ++i) {
            const auto& q = extra[i];
            const auto centre = (q.corners[0].position + q.corners[2].position) * .5;
            if (q.tag || vortex::spatial::length(centres_[i] - centre) > 1e-9) {
                moved = true;
                centres_[i] = centre;
            }
        }
        actors.insert(actors.end(), extra.begin(), extra.end());
        if (moved) ++shapeStamp_;
        ++motion;
    }

    void illuminate(const SceneData& data, const world::Mechanisms& doors, double seconds,
                    const std::vector<lighting::Light>& extra) {
        lit = false;
        lightError.clear();
        sampleAnimations(data,seconds);
        if (!data.enabled) return;
        lighting::Settings settings;
        settings.ambient = data.ambient;
        settings.attenuation = data.attenuation;
        lamps_.clear();
        for (const auto& emitter : data.emitters) {
            auto light = emitter.light;
            if (emitter.door)
                leafFrame(doors.definitions.at(*emitter.door), doors.pose(*emitter.door), emitter.part)
                    .apply(light);
            lamps_.push_back(light);
        }
        lamps_.insert(lamps_.end(), extra.begin(), extra.end());
        shade(seconds, settings);
    }

protected:
    void shade(double seconds, lighting::Settings settings) {
        if (!workers_) workers_ = std::make_unique<first_person::RenderWorkers>();
        settings.fixedRevision = geometry + images + lightStamp_;
        try {
            illumination.update(fixed, actors, atlas, policies_, shapeStamp_ + lightStamp_, lamps_, seconds,
                                settings, workers_.get());
            lit = true;
        } catch (const std::exception& e) {
            lightError = e.what();
        }
    }
};
}
