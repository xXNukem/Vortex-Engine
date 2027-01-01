#include <vortex/render/first_person/raycast/grid_visibility.h>
#include <vortex/render/first_person/raycast/grid_traversal.h>
#include <algorithm>
#include <cmath>
#include <vector>
int main() {
    vortex::first_person::GridVisibility query;
    const auto any = [](int, int) {
        return true;
    };
    if (!query.collect(1, 2, -1, 0, any).empty() || !query.collect(0, 0, 0, 0, any).empty()) return 1;
    if (query.collect(17, 9, 8, 4, any).size() != 153) return 2;
    if (query.collect(17, 9, 8, 4, [](int, int) { return false; }) != std::vector<int>{76}) return 3;
    for (int k = 0; k < 57; ++k) {
        int origin = (k * 43) % 153;
        const auto pass = [k](int a, int b) {
            return (a * 7 + b * 13 + k * 17) % 11 > 2;
        };
        const auto& cells = query.collect(17, 9, origin % 17, origin / 17, pass);
        std::vector<bool> seen(153);
        for (int i : cells) {
            if (seen.at(i)) return 4;
            seen[i] = true;
        }
        for (int i = 0; i < 360; ++i) {
            const auto a = i * 0.017453292519943295;
            const int originRow = origin / 17;
            vortex::GridRayTraversal ray({{0, 0}, 17, 9, 1}, {origin % 17 + .127, originRow + .76},
                                         {std::cos(a), std::sin(a)});
            vortex::RayCellInterval step{};
            int last = origin;
            while (ray.next(step)) {
                const int b = step.y * 17 + step.x;
                if (b != last && !pass(last, b)) break;
                if (!seen.at(b)) return 5;
                last = b;
            }
        }
    }
}
