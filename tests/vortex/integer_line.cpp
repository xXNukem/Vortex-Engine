#include <vortex/core/graphics/integer_line.h>
#include <climits>
#include <utility>
#include <vector>

using Points=std::vector<std::pair<int,int>>;
using Endpoint=vortex::VerticalEndpoint;
bool matches(int x,int y,int u,int v,Points expected,Endpoint end=Endpoint::ExcludeBottom) {
    Points points;
    vortex::visitIntegerLine(x,y,u,v,end,[&](int a,int b){points.emplace_back(a,b);});
    return points==expected;
}
int main() {
    return !(matches(4,2,0,0,{{0,0},{1,1},{2,1},{3,2},{4,2}}) &&
             matches(0,2,4,0,{{0,2},{1,1},{2,1},{3,0},{4,0}}) &&
             matches(2,4,0,0,{{0,0},{1,1},{1,2},{2,3},{2,4}}) &&
             matches(0,4,2,0,{{0,4},{1,3},{1,2},{2,1},{2,0}}) &&
             matches(1,1,-1,1,{{-1,1},{0,1},{1,1}}) &&
             matches(3,2,3,-1,{{3,-1},{3,0},{3,1}}) &&
             matches(0,0,0,0,{}) && matches(0,0,0,0,{{0,0}},Endpoint::Include) &&
             matches(INT_MAX,INT_MAX-1,INT_MAX,INT_MAX,{{INT_MAX,INT_MAX-1},{INT_MAX,INT_MAX}},Endpoint::Include));
}
