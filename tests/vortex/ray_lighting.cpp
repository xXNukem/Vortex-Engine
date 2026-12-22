#include <vortex/render/first_person/ray_lighting.h>
#include <vortex/render/first_person/ray_world.h>
#include <vortex/render/first_person/render_workers.h>
#include <vortex/render/first_person/sprites/sprite_renderer.h>

#include <vortex/effects/decal.h>
#include <vortex/render/first_person/decals/decal_material.h>
#include <algorithm>
#include <memory>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
}

int main() try {
    using namespace vortex;
    using namespace vortex::first_person;
    const Texture tile{2,1,{{80,60,55},{120,80,40}}};
    require(meanRgb(tile,0,0,2,1)[0] == 100 && meanRgb(tile,1,0,2,1)[0] == 0,"patch means");
    RayWorld world;
    world.replace([](auto emit) {
        emit({0,0},{0,8},1);
        emit({0,8},{8,8},1);
        emit({8,8},{8,0},1);
        emit({8,0},{0,0},1);
        emit({4,0},{4,3},2);
        emit({4,5},{4,8},2);
    },RayIndex::forceGrid);
    const auto scene = [&](double opening) {
        auto prepared = world.prepare({2,4,0},{95,73,1,2,1.3});
        auto geometry = prepared.scene;
        if (opening < 1)
            geometry.dynamicSurfaces.push_back(prepareRaySurface({4,3+opening*2},{4,5},{2,4},3,1-opening));
        return geometry;
    };
    RenderWorkers workers(3);
    auto geometry = scene(0);
    lighting::Light lamp;
    lamp.id = 1;
    lamp.position = {2,4,1};
    lamp.radius = 9;
    lamp.color = {1,0,0};
    RayLighting field(geometry,2,2,.25);
    for (double phase : {0.,.25,1.,0.}) {
        geometry = scene(phase);
        field.update(geometry,{lamp},0,&workers);
        require(bool(field.point(6,4,1)) == (phase == 1),"door centre");
        require(bool(field.point(6,2.4,1)) == (phase > 0),"partial aperture");
        require(bool(field.plane(6,4,false)) == (phase == 1),"floor occlusion");
        require(bool(field.plane(6,4,true)) == (phase == 1),"ceiling occlusion");
        require(field.plane(2,4,false) != 0 && !field.plane(-1,4,false),"floor extent");
        const auto projection = standardProjection(95,73,0,1,1.3);
        View view{{2,4,0},projection.columns,2,projection.planeAndSpriteFocal,geometry};
        const PlaneBank planes{tile,tile};
        sprites::Bank bank;
        bank.images.push_back({tile,1,1,{1,1}});
        const std::vector<sprites::Instance> actors{{3.5,4,1,.5,0}};
        const SpriteLayer actorLayer{&bank,&actors};
        SceneStyle style;
        style.layers = &actorLayer;
        style.layerCount = 1;
        style.planes = &planes;
        style.planeRepeat = 2;
        style.wallMaterial = [](const void*, const RayHit&) { return WallSample{nullptr,0,{65,68,72}}; };
        std::vector<std::uint32_t> original,lit,parallel;
        RenderBuffers base,out,threaded;
        require(render(view,style,original,base),"baseline");
        view.radiance = &field;
        require(render(view,style,lit,out) && workers.render(view,style,parallel,threaded),"render");
        require(original != lit && lit == parallel,"worker equivalence");
        require(!base.depth.empty() && !base.wallDepthColumns.empty() &&
                base.wallDepthColumns == out.wallDepthColumns && out.wallDepthColumns == threaded.wallDepthColumns &&
                base.wallCoverage == out.wallCoverage && out.wallCoverage == threaded.wallCoverage &&
                base.depth == out.depth && out.depth == threaded.depth,"coverage and depth");
        const SpriteLayer emissive{&bank,&actors,true};
        style.layers = &emissive;
        require(render(view,style,parallel,threaded) && lit != parallel && out.depth == threaded.depth,
                "self-lit layer");
        const auto rev = field.map().revision;
        field.update(geometry,{lamp},0,&workers,true);
        require(field.map().revision == rev,"static update");
    }
    // A shadow-only post lies between the light and a far wall, without
    // changing the ray hit or the indices of an actual sliding leaf.
    RayLighting::Options options;
    options.ambient = lighting::Color{.25f,.25f,.25f};
    options.occluders.push_back({{3,3.8},{3,4.2}});
    RayLighting exposed(geometry,2,2,.25,options);
    const auto ambient = options.ambient->rgb();
    require(exposed.exposure() && !field.exposure() &&
            exposed.resolve(0x806040ff,ambient) == 0x403020ff &&
            exposed.resolve(0x806040ff,0x808080) == 0x806040ff,"exposure response");
    for (double phase : {0.,.25,1.,0.}) {
        geometry = scene(phase);
        exposed.update(geometry,{lamp},0,&workers,true);
        const auto hit = castPreparedSceneRay(geometry,{1,0});
        const auto coord = exposed.wall(geometry,hit);
        const auto onWall = exposed.map().radiance(coord.face,coord.u,.5);
        require(hit.distance == (phase == 1 ? 6 : 2) && onWall == ambient,"shadow on leaf and back wall");
        require(exposed.plane(6,4,false) == ambient && exposed.plane(6,4,true) == ambient &&
                exposed.point(6,4,1) == ambient,"post shadow on planes and actor");
        require((exposed.plane(6,2.4,false) != ambient) == (phase > 0),"light through moving aperture");
        if (phase == 1) {
            require(exposed.map().radiance(coord.face,.25,.5) != ambient,"lit part of back wall");
            require(exposed.plane(6,5.5,false) != ambient,"lit floor next to shadow");
        }
    }
    sprites::Projection projection{95,73,30,1};
    projection.radiance = &exposed;
    sprites::Instance sprite{6,4,1,.5,0};
    require((projection.gain(sprite) >> 8) == ambient,"shadowed sprite gain");
    // At x=3 the fixed post covers slopes [-.2,.2]. At x=4 the open
    // doorway admits slopes (-.5,.5). The two-row image is centred at z.
    const sprites::Image image{{1,2,{{50,50,50},{50,50,50}}},0,1,{1,1}};
    for (auto* pool : {&workers, static_cast<RenderWorkers*>(nullptr)}) {
        for (bool open : {true,false}) {
            geometry = scene(open ? 1. : 0.);
            exposed.update(geometry,{lamp},0,pool,true);
            for (double x : {4.5,5.,6.,7.5}) {
                for (double slope : {0.,-.1,.1,-.35,.35,-.65,.65}) {
                    const double y = 4 + slope * (x-2);
                    const bool lit = open && std::abs(slope) > .2 && std::abs(slope) < .5;
                    const auto correct = [&](unsigned rgb) {
                        return lit ? rgb > ambient && (rgb & 65535u) == (ambient & 65535u) : rgb == ambient;
                    };
                    for (double z : {.5,1.,1.5}) {
                        const sprites::Instance actor{x,y,z,.5,0};
                        const auto direct = exposed.point(x,y,z);
                        const auto gain = projection.gain(actor);
                        const auto rows = projection.vertical(actor,image);
                        require(exposed.field().visible(lamp.position,{x,y,z},exposed.atlas()) == lit,
                                "post and doorway visibility");
                        require(correct(direct) && gain == ((direct << 8) | 255u),"sprite point and gain");
                        require(rows.middle == direct && correct(rows.top) && correct(rows.bottom),
                                "vertical sprite shadow");
                    }
                }
            }
        }
    }
    sprite.selfLit = true;
    require(exposed.resolve(0x807060ff,projection.gain(sprite) >> 8) == 0x807060ff,"self-lit sprite");
    const auto initial = exposed.map().words;
    const auto revision = exposed.map().revision;
    const lighting::Color dim{.03f,.04f,.05f};
    exposed.setAmbient(dim);
    require(exposed.map().revision == revision,"ambient changed before publication");
    exposed.update(geometry,{lamp},0,&workers,true);
    require(exposed.map().revision != revision && !exposed.field().stats().rays &&
            exposed.plane(6,4,false) == dim.rgb() && exposed.point(6,4,1) == dim.rgb() &&
            exposed.plane(2,4,false) != dim.rgb(),"ambient invalidation with live source");
    const auto dimmed = exposed.map().revision;
    exposed.setAmbient(dim);
    exposed.update(geometry,{lamp},0,&workers,true);
    require(exposed.map().revision == dimmed,"repeated ambient republished");
    bool rejected = false;
    try { exposed.setAmbient({1.01f,0,0}); }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected,"ambient range");
    exposed.setAmbient(*options.ambient);
    exposed.update(geometry,{lamp},0,&workers,true);
    require(!exposed.field().stats().rays && exposed.map().words == initial,"ambient restore");
    auto switched = lamp;
    switched.intensity = 0;
    exposed.update(geometry,{switched},1,&workers);
    require(!exposed.field().stats().rays && exposed.map().words != initial,"off without recast");
    switched.intensity = .75;
    switched.color = {0,1,0};
    exposed.update(geometry,{switched},2,&workers);
    require(!exposed.field().stats().rays && exposed.plane(2,4,false) > ambient,"colour without recast");
    RayLighting cold(geometry,2,2,.25,options);
    cold.update(geometry,{switched},2);
    require(exposed.map().words == cold.map().words,"changed energy vs cold");
    geometry.dynamicSurfaces = {prepareRaySurface({3,2},{5,6},{2,4},2,1)};
    field.update(geometry,{lamp},0);
    require(!field.point(6,4,1),"diagonal occluder");
    require(!field.plane(4.12,4.2,false) && !field.plane(4.12,4.2,true),
            "interpolation across diagonal");
    lamp.position.x = 6;
    field.update(geometry,{lamp},0);
    RayLighting reference(geometry,2,2,.25);
    reference.update(geometry,{lamp},0);
    require(field.map().words == reference.map().words,"moving emitter vs cold");
    field.update(geometry,{},0);
    require(!field.plane(6,4,false),"retired emitter");
    // Finite cutouts stay in world space. A low source reaches under the
    // opening, and a second source can fill the first source's shadow.
    geometry=scene(1);
    options.occluders.clear();
    RayLighting actors(geometry,2,2,.125,options);
    sprites::Bank masks;
    masks.images.push_back({{2,2,std::vector<Rgb>(4)},1,2,{0,0,1,1}});
    std::vector<sprites::Instance> poses{{3,4,0,2,0}};
    const SpriteLayer caster{&masks,&poses};
    lamp.position={2,4,.7};
    const auto publish=[&] {
        actors.setCasters(&caster,1);
        actors.update(geometry,{lamp},0,&workers,true);
    };
    publish();
    require(actors.point(3.75,4,.7)==ambient && actors.plane(3.75,4,false)==ambient,
            "cutout shadow");
    require(actors.field().visible({2,4,1.5},{3.75,4,1.5},actors.atlas()),"transparent upper rows");
    auto fill=lamp;
    fill.id=2;
    fill.position={3.7,4,.5};
    fill.color={0,1,0};
    actors.update(geometry,{lamp,fill},0);
    require(actors.plane(3.75,4,false)>ambient,"second light did not fill shadow");
    actors.update(geometry,{lamp},0);
    const auto still=actors.map().revision;
    masks.editImage(0).indices[2]=5;
    publish();
    require(actors.map().revision==still,"opaque hue change republished geometry");
    poses.front().y=6;
    publish();
    require(actors.plane(3.75,4,false)>ambient,"moving caster");
    RayLighting rebuilt(geometry,2,2,.125,options);
    rebuilt.setCasters(&caster,1);
    rebuilt.update(geometry,{lamp},0);
    require(actors.map().words==rebuilt.map().words,"moving caster cold mismatch");
    poses.front().y=4;
    masks.editImage(0).indices.assign(4,0);
    publish();
    require(actors.point(3.75,4,.7)>ambient,"stale opacity");
    masks.editImage(0).shadowMask.assign(4,1);
    publish();
    require(actors.point(3.75,4,.7)==ambient,"independent opacity");
    poses.front().height=.25;
    publish();
    require(actors.point(3.75,4,.7)>ambient,"finite height");
    projection.radiance=&actors;
    const auto gradient=projection.vertical(poses.front(),masks.images.front());
    require(gradient.top!=gradient.bottom,"vertical sprite lighting");

    // More than 128 old/new mask faces. Exercise shadow-only refresh
    // concurrently with energy changes and movement of the other lamp.
    const auto prototype = poses.front();
    poses.assign(20,prototype);
    for (unsigned frame = 0; frame < 8; ++frame) {
        const double angle = frame * .7853981633974483;
        for (std::size_t j = 0; j < poses.size(); ++j) {
            const auto row = j/5;
            poses[j].x = 1.5 + (j%5)*.8;
            poses[j].y = 2.5 + row*.8 + .25*std::sin(angle);
            poses[j].height = 1.2;
        }
        auto orbit = fill;
        orbit.position = {3+std::cos(angle),4+std::sin(angle),1.75};
        auto fixed = lamp;
        fixed.intensity = frame%3 ? .8 : 0.;
        actors.setCasters(&caster,1);
        actors.update(geometry,{fixed,orbit},0,&workers,true);
        RayLighting cold(geometry,2,2,.125,options);
        cold.setCasters(&caster,1);
        cold.update(geometry,{fixed,orbit},0);
        require(actors.map().words==cold.map().words,"orbit and moving cutouts vs cold");
    }

    // An opaque stain and a loose stamp share the wall's response, even
    // across a supply change with no stain revision or palette update.
    auto view=world.prepare({2,4,0},{95,73,1,2,1.3});
    RayLighting paint(view.scene,2,2,.25,options);
    view.radiance=&paint;
    const decals::Material green{{0,192,0},{0,192,0},255};
    std::vector<effects::Decal> marks(1);
    auto& mark=marks.front();
    mark.point={8,4,1};
    mark.normal={-1,0,0};
    mark.surface=effects::Surface::Wall;
    mark.width=mark.height=1.5;
    SceneStyle style;
    style.wallMaterial=[](const void*,const RayHit&){return WallSample{};};
    style.decals=&marks;
    style.decalMaterials=&green;
    style.decalMaterialCount=1;
    RenderBuffers buffers;
    std::vector<std::uint32_t> pixels;
    const auto peak=[&](lighting::Color color) {
        paint.setAmbient(color);
        paint.update(view.scene,{},0,&workers,true);
        require(workers.render(view,style,pixels,buffers),"paint draw");
        unsigned maximum=0;
        for (auto pixel:pixels) maximum=std::max(maximum,(pixel>>16)&255u);
        return maximum;
    };
    const lighting::Color normal{.5f,.5f,.5f};
    const auto stamp=peak(normal);
    require(stamp>100 && peak({})<stamp && peak(normal)==stamp,"stamp exposure");
    mark.stain=std::make_shared<effects::StainLayer>();
    mark.stain->texels.fill({0,255,0});
    mark.stain->left=mark.stain->top=0;
    mark.stain->right=mark.stain->bottom=32;
    require(peak(normal)==192 && peak(dim)<20 && peak(normal)==192,"persistent paint exposure");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
