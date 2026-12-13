#pragma once

#include <vortex/core/frame_sequence.h>
#include <vortex/core/geometry/slide.h>
#include <vortex/effects/contact.h>
#include <vortex/render/first_person/sprites/sprite_types.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

namespace vortex::effects {

// A one-shot layer may place the same sequence at several initial phases.
// Offsets are world units to the viewer's right and upwards.
struct BurstLayer {
    struct Placement { unsigned phase; double side,z; };
    unsigned delay{};
    std::vector<std::size_t> images;
    std::vector<Placement> placements;
};

struct SpriteBurstStyle {
    struct Fragment { std::size_t image; double side,z; };
    std::vector<BurstLayer> layers;
    // Fragment offsets use the launch direction instead of the current view.
    // They first appear on tick one. Each moves until its first displacement,
    // then plays releaseImages in place. Empty releases vanish immediately.
    std::vector<Fragment> fragments;
    std::vector<std::size_t> releaseImages;
    double distance{}; // World distance per tick.
    unsigned pulseTicks{}; // Optional independent response to a nearby burst.
    std::size_t requiredImages{}; // Below this size suppress the whole bank.
};

// An indexed sprite effect with simultaneous timed and moving parts. One
// owner thread. The style must remain alive and immutable while active.
// The bank, barriers and proximity query are borrowed only during each call.
// Tests in tests/vortex/flight_system.cpp cover retrigger, blocking and release.
class SpriteBurst {
public:
    bool active() const { return style_!=nullptr; }
    std::optional<unsigned> pulse() const { return pulse_; }
    const std::vector<sprites::Instance>& objects() const { return objects_; }
    void reset() {
        style_=nullptr;
        pulse_.reset();
        fragments_.clear();
        objects_.clear();
    }

    // Replace the previous world effect. A running pulse continues unless
    // retriggered. Heading is in radians from +X toward +Y. Height is the
    // world height of bank image zero. All other images scale relative to it.
    void begin(const SpriteBurstStyle& style,Vec3 origin,double heading,double height,
               bool fragments=true,bool trigger=false) {
        fragments_.clear();
        objects_.clear();
        style_=&style;
        origin_=origin;
        height_=height;
        age_=duration_=0;
        for (const auto& layer:style.layers)
            if (!layer.images.empty() && !layer.placements.empty())
                duration_=std::max(duration_,layer.delay+layer.images.size());
        const double s=std::sin(heading),c=std::cos(heading);
        motion_={style.distance*c,style.distance*s};
        if (fragments) {
            fragments_.reserve(style.fragments.size());
            for (const auto& piece:style.fragments)
                fragments_.push_back({{origin.x+s*piece.side,origin.y-c*piece.side},
                                      origin.z+piece.z,piece.image,{}});
        }
        if (trigger) startPulse();
        if (!duration_ && fragments_.empty()) style_=nullptr;
    }
    void begin(SpriteBurstStyle&&,Vec3,double,double,bool=true,bool=false)=delete;

    // One step. A blocked fragment keeps its initial image and retries on
    // later ticks. Test proximity only when a fragment starts its release.
    template<class Near>
    void advance(const std::vector<Segment>& barriers,SlideSettings settings,Near near) {
        if (pulse_ && stepUntil(*pulse_,pulseTicks_)) pulse_.reset();
        if (!style_) return;
        if (age_<duration_ || !age_) ++age_;
        const auto& frames=style_->releaseImages;
        for (auto& piece:fragments_) {
            if (piece.release) ++*piece.release;
            else {
                const auto next=slideCircle(barriers,piece.position,motion_,settings);
                if (next.x==piece.position.x && next.y==piece.position.y) continue;
                piece.position=next;
                piece.release=0;
                if (near(next)) startPulse();
            }
        }
        fragments_.erase(std::remove_if(fragments_.begin(),fragments_.end(),[&](const Piece& piece) {
            return piece.release && *piece.release>=frames.size();
        }),fragments_.end());
        if (age_>=duration_ && fragments_.empty()) style_=nullptr;
    }

    // Output remains current until the next publication, begin or reset.
    // Missing images are skipped. Publishing never advances a simulation tick.
    void publish(double viewAngle,const sprites::Bank& bank) {
        objects_.clear();
        if (!style_ || bank.images.empty() || bank.images.size()<style_->requiredImages ||
            bank.images[0].texture.height<=0) return;
        const auto add=[&](Point point,double z,std::size_t image) {
            if (image>=bank.images.size()) return;
            const auto height=height_*bank.images[image].texture.height/bank.images[0].texture.height;
            if (height>0) objects_.push_back({point.x,point.y,z,height,image});
        };
        const double s=std::sin(viewAngle),c=std::cos(viewAngle);
        for (const auto& layer:style_->layers) {
            if (age_<layer.delay) continue;
            const auto index=age_-layer.delay;
            if (index>=layer.images.size()) continue;
            for (const auto& p:layer.placements) {
                if (p.phase>=layer.images.size()-index) continue;
                add({origin_.x+s*p.side,origin_.y-c*p.side},origin_.z+p.z,layer.images[index+p.phase]);
            }
        }
        if (age_) for (const auto& piece:fragments_) {
            const auto image=piece.release ? style_->releaseImages[*piece.release] : piece.image;
            add(piece.position,piece.z,image);
        }
    }

private:
    struct Piece {
        Point position;
        double z;
        std::size_t image;
        std::optional<std::size_t> release;
    };
    void startPulse() {
        pulseTicks_=style_->pulseTicks;
        if (pulseTicks_) pulse_=0;
        else pulse_.reset();
    }
    const SpriteBurstStyle* style_{};
    std::size_t age_{},duration_{};
    unsigned pulseTicks_{};
    std::optional<unsigned> pulse_;
    Vec3 origin_{};
    Point motion_{};
    double height_{};
    std::vector<Piece> fragments_;
    std::vector<sprites::Instance> objects_;
};
}
