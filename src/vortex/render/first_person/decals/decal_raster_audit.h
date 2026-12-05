// Private one-frame diagnostic data. Render workers own disjoint scanlines.
#pragma once
#include <array>
#include <cstddef>
#include <vector>

namespace vortex::decals::audit {
struct Counts {
    unsigned long long box=0, visits=0, depth=0, coverage=0, transparent=0, blended=0;
    unsigned long long repeatedVisits=0, multiVisited=0, repeatedBlends=0, multiBlended=0;
    unsigned long long emptyRuns=0, planeEdgeEmpty=0, planeInnerEmpty=0, planeInkRuns=0;
};
struct Capture {
    std::vector<std::array<double,2>> bandTimes;
    std::vector<std::array<Counts,2>> bands;
    std::vector<unsigned char> visits, blends;
    Capture(int w,int h) : bandTimes(h), bands(h), visits(std::size_t(w)*h), blends(visits.size()) {}
    static void mark(unsigned char& flags,unsigned group,unsigned long long& repeat,unsigned long long& multi) {
        const unsigned once=1u<<(2*group), twice=2*once;
        if(flags&once) {
            ++repeat;
            if(!(flags&twice)) ++multi;
            flags|=twice;
        }
        flags|=once;
    }
};
}
