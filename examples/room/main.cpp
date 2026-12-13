#include "room_view.h"
#ifdef ROOM_METAL
#include "metal_view.h"
#endif
#ifdef ROOM_INPUT
#include "room_input.h"
#endif

#include <exception>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <string>

int main(int argc,char** argv) try {
    Room room(argc>1 && std::string(argv[1])=="vertical");
    RoomView observer(room.settings);
#ifdef ROOM_INPUT
    RoomInput input;
#endif
#ifdef ROOM_METAL
    std::unique_ptr<MetalView> metal;
    if (argc>3 && std::string(argv[3])=="metal") metal=std::make_unique<MetalView>();
#endif
    for (unsigned tick=0;tick<18;++tick) {
#ifdef ROOM_INPUT
        const auto contact=room.advance(tick,std::ref(input));
#else
        const auto contact=room.advance(tick);
#endif
        std::cout << tick << " travel=" << room.leaf().travel << " contact=" << int(contact)
                  << " actor=" << room.actors[0].position.x << " flight=" << room.shots.size() << " impacts=" << room.impacts
                  << " pcm=" << room.pcm << '\n';
        if (argc>2) {
            std::ofstream out(std::string(argv[2])+std::to_string(tick)+".ppm",std::ios::binary);
            out << "P6\n" << observer.width << ' ' << observer.height << "\n255\n";
            const auto& pixels=
#ifdef ROOM_METAL
                metal ? metal->frame(observer,room) :
#endif
                observer.draw(room);
            for (auto pixel:pixels) {
                const char rgb[]{char(pixel>>24),char(pixel>>16),char(pixel>>8)};
                out.write(rgb,sizeof rgb);
            }
            out.close();
            if (!out) return 1;
        }
    }
#ifdef ROOM_INPUT
    if (!input.accepted || room.impacts!=1) return 1;
#endif
} catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
