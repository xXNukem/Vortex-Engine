#include <vortex/render/first_person/perspective.h>
#include <vortex/world/trial.h>
#include <iostream>
#include <vortex/render/first_person/render_workers.h>

int main() {
    using namespace vortex::perspective;
    const Camera camera({1,2,3},.3,-.67,319,201,156);
    const auto ray=camera.ray({115,137});
    const auto projected=camera.project(ray.point(120));
    if (std::abs(projected.x-115)+std::abs(projected.y-137)>1e-10) return 1;
    const Camera front({},0,0,101,101,50);
    const Quad face{{Vertex{{2,1,-1}},Vertex{{2,-1,-1}},Vertex{{2,-1,1}},Vertex{{2,1,1}}},{0xcc8822ff},1};
    Catalog atlas;
    Catalog repeated;
    repeated.rgba={0x111111ff,0x444444ff};
    const Tile pair{0,2,1};
    if (repeated.sample(pair,.5-1e-8,0)!=repeated.rgba[0]) return 8;
    repeated.fixedTexel12=true;
    if (repeated.sample(pair,.5-1e-8,0)!=repeated.rgba[1] ||
        repeated.sample(pair,-1e-8,0)!=repeated.rgba[0] ||
        repeated.sample(pair,-.0001,0)!=repeated.rgba[1] ||
        repeated.sample(pair,-.5001,0)!=repeated.rgba[0]) return 9;
    Quad masked=face;
    masked.tile=atlas.append({1,1,{{255,255,255}}},{0});
    for (auto& p:masked.corners) p.position.x=1;
    Batch fixed{masked,face};
    Frame frame;
    std::vector<Hit> hits;
    trace(fixed,atlas,front.ray({50.5,50.5}),hits);
    if (!frame.render(front,atlas,fixed,{}) || hits.size()!=1 || hits.front().depth!=2 ||
        hits.front().rgba!=frame.rgba[5100] ||
        frame.rgba[5100]!=face.tile.start) return 2;
    vortex::first_person::RenderWorkers workers(3);
    Frame parallel;
    if (!parallel.render(front,atlas,fixed,{},{},&workers) || frame.rgba!=parallel.rgba ||
        frame.depth!=parallel.depth) return 5;
    // A half-coverage overlay onto the opaque receiver, including the shared diagonal.
    Catalog paint;
    paint.overlayStart=0;
    paint.rgba={0x00000080};
    Frame composite;
    if (!composite.render(front,paint,{face},{masked}) || composite.rgba[5100]!=0x664411ff) return 7;
    std::vector<vortex::Segment> rings{{{0,0},{0,6}},{{6,6},{6,0}},{{2,2},{2,4}},{{4,4},{4,2}}};
    double area=0;
    if (!vortex::spatial::trapezoids(rings,[&](auto q){area+=(q[1].x-q[0].x)*(q[2].y-q[0].y);}) ||
        area!=32) return 3;
    Batch overlapping{face,face};
    overlapping.back().tile={0xeaff45ff};
    ParallelLayers layers;
    layers.assign(overlapping,0,{1,0,0});
    hits.clear();
    trace(overlapping,atlas,front.ray({50.5,50.5}),hits);
    if (hits.size()!=2 || hits[0].depth!=hits[1].depth || hits[0].orderDepth>=hits[1].orderDepth ||
        !frame.render(front,atlas,{},overlapping) || frame.rgba[5100]!=face.tile.start) return 6;
    // A pitched surface straddles the eye. Compare every sample after
    // near clipping and row culling to independent ray/triangle hits.
    const Camera slanted({0,0,0},.2,.3,187,115,93);
    const Quad floorQuad{{Vertex{{-1.1,-3.3,-1.7}},Vertex{{7.1,-3.3,-1.7}},
                          Vertex{{7.1,2.1,-1.7}},Vertex{{-1.1,2.1,-1.7}}},{0x1605ffff},23};
    const Batch clipped{floorQuad};
    if (!frame.render(slanted,atlas,clipped,{})) return 10;
    int count=0;
    for (int y=0;y<115;++y) for(int x=0;x<187;++x) {
        hits.clear();
        trace(clipped,atlas,slanted.ray({x+.5,y+.5}),hits);
        if (!hits.empty()) ++count;
        if ((frame.rgba[y*187+x]==floorQuad.tile.start)!=!hits.empty()) return 11;
    }
    if (!count || count==187*115) return 12;
    using namespace vortex::world;
    Trial trial{"Test path",8,{{Change::entity,7,0,{.71,3}}}};
    trial.write("geometry.trial");
    auto restored=Trial::read("geometry.trial");
    if (restored.changes.at(0).values[0]!=.71 || restored.resources!=trial.resources) return 4;
    std::cout<<"Perspective coverage, holes and trial transfer passed\n";
}
