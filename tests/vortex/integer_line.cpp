#include <vortex/core/graphics/integer_line.h>
#include <climits>
#include <cstdint>
#include <utility>
#include <vector>

namespace {
using Points=std::vector<std::pair<int,int>>;
using Endpoint=vortex::VerticalEndpoint;
bool matches(int x,int y,int u,int v,const Points& expected,Endpoint end=Endpoint::ExcludeBottom) {
    Points points;
    vortex::visitIntegerLine(x,y,u,v,end,[&](int a,int b){points.emplace_back(a,b);});
    return points==expected;
}
}

int main() {
    constexpr std::int64_t maxDistance = std::int64_t(INT32_MAX) - INT32_MIN;
    vortex::IncrementalLine diagonal(-maxDistance, maxDistance);
    if (diagonal.seek(UINT32_MAX) != UINT32_MAX || diagonal.seek(UINT32_MAX, true) != UINT32_MAX)
        return 1;
    vortex::IncrementalLine wide(INT64_MIN, std::int64_t{1} << 62);
    if (wide.seek(UINT32_MAX) != UINT32_MAX / 2 + 1) return 1;
    Points axes;
    auto visit = [&](bool y, int sign) {
        axes.emplace_back(y, sign);
        return true;
    };
    if (!wide.advance(visit) || axes != Points{{0, -1}}) return 1;
    axes.clear();
    if (wide.seek(UINT32_MAX, true) != UINT32_MAX / 2 || !wide.advance(visit) ||
        axes != Points{{0, -1}, {1, 1}}) return 1;
    if (vortex::IncrementalLine(INT64_MAX, INT64_MAX).seek(UINT32_MAX) != UINT32_MAX) return 1;
    vortex::IncrementalLine directed(-2,4);
    axes.clear();
    directed.advance(visit);
    directed.advance(visit);
    if (axes!=Points{{1,1},{0,-1},{1,1}}) return 1;
    int calls=0;
    if (directed.advance([&](bool,int){return ++calls<2;}) || calls!=2) return 1;
    if (directed.advance([](bool,int){return false;})) return 1;
    return !(matches(4,2,0,0,{{0,0},{1,1},{2,1},{3,2},{4,2}}) &&
             matches(0,2,4,0,{{0,2},{1,1},{2,1},{3,0},{4,0}}) &&
             matches(2,4,0,0,{{0,0},{1,1},{1,2},{2,3},{2,4}}) &&
             matches(0,4,2,0,{{0,4},{1,3},{1,2},{2,1},{2,0}}) &&
             matches(1,1,-1,1,{{-1,1},{0,1},{1,1}}) &&
             matches(3,2,3,-1,{{3,-1},{3,0},{3,1}}) &&
             matches(0,0,0,0,{}) && matches(0,0,0,0,{{0,0}},Endpoint::Include) &&
             matches(INT_MAX,INT_MAX-1,INT_MAX,INT_MAX,{{INT_MAX,INT_MAX-1},{INT_MAX,INT_MAX}},Endpoint::Include));
}
