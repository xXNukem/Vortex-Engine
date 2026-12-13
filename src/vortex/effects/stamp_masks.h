#pragma once
#include <vortex/core/math/constants.h>
#include <vortex/core/math/random.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vortex::decals::mask_detail {
using math::pi;
constexpr int maskSize = 64;
constexpr unsigned maskVariations = 24;
constexpr unsigned maskShapes = 3;

constexpr unsigned maskIndex(unsigned variation, unsigned shape) {
    return (variation % maskVariations) * maskShapes + std::min(shape, maskShapes - 1);
}

struct Pixel { std::uint8_t coverage = 0, contrast = 0; };
using Mask = std::array<Pixel, maskSize * maskSize>;

using math::hash32;
inline double unit(std::uint32_t seed) { return (hash32(seed) >> 8) * (1.0 / 16777216.0); }

inline const std::vector<Mask>& masks()
{
    // Generated exactly once, off the hot render path. Different seeds produce
    // different topology, not merely rotations of the same elliptical outline.
    static const auto data = [] {
        std::vector<Mask> result(maskVariations * maskShapes);
        struct Satellite { double x=0,y=0,r=0,elongation=1; };
        for (unsigned variation=0;variation<maskVariations;++variation) {
            for (unsigned shape=0;shape<maskShapes;++shape) {
                auto& mask = result[maskIndex(variation, shape)];
                const unsigned seed=variation*5003+shape*15427+19;
                const double tilt=2*pi*unit(seed+11);
                const double phase1=2*pi*unit(seed+23);
                const double phase2=2*pi*unit(seed+43);
                const double phase3=2*pi*unit(seed+61);
                const unsigned arms=5+hash32(seed+127)%5;
                std::array<Satellite,9> droplets{};
                const unsigned count=shape==1 ? 5+hash32(seed+71)%5 :
                                     shape==2 ? 3+hash32(seed+71)%3 : 2+hash32(seed+71)%3;
                for (unsigned i=0;i<count;++i) {
                    const double angle=2*pi*unit(seed+i*149+101);
                    const double radius=.52+unit(seed+i*149+113)*.42;
                    droplets[i]={radius*std::cos(angle),radius*std::sin(angle),
                                 .035+.055*unit(seed+i*149+131),
                                 .65+unit(seed+i*149+163)*.85};
                }
                const double c=std::cos(tilt),sinTilt=std::sin(tilt);
                for (int y=0;y<maskSize;++y) for (int x=0;x<maskSize;++x) {
                    const double nx=(x+.5-maskSize*.5)/(maskSize*.5);
                    const double ny=(y+.5-maskSize*.5)/(maskSize*.5);
                    const double a=nx*c-ny*sinTilt;
                    const double b=nx*sinTilt+ny*c;
                    const double r=std::hypot(a,b);
                    const double theta=std::atan2(b,a);
                    const unsigned salt=unsigned(y*maskSize+x)+seed*13;
                    const double fine=(unit(salt*17+97)-.5)*.045;
                    double coverage=0;
                    if (shape==1) { // Violent branching burst; broken radial lobes.
                        const double lobes=.145*std::sin(3*theta+phase1)+
                            .115*std::sin(7*theta+phase2)+
                            .075*std::cos(13*theta+phase3);
                        const double ray=std::pow(std::max(0.0,std::cos(arms*theta+phase2)),20.0);
                        const double boundary=.47+lobes+.31*ray+fine;
                        coverage=(boundary-r)*36.0;
                        // Asymmetric, tapered filaments in several directions.
                        const double whisker=.015+.03*std::max(0.0,std::cos(arms*theta+phase3));
                        if (r<.86 && r>.30 && std::abs(std::sin(arms*theta+phase3))<whisker)
                            coverage=std::max(coverage,.82);
                    } else if (shape==0) { // Uneven heavy droplet, ruptured tail.
                        const double boundary=.36+.085*std::sin(4*theta+phase1)+
                            .065*std::sin(9*theta+phase3)+fine;
                        coverage=(boundary-r)*34.0;
                        const double tail=std::abs(b-.16*std::sin(5*a+phase2));
                        if (a>.1 && a<.82) coverage=std::max(coverage,
                            (.08+(1-a)*.13-tail)*28.0);
                    } else { // Oblique, bifurcated streak for glancing impacts.
                        const double center=.12*std::sin(a*5+phase1)+
                            .045*std::sin(a*12+phase2);
                        const double width=.105+.13*(1-a)*.5+
                            .065*std::sin(a*9+phase3);
                        if (a>-.88 && a<.93) coverage=std::max(coverage,
                            (width-std::abs(b-center))*24.0);
                        if (a>-.45 && a<.7) coverage=std::max(coverage,
                            (.065-std::abs(b-center-.23*(1-a)))*22.0);
                    }
                    // Detached splashes are part of the one precomputed mask;
                    // no extra full-screen decal instances are needed.
                    for (unsigned i=0;i<count;++i) {
                        const auto& drop=droplets[i];
                        const double dx=(a-drop.x)*drop.elongation;
                        const double dy=(b-drop.y)/drop.elongation;
                        const double dist=std::sqrt(dx*dx+dy*dy);
                        coverage=std::max(coverage,(drop.r-dist)*38.0);
                    }
                    const auto alpha=static_cast<std::uint8_t>(
                        std::clamp(int(std::lround(coverage*255)),0,255));
                    const auto contrast=static_cast<std::uint8_t>(
                        60+hash32(salt+991)%176);
                    mask[std::size_t(y)*maskSize+x]={alpha,contrast};
                }
            }
        }
        return result;
    }();
    return data;
}

}
