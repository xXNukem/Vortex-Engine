#pragma once
#include <vortex/render/first_person/indexed_grid.h>
#include <vortex/render/lighting.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

// Each family shares one source image. Author only the palette, the lookup
// tables and the native projections. Lighting selects all resident variants.
class IndexedLightScene {
public:
    const int width;
    static constexpr int height=8;
    std::array<std::uint32_t,256> palette{};
    vortex::first_person::IndexedGridFrame frame;
    vortex::first_person::RenderWorkers workers{2};
    explicit IndexedLightScene(int columns=4) : width(columns),view_{{},palette,{},this,
        [](const void*,int,int) { return vortex::first_person::GridTiles{0,1}; },
        [](const void* ctx,unsigned slot){return static_cast<const IndexedLightScene*>(ctx)->material(slot);}} {
        if (width!=4 && width!=8) throw std::invalid_argument("No projection for this fixture");
        for (unsigned i=0;i<texels_.size();++i) texels_[i].fill(std::uint8_t(i+1));
        view_.panorama=material(0);
        // Two fixed camera profiles use the same eight tabulated directions.
        for (int i=4-width/2;i<4+width/2;++i) directions_.push_back({headings_[i],0,unit});
        auto& image=bank_.images.emplace_back();
        image.texture.width=image.texture.height=64;
        image.indices.assign(4096,0);
        // Only the left half of the two-pixel-wide projected sprite is opaque.
        for (int y=0;y<64;++y) std::fill_n(image.indices.begin()+64*y,32,4);
        constexpr unsigned gains[]{10,90,210,147};
        for (unsigned table=0;table<4;++table) {
            const unsigned v=gains[table];
            selectors_[v][0]=std::uint8_t(table);
            for (unsigned shape=1;shape<=4;++shape) {
                const auto n=4*table+shape;
                tables_[table][shape]=std::uint8_t(n);
                palette[n]=((shape==3 || shape==4 ? v : 0)<<24) |
                           ((shape==1 || shape==4 ? v : 0)<<16) |
                           ((shape==2 || shape==4 ? v : 0)<<8) | 255;
            }
        }
    }
    IndexedLightScene(const IndexedLightScene&)=delete;
    vortex::IndexedLighting lighting() const { return {selectors_,tables_}; }
    bool masked{};
    void pulse(double seconds, bool exposure = false) {
        using namespace vortex::lighting;
        Environment environment;
        environment.width = environment.height = 1;
        environment.sky = {.1f, .15f, .25f};
        environment.cells.push_back({{}, white, 1, true});
        Settings settings;
        settings.ambient = {};
        settings.environment = &environment;
        Light light;
        light.id = 1;
        light.position = {.4, .5, .5};
        light.color = {.75f, .15f, 0};
        light.lifetime = 1;
        Pulses pulses;
        pulses.submit(light);
        pulses.retire(seconds);
        Field field;
        vortex::perspective::Catalog atlas;
        field.update({}, {}, atlas, {}, 1, pulses.lights(), seconds, settings);
        gain_ = field.sample({.5, .5, .5}, atlas).rgb();
        vortex::IndexedRadiance response{&gain_,
                                         [](const void* ctx, vortex::Receiver, int, int, unsigned, double,
                                            double) { return *static_cast<const std::uint32_t*>(ctx); }};
        response.exposure = exposure;
        response.subdivisions = [](const void*, int, int) {
            return 4u;
        };
        prepare(false, response);
    }
    vortex::IndexedMaterial material(std::size_t shape) const {
        static constexpr std::array<std::uint8_t, 4> pattern{{1, 0, 1, 1}};
        vortex::IndexedMaterial result{texels_.at(shape).data(), 2, 2, palette.data()};
        if (masked) result.emission = pattern.data();
        return result;
    }
    void prepare(bool right, vortex::IndexedRadiance rgb={}) {
        std::array<std::uint8_t,16> ambient;
        ambient.fill(10);
        const int x=right ? 2 : 0;
        local_.publish({4,4,4},ambient.data(),
                       std::array<vortex::LightEmitter,2>{{{x,3,0,210},{x+1,3,0,210}}});
        prepare(local_,3,1,3,rgb);
    }
    void prepare(const vortex::IndexedLightField& field,int row,int a,int b,vortex::IndexedRadiance rgb={}) {
        using namespace vortex::first_person;
        // Look north. The wall is two cells away, its near face samples
        // the lit row. Both actors stand in that row in front of the wall.
        const GridWallPolicy map{&row,[](const void* data,int,int y) {
            return y==*static_cast<const int*>(data)+1 ?
                GridWallCell{1,GridCellShape::full,false} : GridWallCell{};
        },[](const void*,int,int,int,unsigned){return 2;},nullptr,lighting().withField(field).withRadiance(rgb)};
        const GridWallProfile profile{width,row+2,height/2,1,unit,unit/2,2};
        const GridTrace trace{profile,map,slopes_,9,directions_,seen_.data(),seen_.size(),hits_};
        view_.planes={width,row+2,width,height/2,1,width/2*unit,(row-1)*unit,0,0,1,2,0,1,false,distances_};
        const vortex::sprites::IndexedActorBatch actors{bank_,2,{0,4,4},[=](std::size_t i) {
            return vortex::sprites::IndexedActor{{(i?b:a)*unit+unit/2,row*unit,0,0}};
        }};
        frame.prepare(workers,view_,trace,{},[&](const auto& scene)->const auto& {
            return layer_.prepare(scene,actors);
        });
    }
    const vortex::first_person::IndexedGridView& view() const { return view_; }
    std::vector<std::uint32_t> cpu() {
        std::vector<std::uint32_t> pixels;
        if (!frame.render(workers,view(),pixels)) throw std::runtime_error("Indexed composition failed");
        return pixels;
    }
private:
    std::uint32_t gain_{};
    std::array<std::array<std::uint8_t,1>,256> selectors_{};
    std::array<vortex::IndexTranslation,4> tables_{};
    std::array<std::array<std::uint8_t,4>,3> texels_{};
    static constexpr int unit=65536;
    // Slopes at lateral offsets +/-0.5, 1.5, 2.5 and 3.5 over two cells.
    inline static constexpr int slopes_[]{0,4*unit,4*unit/3,4*unit/5,4*unit/7,
                                          7*unit/4,5*unit/4,3*unit/4,unit/4};
    inline static constexpr std::uint16_t headings_[]{14,15,16,17,1,2,3,4};
    inline static constexpr int distances_[]{unit,unit,unit,unit};
    std::vector<vortex::first_person::FixedDirection> directions_;
    std::vector<vortex::first_person::GridWallHit> hits_;
    std::array<std::atomic_bool,40> seen_{};
    vortex::first_person::IndexedGridView view_;
    vortex::IndexedLightField local_;
    vortex::sprites::Bank bank_;
    vortex::sprites::IndexedActorLayer layer_;
};
