#pragma once
#include "vortex/core/graphics/indexed_light_grid.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <stdexcept>
#include <string>
#include <vector>
#include <utility>

namespace vortex::world {
// Optional out-of-process session. Indices refer to a LevelSource snapshot.
// Doubles are in its native world units and radians. A provider must accept
// the entire request or throw before playback. No original data is written.
// See docs/perspective.md for payload layout and workspace ownership.
enum class Change { start, entity, endpoint, surface, cell, door, floor, ceiling, parameter };
struct Edit {
    Change kind{};
    std::size_t id{},slot{};
    std::array<double,4> values{};
};
struct Trial {
    std::filesystem::path resources;
    std::size_t ordinal{};
    std::vector<Edit> changes;
    // Optional one-time luminance projection for indexed renderers. Coordinates
    // are in provider rendering units. Empty keeps the native lighting route.
    IndexedLightField exposure{};
    // Caller owns a private temporary directory. One writer, read after close.
    void write(const std::filesystem::path& file) const {
        std::ofstream out(file);
        out.exceptions(std::ios::badbit|std::ios::failbit);
        out.imbue(std::locale::classic());
        out<<"VortexTrial1 "<<std::quoted(resources.u8string())<<" "<<ordinal<<" "<<changes.size()<<'\n'
           <<std::setprecision(17);
        for (const auto& e:changes) {
            out<<int(e.kind)<<" "<<e.id<<" "<<e.slot;
            for (double v:e.values) out<<" "<<v;
            out<<'\n';
        }
        if (!exposure.pixels().empty()) {
            const auto& g=exposure.grid();
            out<<"Exposure1 "<<g.width<<" "<<g.height<<" "<<g.cellSize<<" "
               <<g.originX<<" "<<g.originY<<" "<<unsigned(g.outside)<<'\n';
            for (auto v:exposure.pixels()) out<<unsigned(v)<<" ";
            out<<'\n';
        }
        out.close();
    }
    static Trial read(const std::filesystem::path& file) {
        std::ifstream in(file);
        in.imbue(std::locale::classic());
        std::string magic,root;
        Trial run;
        std::size_t count{};
        if (!(in>>magic>>std::quoted(root)>>run.ordinal>>count) || magic!="VortexTrial1" || count>1000000)
            throw std::runtime_error("Invalid trial header");
        run.resources=std::filesystem::u8path(root);
        run.changes.resize(count);
        for (auto& e:run.changes) {
            int k{};
            if (!(in>>k>>e.id>>e.slot) || k<0 || k>int(Change::parameter))
                throw std::runtime_error("Invalid trial index");
            e.kind=Change(k);
            for (auto& v:e.values) if (!(in>>v) || !std::isfinite(v))
                throw std::runtime_error("Invalid trial coordinate");
        }
        if (in>>magic) {
            LightGrid grid;
            unsigned outside{};
            if (magic!="Exposure1" || !(in>>grid.width>>grid.height>>grid.cellSize>>grid.originX>>
                grid.originY>>outside) || outside>255 || grid.width<1 || grid.height<1 ||
                std::uint64_t(grid.width)*grid.height>16777216)
                throw std::runtime_error("Invalid trial exposure");
            grid.outside=std::uint8_t(outside);
            grid.pitch=grid.width;
            std::vector<std::uint8_t> pixels(std::size_t(grid.width)*grid.height);
            for (auto& pixel:pixels) {
                unsigned v{};
                if (!(in>>v) || v>255) throw std::runtime_error("Invalid exposure gain");
                pixel=std::uint8_t(v);
            }
            run.exposure.publish(grid,pixels.data(),std::array<LightEmitter,0>{});
            if (in>>magic) throw std::runtime_error("Trailing trial data");
        }
        return run;
    }
};
}

namespace vortex::world {
// Process-local session, owned by a game on its main thread. A borrowed
// directory exists only during this run. A capture request limits tests to a
// single rendered frame. Hosts may pause with a marker and stop while paused.
class TrialSession {
public:
    explicit TrialSession(std::filesystem::path root)
        : directory(std::move(root)),input(Trial::read(directory/"input")),
          capture(std::filesystem::exists(directory/"capture")) {}
    const std::filesystem::path directory;
    const Trial input;
    const bool capture;
    void report(const std::string& text) const {
        std::ofstream(directory/"status")<<text<<'\n';
    }
    bool stopped() const { return std::filesystem::exists(directory/"stop"); }
    bool paused() const { return std::filesystem::exists(directory/"pause"); }
    template<class Idle>
    bool running(Idle idle) const {
        while (!stopped()) {
            if (!paused()) return true;
            idle();
        }
        return false;
    }
    void presented() const {
        // Optional capture diagnostic. Publish the decoded request before Ready.
        if (capture && std::filesystem::exists(directory/"receipt")) input.write(directory/"received");
        report("Ready level="+std::to_string(input.ordinal)+" changes="+std::to_string(input.changes.size()));
    }
};
}
