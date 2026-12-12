#pragma once
#include <vector>
#include <cstdint>
#include <cmath>

// Independent pinhole construction for the fixed 32x24 light fixture.
// Red wall at depth eight, green floor, blue ceiling and two white billboards.
inline std::vector<std::uint32_t> lightReference(bool right) {
    std::vector<std::uint32_t> result;
    for (int y=0;y<24;++y) for (int x=0;x<32;++x) {
        const bool sprite=y>=12 && y<16 && ((x>=8 && x<12) || (x>=24 && x<28));
        const bool wall=y>=10 && y<14;
        const double depth=sprite ? 4 : wall ? 8 : 16/std::abs(y+.5-12);
        const double lateral=sprite ? (x<16 ? 2 : -2) : (15.5-x)*depth/16;
        const bool bright=depth>=1 && depth<9 && (right ? lateral>=-8 && lateral<0 : lateral>=0 && lateral<8);
        const unsigned value=bright ? 210 : 10;
        result.push_back(((sprite || wall ? value : 0)<<24) |
                         ((sprite || (!wall && y>=12) ? value : 0)<<16) |
                         ((sprite || (!wall && y<12) ? value : 0)<<8) | 255);
    }
    return result;
}

// Authored 4x8 coverage, independent of both grid traversal and span composition.
inline std::vector<std::uint32_t> indexedReference(bool right) {
    std::vector<std::uint32_t> result;
    for (const char* row:{"CCCC","CCCC","CSCS","WSWS","WSWS","FSFS","FFFF","FFFF"}) {
        for (int x=0;x<4;++x) {
            unsigned v=(x>=2)==right ? 210 : 10;
            const auto shape=row[x];
            result.push_back(((shape=='W' || shape=='S' ? v : 0)<<24) |
                             ((shape=='F' || shape=='S' ? v : 0)<<16) |
                             ((shape=='C' || shape=='S' ? v : 0)<<8) | 255);
        }
    }
    return result;
}

// Solid source panel. Each half moves toward the image border. The inner
// horizontal column is shared until the fully open endpoint.
inline bool panelReference(int x,int y,int travel,bool vertical) {
    if (travel==32) return false;
    if (vertical) return y<32-travel || y>=32+travel;
    return (x<32 && x+travel<=32) || (x>=32 && x-travel>=32);
}

// Samples inside the lower-left texel of actor 0, viewed from (.2,1.85)
// with horizontal FOV 1.2. The actor is in front of the door at birth,
// in its open cell at tick 8, and visible through the shrinking gap at 9.
inline bool roomActorPixel(const std::vector<std::uint32_t>& image,unsigned tick,bool vertical) {
    if (tick!=0 && tick!=7 && tick!=8 && tick!=9 && tick!=10) return true;
    const unsigned x=tick<8 ? 76 : tick==8 ? 68 : 65;
    const unsigned y=tick<8 ? 72 : tick==8 ? 58 : 52;
    const unsigned phase=(unsigned(vertical)+(tick>=8)+(tick>=9))%3;
    const unsigned gain=tick<8 ? 90 : tick==10 ? 10 : 210;
    const unsigned expected=((60*gain/255)<<24)|(((100+70*phase)*gain/255)<<16)|((110*gain/255)<<8)|255;
    return image.at(y*128+x)==expected;
}
