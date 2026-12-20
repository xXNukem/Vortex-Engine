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
    using namespace vortex::world;
    Trial trial{"Test path",8,{{Change::entity,7,0,{.71,3}}}};
    trial.write("geometry.trial");
    auto restored=Trial::read("geometry.trial");
    if (restored.changes.at(0).values[0]!=.71 || restored.resources!=trial.resources) return 4;
    std::cout<<"Perspective coverage, holes and trial transfer passed\n";
}
