#include <vortex/render/lighting.h>

// A standalone installed-package client with no window or editor dependency.
int main() {
    using namespace vortex::lighting;
    Light light;
    light.id = 1;
    light.position = {5, 5, 10};
    light.radius = 15;
    Settings settings;
    settings.ambient = {};
    Field field;
    vortex::perspective::Catalog atlas;
    field.update({}, {}, atlas, {}, 1, {light}, 0, settings);
    const auto plane = field.slice(atlas, 10, 10, 2, true);
    return plane.sampleWorld(10, -10) != 255 || plane.sampleWorld(100, 0) != 0;
}
