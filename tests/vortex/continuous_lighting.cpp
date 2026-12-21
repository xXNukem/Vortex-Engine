#include <vortex/core/graphics/indexed_radiance.h>
#include <vortex/render/first_person/perspective.h>
#include <vortex/render/lighting.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace vortex::lighting;
using namespace vortex::perspective;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

Quad surface(Vector a, Vector u, Vector v) {
    return {{Vertex{a}, Vertex{a + u}, Vertex{a + u + v}, Vertex{a + v}}, {0xffffffffu}};
}

Light lamp(Vector at) {
    Light source;
    source.id = 1;
    source.position = at;
    source.width = source.height = 0;
    source.radius = 4;
    return source;
}

Settings settings() {
    Settings s;
    s.ambient = {};
    s.spacing = .25;
    s.fixedRevision = 1;
    return s;
}

// Render a frontal unit wall using perspective-correct receiver coordinates.
// The indexed renderer transports endpoint gains in probe-sized spans.
// Compare in gain space before either palette or exposure response.
void parity() {
    Catalog catalog;
    Batch mesh{surface({1, .5, -.5}, {0, -1, 0}, {0, 0, 1})};
    mesh.front().tile = catalog.append({1, 1, {{255, 255, 255}}});
    Field field;
    auto source = lamp({.4, .25, -.25});
    source.color = {.75f, .5f, 1.f};
    field.update(mesh, {}, catalog, {}, 1, {source}, 0, settings());
    Frame image;
    require(image.render(Camera({}, 0, 0, 64, 64, 64), catalog, mesh, {}, {0, 0, &field.map()}),
            "Perspective wall");
    int error = 0;
    for (unsigned y = 0; y < 64; ++y) {
        const auto read = [&](unsigned x) {
            return field.map().radiance(0, (x + .5) / 64, 1 - (y + .5) / 64);
        };
        for (unsigned x = 0; x < 64; x += 16) {
            const vortex::SpanLight span{read(x), read(x + 15)};
            for (unsigned j = 0; j < 16; ++j) {
                const auto indexed = span.sample(j, 16);
                const auto perspective = image.rgba.at(y * 64 + x + j) >> 8;
                for (unsigned shift : {0, 8, 16})
                    error = std::max(error, std::abs(int(indexed >> shift & 255) -
                                                     int(perspective >> shift & 255)));
            }
        }
    }
    std::cout << "Perspective compared with indexed spans, max RGB delta " << error << '\n';
    require(error <= 1, "Projected wall differs from indexed receiver");
}

void subdivisions(bool vertical) {
    const auto light = lamp(vertical ? Vector{8, -.75, 8} : Vector{8, 8, .75});
    std::vector<int> reference;
    for (int n : {1, 4, 16, 64}) {
        Field field;
        Batch mesh;
        const double step = 16. / n;
        const Vector row = vertical ? Vector{0, 0, step} : Vector{0, step, 0};
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i)
                mesh.push_back(surface(Vector{step * i, 0, 0} + row * j, {step, 0, 0}, row));
        field.update(mesh, {}, {}, {}, 1, {light}, 0, settings());
        const auto& map = field.map();
        int error = 0;
        std::size_t sample = 0;
        for (int j = 0; j < 1024; j += 5) {
            for (int i = 0; i < 1024; ++i) {
                const double u = i / (64 * step), v = j / (64 * step);
                const auto face = int(v) * n + int(u);
                const auto rgb = map.radiance(face, u - int(u), v - int(v));
                const int code = int(rgb >> 16);
                if (n == 1) reference.push_back(code);
                error = std::max(error, std::abs(reference[sample++] - code));
            }
        }
        std::cout << (vertical ? "wall " : "plane ") << n << " samples " << sample << " max " << error
                  << '\n';
        require(error <= 1, "subdivision changes radiance");
        require(reference[102 * 1024 + 512] > 100, "unlit reference");
        require(reference[102 * 1024 + 508] == reference[102 * 1024 + 516], "asymmetric intersection");
    }
}

void environment() {
    Environment g;
    g.width = 2;
    g.height = 2;
    g.cells.resize(4);
    for (auto& cell : g.cells)
        cell.enabled = true;
    g.cells[0].ambient = {.5, 0, .4};
    g.cells[1].exposure = 1;
    g.cells[2].ambient = {0, .7, 0};
    g.sky = {.6, .4, .4};
    g.occlusion = .54;
    g.bounce = .24;
    auto s = settings();
    s.environment = &g;
    const auto floor = [](double x, double y, double width) {
        return surface({x, y, 0}, {width, 0, 0}, {0, 1, 0});
    };
    Batch batch{floor(0, 0, 1), floor(1, 0, 1), floor(0, 1, 1), floor(1, 1, 1)};
    Field field;
    field.update(batch, {}, {}, {}, 1, {}, 0, s);
    for (int k = 0; k < 2; ++k) {
        g.cells[3].enabled = !k;
        ++g.revision;
        field.update(batch, {}, {}, {}, 1, {}, 0, s);
        Field clean;
        clean.update(batch, {}, {}, {}, 1, {}, 0, s);
        const auto& m = field.map();
        require(m.words == clean.map().words, "local environment rebuild");
        for (int j = 0; j <= 64; ++j)
            for (int shift : {0, 8, 16}) {
                auto read = [&](unsigned f, double x) {
                    return int(m.radiance(f, x, j / 64.) >> shift & 255);
                };
                require(std::abs(read(0, 1) - read(1, 0)) <= 1, "open ambient edge");
            }
    }
    // Three coplanar faces end at a transverse opaque wall. Matching
    // corners must not choose different sides of a grazing shadow.
    Field elbow;
    elbow.update({floor(1, 0, 1), floor(1, 1, 1), floor(0, 1, 1), surface({1, 1, 1}, {-1, 0, 0}, {0, 0, -1})},
                 {}, {}, {}, 1, {lamp({.5, 1.5, .5})}, 0, settings());
    require(elbow.map().radiance(0, 0, 1) == elbow.map().radiance(1, 0, 0), "grazing endpoint");
    const auto leaf = surface({1, 0, 0}, {0, 1, 0}, {0, 0, 1});
    g.sky = {};
    g.cells[0].ambient = {};
    g.cells[2].ambient = {};
    g.cells[1].ambient = {1, 0, 0};
    ++g.revision;
    field.update(batch, {leaf}, {}, {}, 2, {}, 0, s);
    require(field.map().radiance(0, 1, .5) == 0, "ambient through closed leaf");
    field.update(batch, {}, {}, {}, 3, {}, 0, s);
    require(field.map().radiance(0, 1, .5) != 0, "dark opening");
    Field split;
    split.update({floor(0, 0, .875), floor(.875, 0, 1.125)}, {}, {}, {}, 1, {lamp({.7, .35, .5})}, 0,
                 settings());
    for (double v : {0., .125, .5, .75, 1.})
        require(std::abs(int(split.map().radiance(0, 1, v) >> 16) -
                         int(split.map().radiance(1, 0, v) >> 16)) <= 1,
                "unequal widths");
}

void corridor(std::ostream* log) {
    Batch tunnel{surface({0, 0, 0}, {12, 0, 0}, {0, 4, 0}), surface({0, 4, 2}, {12, 0, 0}, {0, -4, 0}),
                 surface({0, 0, 0}, {0, 0, 2}, {12, 0, 0}), surface({0, 4, 0}, {12, 0, 0}, {0, 0, 2})};
    const auto door = [](double offset) {
        return surface({6, offset, 0}, {0, 0, 2}, {0, 4, 0});
    };
    Field field;
    auto light = lamp({5, 2, .75});
    const auto s = settings();
    int largest = 0;
    double displacement = 0;
    int revision = 0;
    struct Track {
        Vector from, delta;
    };
    for (auto track : std::array<Track, 8>{{{{5, 2, .75}, {1, 0, 0}},
                                            {{6, 1, .75}, {0, 1, 0}},
                                            {{6, 2, .5}, {0, 0, .5}},
                                            {{5, 1, 1}, {.7, .7, 0}},
                                            {{5, .5, .75}, {1, 0, 0}},
                                            {{5, .5, .75}, {0, 1, 0}},
                                            {{.5, .5, .75}, {.7, .7, 0}},
                                            {{5, 2, .75}, {1, 0, 0}}}}) {
        ++revision;
        const bool closed = revision == 8;
        const Batch panels{door(closed ? 0 : 4)};
        int previous = 0;
        for (int i = 0; i <= (closed ? 48 : 128); ++i) {
            light.position = track.from + track.delta * (i / 64.);
            const auto begin = std::chrono::steady_clock::now();
            field.update(tunnel, panels, {}, {}, revision, {light}, 0, s);
            const auto ms =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin);
            const auto at = [&](double x) {
                return int(field.map().radiance(0, x / 12, light.position.y / 4) >> 16);
            };
            int peak = -1;
            double where = 0;
            for (int k = 0; k <= 768; ++k) {
                const auto c = at(k / 64.);
                if (c > peak) {
                    peak = c;
                    where = k / 64.;
                }
            }
            if (!closed) displacement = std::max(displacement, std::abs(where - light.position.x));
            if (closed) require(at(6.5) == 0, "through obstacle");
            const auto value = at(5.5);
            if (i) largest = std::max(largest, std::abs(value - previous));
            previous = value;
            if (log)
                *log << revision << ',' << i << ',' << light.position.x << ',' << light.position.y << ','
                     << light.position.z << ',' << where << ',' << peak << ',' << value << ',' << ms.count()
                     << '\n';
        }
    }
    std::cout << "1/64 step, max delta " << largest << ", peak offset " << displacement << '\n';
    require(largest <= 4 && displacement <= .25, "mobile emitter continuity");
    light.position = {5, 2, 1};
    light.shape = Shape::Rectangle;
    light.width = 1;
    light.height = .5;
    light.lifetime = 1;
    light.animation.repeat = Repeat::Once;
    light.animation.tracks[0].keys = {{0, 1}, {1, 0}};
    for (double slide : {0., 1., 2., 3., 4., 0.}) {
        field.update(tunnel, {door(slide)}, {}, {}, ++revision, {light}, 0, s);
        require(field.visible({5, 2, 1}, {7, 2, 1}, {}) == (slide > 2), "door visibility");
    }
    int previous = 256;
    for (int i = 0; i <= 64; ++i) {
        auto green = light, blue = light;
        light.color = {1, 0, 0};
        green.id = 2;
        green.color = {0, 1, 0};
        green.position.y += .25;
        blue.id = 3;
        blue.color = {0, 0, 1};
        blue.position.y -= .5;
        field.update(tunnel, {}, {}, {}, 20, {light, green, blue}, i / 64., s);
        const auto c = field.map().radiance(0, .5, .5);
        require(i || ((c >> 16) && (c & 255) && (c & 0xff00)), "RGB area");
        require(int(c >> 16) <= previous, "pulse decay");
        previous = c >> 16;
    }
    require(!previous, "pulse expiry");
    const auto base = vortex::IndexedRadiance::modulation;
    const vortex::SpanLight span{base | 0x202020u, base | 0xeeeeeeu};
    require(span.apply(0x804020ffu, 0, 32) != span.apply(0x804020ffu, 5, 32) &&
                span.apply(0x804020ffu, 8, 32) != span.apply(0x204080ffu, 8, 32),
            "light independent of texel");
}
}
int main(int argc, char** argv) try {
    std::ofstream out;
    if (argc == 2) {
        out.open(argv[1]);
        out << "track,step,x,y,z,peakX,peakR,controlR,updateMs\n";
    }
    Catalog catalog;
    const vortex::Texture image{2, 1, {{255, 0, 0}, {0, 255, 0}}};
    const std::vector<std::uint8_t> selection{1, 0};
    const auto opaque = catalog.appendSelection(image, {}, &selection);
    const auto cut = catalog.appendSelection(image, {1, 0}, &selection);
    require(catalog.sample(opaque, 0, 0) == 0xff0000ffu && catalog.sample(opaque, .5, 0) == 255 &&
                !catalog.sample(cut, .5, 0),
            "RGB selection and opacity");
    parity();
    subdivisions(false);
    subdivisions(true);
    environment();
    corridor(argc == 2 ? &out : nullptr);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
