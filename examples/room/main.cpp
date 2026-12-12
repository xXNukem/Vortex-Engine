#include "room_view.h"
#ifdef ROOM_METAL
#include "metal_view.h"
#endif
#include <fstream>
#include <iostream>

int main(int argc,char** argv) try {
    Room room(argc>1 && std::string(argv[1])=="vertical");
    RoomView observer;
#ifdef ROOM_METAL
    std::unique_ptr<MetalView> metal;
    if (argc>3 && std::string(argv[3])=="metal") metal=std::make_unique<MetalView>(std::initializer_list<vortex::Rgb>{RoomView::wallColor});
#endif
    for (unsigned tick=0;tick<18;++tick) {
        const auto contact=room.advance(tick);
        float pcm{};
        room.sound.render(&pcm,1);
        std::cout << tick << " travel=" << room.leaf().travel << " contact=" << int(contact)
                  << " actor=" << room.actors[0].position.x << " pcm=" << pcm << '\n';
        if (argc>2) {
            std::ofstream out(std::string(argv[2])+std::to_string(tick)+".ppm",std::ios::binary);
            out << "P6\n" << observer.width << ' ' << observer.height << "\n255\n";
            const auto& pixels=
#ifdef ROOM_METAL
                metal ? observer.draw(room,[&](const auto& view,const auto& style)->const auto& {
                    return metal->draw(view,style);
                }) :
#endif
                observer.draw(room);
            for (auto pixel:pixels) {
                const char rgb[]{char(pixel>>24),char(pixel>>16),char(pixel>>8)};
                out.write(rgb,sizeof rgb);
            }
            if (!out) return 1;
        }
    }
} catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
