#include "field_scene.h"
#include <vortex/render/first_person/ray_lighting.h>
#include "grid_scene.h"
#include "light_reference.h"
#include "light_scene.h"
#include "mechanism_cases.h"
#include "room_view.h"
#include "sector_scene.h"

#include <vortex/audio/block_stream.h>
#include <vortex/audio/channel_pair.h>
#include <vortex/audio/sn76489.h>
#ifdef VORTEX_HAS_FM
#include <vortex/audio/fm.h>
#include <vortex/audio/opn2.h>
#endif
#include <vortex/core/geometry/planar_faces.h>
#include <vortex/core/geometry/planar_subdivision.h>
#include <vortex/core/graphics/grid_map.h>
#include <vortex/core/graphics/indexed_layers.h>
#include <vortex/core/graphics/indexed_page.h>
#include <vortex/core/graphics/indexed_patches.h>
#include <vortex/core/graphics/vector_map.h>
#include <vortex/render/first_person/walls/paired_strip.h>
#include <vortex/render/first_person/planes/plane_regions.h>
#include <vortex/render/first_person/render_workers.h>
#include <vortex/render/first_person/scene_renderer.h>
#include <vortex/world/level_validation.h>
#include <vortex/world/navigation.h>
#include <vortex/world/viewpoint.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}
void roomCase(bool vertical,unsigned draws) {
    Room r(vertical);
    RoomView observer(r.settings);
    std::array<std::uint8_t,4096> source;
    source.fill(1);
    std::array<vortex::Rgb,256> palette{};
    palette[1]={200,100,50};
    vortex::sprites::Bank bank;
    bank.images.emplace_back();
    vortex::sprites::OpeningImage panel(source,palette);
    auto move=[&](unsigned id,int dx,int dy) {
        const auto result=r.move(id,dx,dy);
        for (unsigned i=0;i<draws;++i) observer.draw(r);
        const auto& actor=r.actors[id];
        require(result.pose.position.x==actor.position.x && result.pose.position.y==actor.position.y &&
                result.pose.heading==actor.heading && result.pose.phase==actor.phase,"published actor pose");
        return result.contact;
    };
    require(move(0,1,0)==vortex::ActorContact::terrain && r.actors[0].phase==unsigned(vertical),"blocked pose");
    r.request(false);
    require(!r.leaf().travel && r.occupancy[6]==0,"permission denied");
    r.request(true);
    for (unsigned n=1;n<=8;++n) {
        const auto pose=r.leaf();
        require(pose.travel==4*n && pose.passable==(n==8),"opening endpoint");
        require((vertical ? pose.offset.y : pose.offset.x)==pose.travel,"leaf displacement");
        panel.present(bank,0,pose,true);
        const auto revision=bank.version.value;
        panel.present(bank,0,pose,true);
        require(bank.version.value==revision,"unchanged panel residency");
        for (int y=0;y<64;++y) for (int x=0;x<64;++x) {
            const bool solid=panelReference(x,y,pose.travel,vertical);
            require(bool(bank.images[0].indices[64*y+x])==solid &&
                    bank.images[0].texture.pixels[64*y+x].r==(solid ? 200 : 0),"visible split coverage");
        }
        if (n<8) r.pulse();
    }
    r.pulse(1);
    require(r.leaf().travel==32 && !r.grid().claim(1,{1,1}),"nearby actor holds opening and owns its cell");
    require(move(0,1,0)==vortex::ActorContact::none && r.occupancy[7]==0 && r.occupancy[6]==-1,"first passage");
    r.pulse();
    require(r.leaf().travel==32,"first leaf holds");
    require(move(0,0,1)==vortex::ActorContact::none,"second leaf passage");
    r.pulse();
    require(r.leaf().travel==32,"second leaf holds");
    move(0,1,0); move(0,0,-1);
    require(move(1,-1,0)==vortex::ActorContact::occupied && r.occupancy[8]==0,"second actor occupied");
    r.pulse();
    require(r.leaf().travel==28 && !r.leaf().passable,"closing barrier");
    r.request(true);
    require(r.leaf().travel==28,"continuous reversal");
    r.pulse(); r.pulse();
    require(move(0,-1,0)==vortex::ActorContact::terrain,"blocked again");
    require(move(0,0,-1)==vortex::ActorContact::none,"continue beyond door");
    Room diagonal(vertical);
    require(diagonal.move(0,-1,0).completed==1,"free axis");
    require(diagonal.move(0,1,-1).contact==vortex::ActorContact::terrain &&
            diagonal.occupancy[5]==0 && diagonal.occupancy[6]==-1,"axis rollback");
}
void sequenceCase() {
    for (bool vertical:{false,true}) {
        for (unsigned draws:{0,1,3}) {
            Room room(vertical);
            RoomView observer(room.settings);
            const unsigned impactTick=vertical ? 7 : 5;
            for (int run=0;run<2;++run) {
                room.reset();
                for (unsigned tick=0;tick<18;++tick) {
                    const auto contact=room.advance(tick);
                    const unsigned travel=tick<8 ? 4*(tick+1) : tick==8 ? 32 : tick<17 ? 4*(16-tick) : 0;
                    const int cell=tick<8 ? 6 : tick==8 ? 7 : tick==17 ? 3 : 8;
                    require(room.leaf().travel==travel && room.leaf().passable==(travel==32),"sequence passage");
                    require(room.occupancy[cell]==0 && room.occupancy[9]==1,"sequence occupancy");
                    const auto expected=tick==0 ? vortex::ActorContact::terrain :
                                        tick==9 ? vortex::ActorContact::occupied : vortex::ActorContact::none;
                    require(contact==expected,"sequence contact");
                    const unsigned phase=(unsigned(vertical)+(tick>=8)+(tick>=9)+(tick>=17))%3;
                    require(room.actors[0].phase==phase,"sequence movement phase");
                    const auto& light=room.lighting.pixels();
                    require(light[7]==(tick<9 ? 210 : tick==9 ? 90 : 10),"sequence light");
                    require(light[0]==(tick<4 ? room.settings.beacon : 10) &&
                            light[10]==(tick>=4 && tick<7 ? room.settings.beacon : 10),"second emitter");
                    require(room.frame==tick/2 && room.impacts==(tick>=impactTick),"ordered cues or contact");
                    require(room.shots.size()==(tick>0 && tick<=impactTick) &&
                            room.trails.size()==(tick>0 && tick<=impactTick+1),"flight and final pose lifetime");
                    if (!room.trails.empty()) {
                        const auto& p=room.trails.front();
                        // Stop .06 before x=5 without backing up. The slower shot
                        // already reached 4.95 on its preceding update.
                        const double x=tick<impactTick ? 2.7+tick*room.settings.speed : vertical ? 4.95 : 4.94;
                        require(std::abs(p.x-x)<1e-10 && p.image==(tick<impactTick?4u:5+tick-impactTick),
                                "contact geometry and impact animation");
                    }
                    // Two voice slots normalize each independent sample by 1/2.
                    const float pcm=tick==0 ? .25f : tick==1 ? -.25f : tick==impactTick ? .125f :
                                    tick==impactTick+1 ? .0625f : 0.f;
                    require(room.pcm==pcm,"synthetic PCM before, at and after impact");
                    std::vector<std::uint32_t> first;
                    for (unsigned i=0;i<draws;++i) {
                        const auto& pixels=observer.draw(room);
                        require(roomSurfacePixels(pixels,tick,vertical),"launch, impact or excluded wall");
                        require(roomActorPixel(pixels,tick,vertical),"rendered integrated actor pose and light");
                        require(pixels.at(4*128+4+2*room.frame)==(vertical ? 0x080a0fff : 0x0f0b06ff),
                                "animated HUD overlay");
                        if (tick>=10) for (auto color:pixels)
                            require((color>>24)<=15 && ((color>>16)&255)<=15 && ((color>>8)&255)<=15,
                                    "dark interval changed");
                        if (i) require(pixels==first,"repeated drawing");
                        else first=pixels;
                    }
                }
            }
        }
        auto setup=RoomSettings::variant(vertical);
        setup.audio=setup.hud=setup.lights=setup.projectiles=false;
        for (auto art:{RoomSettings::Art::full,RoomSettings::Art::partial,RoomSettings::Art::bare}) {
            setup.art=art;
            Room room(setup);
            RoomView observer(setup);
            for (unsigned tick=0;tick<18;++tick) {
                room.advance(tick);
                require(!room.impacts && room.pcm == 0 && room.trails.empty(),"inactive optional systems");
                const auto& pixels=observer.draw(room);
                require(pixels.size()==128*80 && (pixels.at(4*128+4)>>24)>0,"unlit or partial scene");
            }
        }
    }
}
void navigationCase() {
    const std::array<std::vector<vortex::navigation::PositionedLink<int>>,3> links{{
        {{1,1,1}},{{2,5,5}},{}
    }};
    const auto next=vortex::navigation::nextWaypoint(3,0,2,0,3,
        [&](auto n)->const auto&{return links[n];},[](auto link){return link;},
        [](int a,int b){return std::abs(a-b);},[](auto){return true;});
    require(next && next->region==1 && next->point==5,"next portal after near transition");
    vortex::FramePlayback play;
    for (int run=0;run<2;++run) {
        require(play.advance(3,2.95,.1).complete && !play.advance(3,0).complete &&
                !play.advance(3,.1).complete,"one completion");
        play.reset();
    }
    for (bool block:{false,true}) {
        std::vector<std::size_t> crossed;
        auto hit=vortex::navigation::blockedAlongSegment(2,0,0,[](auto node,auto visit) {
            if (node==0) {visit(1,1,.2);visit(2,1,.8);}
            else visit(3,0,.5);
        },[&](auto,auto edge){crossed.push_back(edge);return block && edge==2;});
        require(hit==block && crossed==std::vector<std::size_t>{1,3,2},"third crossing");
    }
}
void regionCase() {
    vortex::PlanarSubdivision drawing;
    vortex::SubdivisionIssue error;
    require(vortex::buildPlanarSubdivision({{0,0},{10,0},{5,0},{5,5}}, {{0,1},{2,3}}, drawing, &error)
            && drawing.vertices.size() == 4 && drawing.edges.size() == 3
            && drawing.fragments.at(0).size() == 2, "subdivide an indexed T contact");
    require(!vortex::buildPlanarSubdivision({{0,0}}, {{0,1}}, drawing, &error)
            && error.reason == vortex::SubdivisionError::invalidEndpoint && drawing.edges.size() == 3,
            "preserve a drawing on invalid input");
    vortex::PlanarFaces faces;
    require(vortex::extractPlanarFaces(drawing, faces) && faces.faces.size() == 1
            && faces.sides.at(0).left == faces.sides.at(0).right, "open drawing has only exterior");
    require(vortex::buildPlanarSubdivision({{0,0},{4,0},{4,4},{0,4}}, {{0,1},{1,2},{2,3},{3,0},{0,2}},
                                           drawing) && vortex::extractPlanarFaces(drawing, faces)
            && faces.faces.size() == 3 && faces.faces.at(1).outer.size() == 3, "elementary faces");
    using namespace vortex::planes;
    RegionSet footprints;
    RegionIssue issue;
    require(footprints.replace({{{0, -1}, {2, -1}, {2, 1}, {0, 1}}}), "prepare footprint");
    require(!footprints.replace({{{0, 0}, {1, 0}}}, &issue) && issue.region == 0 &&
            issue.reason == RegionError::degenerate && footprints.locate({1, 1}) == 0,
            "retain footprint after failed replacement");
    const auto row = projectRow({}, {5, 2, 1, 0.5, 1}, 1);
    std::vector<RegionInterval> spans;
    require(row && regionIntervals(footprints, *row, 5, spans) && spans.size() == 1 &&
            spans[0].begin == 1 && spans[0].end == 4 && spans[0].region == 0, "projected footprint");

    namespace fp = vortex::first_person;
    vortex::PreparedRayScene empty;
    const fp::View view{{}, {5, 2, 1, 0, 2.5, 1, 0.5}, 1, 1, empty};
    fp::SceneStyle style;
    style.planeRepeat = 2;
    const vortex::Texture tile{1, 1, {{1, 2, 3}}};
    const std::vector<RegionMaterials> pairs{{{&tile}, {nullptr, {4, 5, 6}}}};
    const RegionLayer layer{footprints, pairs};
    fp::RenderBuffers buffers;
    fp::RenderWorkers workers(2);
    std::vector<std::uint32_t> serial, parallel;
    require(fp::renderWithRegions(view, style, layer, serial, buffers) &&
            workers.renderWithRegions(view, style, layer, parallel, buffers) && parallel == serial &&
            serial[0] == 0 && serial[1] == 0x040506ff && serial[8] == 0x010203ff && serial[9] == 0,
            "regional planes from installed CPU package");

    require(vortex::buildPlanarSubdivision({{0,-3},{4,-3},{4,3},{0,3},{.5,-1},{2,-1},{2,1},{.5,1}},
                                           {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4}}, drawing)
            && vortex::extractPlanarFaces(drawing, faces), "nested planar drawing");
    const auto outer = faces.sides.at(drawing.fragments.at(0).at(0).edge).left;
    const auto inner = faces.sides.at(drawing.fragments.at(4).at(0).edge).left;
    FaceRegionIssue selection;
    require(footprints.replaceFaces(drawing, faces, {outer, inner}, &selection)
            && !footprints.replaceFaces(drawing, faces, {0}, &selection)
            && selection.reason == FaceRegionError::invalidFace && footprints.size() == 2,
            "transactional selection from Core");
    const std::vector<RegionMaterials> surfaces{pairs[0], {{nullptr, {7,8,9}}, {&tile}}};
    const RegionLayer nested{footprints, surfaces};
    require(fp::renderWithRegions(view, style, nested, serial, buffers)
            && workers.renderWithRegions(view, style, nested, parallel, buffers) && serial == parallel
            && serial[0] == 0x040506ff && serial[2] == 0x010203ff
            && serial[5] == 0x010203ff && serial[7] == 0x070809ff, "nested floor and ceiling");

    struct Location { int sector; };
    int commits=0,last=-1,queries=0;
    auto run=[&](bool cross,int correction) {
        return vortex::placeInRegions(6,0,cross,[&](int p,int)->std::optional<Location> {
            ++queries;
            if (p<0) return {};
            return Location{p/5};
        },[&](int,int){return correction;},[&](int p,Location location){++commits;last=location.sector*10+p;});
    };
    require(!run(false,0) && queries==1,"sector veto before object correction");
    require(run(true,11) && last==31 && queries==3,"relocate after object");
    require(!run(true,-1) && commits==1,"invalid corrected region");
}
void lightCase() {
    vortex::CellLight light{2.5,1.5,1,1,10,210,90};
    std::array<std::uint8_t,21> ambient;
    ambient.fill(10);
    const auto row=[&] {
        std::vector<std::uint8_t> cells;
        light.bake(cells,ambient.data(),5,3,7);
        return std::vector<std::uint8_t>(cells.begin()+5,cells.begin()+10);
    };
    require(row()==std::vector<std::uint8_t>{10,90,210,90,10},"pitched indexed light");
    light.x+=1;
    require(row()==std::vector<std::uint8_t>{10,10,90,210,90},"moving indexed light");
    light.x=-.5;
    require(row()==std::vector<std::uint8_t>{90,10,10,10,10} && light.sample(.5,1.5)==90,
            "off-grid emitter reaches the border");
    light.enabled=false;
    require(row()==std::vector<std::uint8_t>(5,10),"restore ambient");
    IndexedLightScene indexed;
    for (bool right:{false,true}) {
        indexed.prepare(right);
        require(indexed.cpu()==indexedReference(right),"indexed light pixels");
        indexed.prepare(right,{nullptr,[](const void*,vortex::Receiver,int,int,unsigned,double,double) {
            return 0x800000u;
        }});
        require(indexed.cpu()!=indexedReference(right),"indexed red response");
    }
    indexed.pulse(0);
    const auto normal = indexed.cpu();
    indexed.masked = true;
    indexed.prepare(false);
    require(indexed.cpu() == indexedReference(false), "disabled material emission");
    indexed.pulse(0);
    const auto peak = indexed.cpu();
    require(normal != peak, "per-texel emission");
    indexed.pulse(1);
    require(indexed.cpu() != peak, "pulse expiry");
    indexed.pulse(0, true);
    require(indexed.cpu() != peak, "independent exposure response");
    LightScene s;
    vortex::first_person::RenderBuffers buffers;
    std::vector<std::uint32_t> image;
    for (bool right:{false,true}) {
        s.light.y=right ? -4 : 4;
        require(vortex::first_person::render(s.view,s.style,image,buffers),"CPU light draw");
        require(image==lightReference(right),"standard light pixels");
    }
}
// Render the same room and actors as a vector plan and a scrolling map.
void mapCase() {
    using namespace vortex;
    Room room(false);
    VectorMap plan;
    for (auto wall:room.walls) plan.segment(wall.a,wall.b,0);
    std::vector<std::uint32_t> pixels(61*41);
    const PixelCanvas<std::uint32_t> canvas{{0,0,61,41},pixels};
    const auto projection=plan.fit(canvas.box,5.5);
    require(bool(projection),"room outline");
    const std::vector<std::vector<MapStroke<unsigned>>> styles{{{0x559977ff}}};
    plan.draw(*projection,canvas,styles);
    require(pixels[20*61+5]==0x559977ff && pixels[20*61+55]==0x559977ff,"room plan boundaries");
    struct Site { unsigned kind; double x,y; };
    const Site sites[]{{1,2.5,1.5},{1,2.5,1.6}};
    const auto labels=projection->labels<unsigned>(sites,{1,2,1,6,40},
        {{30,20,3,3}},[](auto,auto){return PixelPoint{2,2};});
    require(labels.size()==1 && labels[0].count==2,"shared portal label");
    labels[0].draw<std::uint32_t>(canvas, 3, 1, 2);
    require(pixels[20*61+30]==3,"leader endpoint");
    constexpr GridMap grid{{5,3},{3,3},{1,1},2};
    IndexedLayers layers(4);
    std::array<std::optional<MapCell>,1> marks{};
    unsigned slot=0;
    addMapMark(marks,slot,{2,1});
    std::array<std::uint32_t,256> palette{};
    palette[1]=0x223344ff; palette[2]=0xee8899ff; palette[3]=0x773311ff; palette[4]=0xffffffff;
    for (unsigned tick=0;tick<18;++tick) {
        room.advance(tick);
        const auto player=room.actors[0].position;
        const GridMapLayers config{{0,{0,0,6,6}},{1,{0,0,6,6}},{2,{}},3,0,4};
        grid.compose(layers,config,{0,0},{player.x,player.y},{},tick,marks,[](auto){},
            [&](int x,int y){return MapTile{std::uint8_t(room.occupancy[y*5+x]==1?2:1)};},
            [](auto c,auto,IndexedRect cell){c.dot(cell.x,cell.y,3);},[](auto,auto){});
        const auto& frame=layers.publish(6,6,palette);
        // The last order changes rows. The map already spans all three
        // rows, so the cursor moves down instead of scrolling the grid.
        require(frame[tick==17?26:14]==palette[4] && (tick!=17 || frame[14]==palette[1]) &&
                frame[16]==palette[tick<8?3:tick==8?1:2],
                "tracking and contested cell on map");
    }
}
void queryCase() {
    namespace w = vortex::world;
    w::Level level;
    auto& area = level.regions.emplace_back();
    area.vertices = {{0, 0}, {8, 0}, {8, 8}, {0, 8}};
    area.polygons.push_back({{0, 1, 2, 3}});
    level.grid.width = level.grid.height = 1;
    level.grid.origin = {3, 3};
    level.grid.spacing = 2;
    level.grid.cells.resize(1);
    level.grid.cells.front().shape = vortex::CellShape::inset;
    w::validate(level);
    std::vector<vortex::Segment> obstacles;
    w::visitBoundaries(level, [&](const w::Boundary& edge, w::Id) { obstacles.push_back(edge.line); });
    const auto at = [](const auto& region, const auto& polygon, std::size_t i) {
        return region.vertices[polygon.vertices[i]];
    };
    const auto eye = w::interiorViewpoint(level.regions, at, obstacles, 4, .5, 1e-8, 1e-8);
    require(obstacles.size() == 4 && eye && eye->clearance == 2, "query grid inside region");
    struct Tile { std::array<std::uint8_t, 4> indices; };
    using Storage = vortex::IndexedPatches<Tile, unsigned>;
    const Storage::Slots base{Tile{{1, 2, 3, 4}}};
    Storage patches;
    const auto translate = [](unsigned column) {
        return vortex::IndexedPatch{0, 0, {0, 0, 1, 2}, {int(column), 0, 1, 2}};
    };
    unsigned calls = 0;
    const auto publish = [&](const auto& catalog, auto index) {
        require(index == 0 && catalog.front()->indices[3] == 3, "patch upload");
        ++calls;
    };
    for (unsigned i = 0; i < 2; ++i)
        require(patches.update(base, 2, 2, {1}, translate, publish), "edited slots");
    require(calls == 1 && base.front()->indices[3] == 4, "immutable base");
}
void gridCase() {
    queryCase();
    constexpr int unit=65536;
    const auto strip=vortex::first_person::projectPairedStrip(
        {-2*unit,unit,2*unit,unit},0,unit,.5,16,8);
    require(strip.column==8 && strip.pair==4,"clipped strip");
    const auto sample=vortex::first_person::samplePairedStrip(4,1,8,12,4);
    require(sample.height==10 && sample.pair==3,"strip phase");
    GridScene grid;
    std::vector<std::uint32_t> pixels;
    std::vector<std::uint8_t> mask;
    for (const bool reverse:{false,true,false}) {
        const auto view=grid.prepare(reverse);
        for (auto hit:grid.hits) {
            require(hit.depth==163840 && hit.scale==2 && hit.x==(reverse ? 1 : 4) &&
                    hit.y==2 && hit.column==(reverse ? 4 : 3),"projected contact");
        }
        for (int repeat=0;repeat<3;++repeat) {
            require(grid.frame.render(grid.workers,view,pixels,&mask),"tabulated draw");
            require(pixels==grid.reference(reverse),"tabulated geometry and material");
            require(std::count(mask.begin(),mask.end(),1)==4*grid.width,"ceiling coverage before columns");
        }
    }
}

void fieldCase() {
    FieldScene scene;
    vortex::first_person::RenderBuffers buffers;
    std::vector<std::uint32_t> pixels;
    for (unsigned step=0;step<6;++step) {
        scene.update(step);
        require(vortex::first_person::render(scene.view,scene.style,pixels,buffers),"field CPU");
        require(pixels==fieldReference(step,false),"field RGB geometry");
        require(scene.indexed.cpu()==fieldReference(step,true),"field indexed geometry");
    }
    vortex::first_person::RayLighting field(scene.geometry,2,1,.25);
    vortex::lighting::Light lamp;
    lamp.id = 1;
    lamp.position = {4.5,1,1};
    lamp.radius = 4;
    lamp.color = {1,0,0};
    field.update(scene.geometry,{lamp},0);
    scene.view.radiance = &field;
    const auto original = pixels;
    require(vortex::first_person::render(scene.view,scene.style,pixels,buffers) && pixels != original,
            "spatial RGB in a segment scene");
    vortex::first_person::RayLighting::Options options;
    options.ambient = vortex::lighting::Color{.25f,.25f,.25f};
    options.occluders.push_back({{4,0},{4,2}});
    vortex::first_person::RayLighting exposed(scene.geometry,2,1,.25,options);
    exposed.setCasters(scene.style.layers,scene.style.layerCount);
    exposed.update(scene.geometry,{lamp},0);
    scene.view.radiance = &exposed;
    const auto additive = pixels;
    require(vortex::first_person::render(scene.view,scene.style,pixels,buffers) && pixels != additive,
            "exposure in a segment scene");
    const auto previous = exposed.map().revision;
    exposed.setPlaneEmission(true,172);
    exposed.setAmbient({.05f,.06f,.08f});
    exposed.update(scene.geometry,{lamp},0,nullptr,true);
    require(exposed.map().revision != previous && !exposed.field().stats().rays,
            "changing ambient with cached visibility");
}
void layersCase() {
    vortex::IndexedLayers layers(2);
    std::array<std::uint32_t,256> palette{};
    palette[1]=7; palette[2]=9;
    std::vector<std::uint32_t> base{1,2,3,4,5},frame=base;
    std::array<int,2> at{-1,1};
    std::array<bool,2> shown{};
    int redraws=0;
    auto set=[&](int i) {
        layers.set(i,{at[i],0,3,1},0,std::array<int,1>{i},[&](auto& pixels) {
            ++redraws; pixels={std::uint8_t(i+1),0,std::uint8_t(i+1)};
        });
        shown[i]=true;
    };
    auto check=[&](bool changed) {
        auto expected=base;
        for (int i=0;i<2;++i) if (shown[i]) for (int offset:{0,2}) {
            int x=at[i]+offset;
            if (x>=0 && x<5) expected[x]=palette[i+1];
        }
        require(layers.repaint(5,1,palette,base,frame)==changed && frame==expected,"retained composition");
    };
    set(0);set(1);check(true);set(1);check(false);
    require(redraws==2,"no source redraw");
    at[0]=1;set(0);check(true);at[1]=2;set(1);check(true);
    for (int i:{1,0}) { shown[i]=false;layers.hide(i);check(true); }
}
void pacedCase() {
    // At 72 Hz every simulation update consumes four ticks. Carry an
    // incomplete interval across irregular presentation timestamps.
    Room room(false);
    vortex::StepClock<std::uint16_t,72,1> timer;
    std::array<unsigned,3> countdown{{0,1,0}};
    unsigned tick=0;
    for (auto ns:{1000000,150000001,150000001,480000000,1000000000})
        require(timer.run(ns,250000000,[]{return 4u;},[&](unsigned step) {
            vortex::countdownDigits(countdown,0,{60,72},step);
            room.advance(tick++);
            return true;
        }),"paced sequence");
    require(tick==18 && room.frame==8 && room.impacts==1 && !room.shots.size() && !room.leaf().travel &&
            !timer.pending() && countdown==decltype(countdown){},"paced room simulation");
}

void pauseCase() {
    namespace fp=vortex::first_person;
    Room room(false);
    room.advance(0);
    RoomView observer;
    fp::RenderWorkers workers(2);
    fp::LayerCapture capture;
    fp::RenderBuffers buffers;
    int draws=0;
    vortex::OverlayFrame pause;
    vortex::OverlayComposer composer;
    vortex::OverlayRequest request{RoomView::layout,vortex::OverlayKey::capturedWorld,true};
    const auto world=[&](auto& pixels) {
        ++draws;
        observer.draw(room,[&](const auto& view,auto style,const auto&,const auto*)->const auto& {
            capture.bind(style,0);
            require(workers.threadCount()==2 && fp::LayerCapture::projected(view,style.layers[0])>0,
                    "paused actor projection");
            require(workers.render(view,style,pixels,buffers),"worker render");
            return pixels;
        });
        return capture.changed>0 && capture.before.size()==pixels.size();
    };
    const auto border=vortex::OverlayBorder::sample(40,40,[](int){return 0;},[](int,bool){return 0u;});
    vortex::IndexedPage<bool,unsigned> legend;
    std::array<std::uint8_t,16> sheet{};
    std::vector<int> lines{1};
    for (int i=0;i<3;++i) {
        const auto color=i==1 ? 0x112233ffu : 0x224466ffu;
        if (i==1) lines.push_back(2);
        legend.update({sheet.data(),sheet.size(),4,4},1,i==1,unsigned(i),lines,[&] {
            auto colors=vortex::palette::generate(vortex::ChannelEncoding::upperSixBits,
                [](unsigned index,unsigned){return index%64;});
            vortex::palette::update(colors,0,1,vortex::ChannelEncoding::byte,[&](auto) {
                return vortex::palette::Color{std::uint8_t(color>>24),std::uint8_t(color>>16),std::uint8_t(color>>8)};
            });
            return colors;
        },[](auto canvas,int y) {
            canvas.line(0,y,3,y,11);
            return vortex::IndexedRect{0,y,4,1};
        },[&](auto canvas) {
            canvas.dot(i,3,15);
            return vortex::IndexedRect{i,3,1,1};
        });
        require(legend.pixels()[4]==0x2c2c2cff && legend.pixels()[12+i]==0x3c3c3cff &&
                (i==0 || legend.pixels()[8]==0x2c2c2cff),"indexed annotations and animation");
        require(pause.draw(request,world,[](auto&){return true;},[&](auto& map) {
            vortex::blitNearest(legend.pixels().data(),4,4,4,map.data(),64,4,4,0,0,1,1);
            return true;
        }),"modal HUD");
        const auto* image=composer.compose(request.layout,pause.world(),&pause.image(),*request.key,&border);
        require(image && image->front()==color && image->at(2*128)==0x2c2c2cff &&
                image->at(6*128+2*i)==0x3c3c3cff && draws==1 && pause.retainedBase()==bool(i),
                "modal redraw kept world");
    }
    const auto bare=vortex::OverlayRequest::worldOnly(request.layout.width,request.layout.height,true);
    require(pause.draw(bare,world) && !pause.retainedBase() && pause.image().empty() &&
            pause.draw(bare,world) && pause.retainedBase() && draws==2,"resident world without a HUD");
}
void audioCase() {
    vortex::audio::Sn76489Noise noise;
    require(noise.write(0xe4) && noise.write(0xf0), "noise voice");
    vortex::audio::BlockStream<16, 2> stream;
    std::array<float, 48> wave{};
    unsigned phase = 0, changes = 0;
    stream.render(wave.data(), wave.size(), 1, 0, [&](float* buffer, std::size_t count) {
        vortex::audio::renderTimed(buffer, count, phase, 10, [] { return 1u; },
            [&](float* p, std::size_t n) { noise.render(p, n); },
            [&] { ++changes; noise.write(0xf1); });
        return true;
    });
    require(phase == 8 && changes == 4 && wave.front() != 0, "noise across callbacks");
#ifdef VORTEX_HAS_FM
    vortex::audio::Opn2 chip;
    require(chip.write(1, 0xb0, 7) && !chip.write(2, 0xb0, 7), "FM banks");
    chip.render(wave.data(), wave.size());
    require(std::isfinite(wave.back()), "FM output");
    vortex::audio::FmSynth synth({120,1,50,8000});
    for (unsigned op : {0u,3u}) {
        require(synth.write(0x20 + op, 1) && synth.write(0x60 + op, 0xf0), "FM operator");
    }
    require(synth.write(0xa0, 0x80) && synth.write(0xb0, 0x31), "FM note");
    std::array<float,1024> output{};
    unsigned ticks = 0;
    synth.render(output.data(), output.size(), &ticks, [](void* count) noexcept {
        ++*static_cast<unsigned*>(count);
    }, [](void*) noexcept { return .125f; });
    require(ticks == 2 && std::any_of(output.begin() + 100, output.end(),
            [](float sample) { return sample != .125f; }), "installed FM and PCM");
#endif
    vortex::ActiveClock clock(true,10);
    require(clock.sample(20)==10,"active elapsed");
    clock.focus(false,25);
    require(clock.sample(200)==0,"paused");
    clock.focus(true,950);
    require(clock.sample(953)==3,"resume excludes inactive interval");
    vortex::audio::ChannelPair channels({1,0});
    channels.setSamples({{{.4f,.5f,.6f},1,{}},{{.9f,.2f},1,{}},{{-.5f},1,{}}});
    require(channels.cues(std::array<vortex::audio::ChannelCue,2>{{{0,0},{1,1}}}),"cue batch");
    float value{};
    channels.render(&value,1);require(value==1.f,"saturated sum");
    channels.replace(1,2);channels.render(&value,1);require(value==0.f,"independent playheads");
    channels.replace(1,{});channels.render(&value,1);require(value==.6f,"unaffected channel tail");
}
}
int main(int argc,char** argv) try {
    const std::string name=argc==2 ? argv[1] : "";
    if (name=="lateral" || name=="vertical") for (unsigned draws:{0,1,4}) roomCase(name=="vertical",draws);
    else if (name=="combined") {sequenceCase();pacedCase();}
    else if (name=="navigation") navigationCase();
    else if (name=="regions") {regionCase();room_test::sectorMovement();room_test::sectorScene();}
    else if (name=="neighborhoods") room_test::neighborhoods();
    else if (name == "timing") {
        room_test::stageTiming();
        room_test::frameTiming();
        room_test::presentationTiming();
        room_test::synchronizedAnimation();
    } else if (name == "effects") {
        room_test::panelOrder();
        room_test::flightAndBurst();
        room_test::starsAndMarks();
    }
    else if (name=="lighting") lightCase();
    else if (name=="grid") gridCase();
    else if (name=="map") mapCase();
    else if (name=="field") fieldCase();
    else if (name=="layers") {layersCase();pauseCase();room_test::compassAndText();}
    else if (name=="audio") audioCase();
    else return 2;
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
