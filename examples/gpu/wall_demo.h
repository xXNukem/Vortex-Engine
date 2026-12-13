#pragma once

#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_video.h>

#ifdef __APPLE__
inline constexpr auto demoShaderFormats = SDL_GPU_SHADERFORMAT_MSL;
#else
inline constexpr auto demoShaderFormats = SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_SPIRV;
#endif

// Each scene exercises the preceding passes as well.
enum class DemoScene { triangle, walls, planes, sprites, materials, effects, fisheye };
enum class DemoAction { show, verify, benchmark, heavy, profile };

struct DemoMode {
    DemoScene scene = DemoScene::triangle;
    DemoAction action = DemoAction::show;

    constexpr bool verify() const { return action != DemoAction::show; }
    constexpr bool benchmark() const {
        return action == DemoAction::benchmark || action == DemoAction::heavy || action == DemoAction::profile;
    }
};

bool runWalls(SDL_Window*, const char* driver, DemoMode);
