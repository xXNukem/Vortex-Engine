#include "vortex/render/first_person/render_workers.h"
#include <array>

int main() {
    using namespace vortex::first_person;
    std::array<ColumnSpans,64> columns{};
    columns.fill({0,2});
    const VerticalSpan spans[] = {{-2,4,-2,0,1,1,0},{2,5,4,0,-1,1,2}};
    const std::uint32_t atlas[] = {10,11,12,13,14,15};
    for (unsigned threads : {1u,4u}) {
        RenderWorkers workers(threads);
        std::vector<std::uint32_t> pixels(64*6);
        if (!workers.composeVerticalSpans(pixels,64,6,columns.data(),spans,2,atlas,6)) return 1;
        const unsigned expected[] = {12,13,14,13,12,0};
        for (unsigned i=0;i<pixels.size();++i)
            if (pixels[i]!=expected[i/64]) return 2;
        const auto before=pixels;
        if (workers.composeVerticalSpans(pixels,64,6,columns.data(),spans,2,atlas,4) ||
            pixels!=before) return 3;
    }
}
