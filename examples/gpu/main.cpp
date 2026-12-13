#include "triangle_shader.h"
#include "wall_demo.h"

#include <vortex/gpu/device.h>
#include <vortex/gpu/render_pass.h>
#include <vortex/gpu/texture_upload.h>
#include <SDL3/SDL.h>

#include <cinttypes>
#include <cstdio>
#include <exception>
#include <string_view>

namespace {
constexpr DemoMode parseMode(std::string_view flag) {
    if (flag == "--verify") return {DemoScene::triangle, DemoAction::verify};
    if (flag == "--bench-effects") return {DemoScene::effects, DemoAction::benchmark};
    if (flag == "--bench-effects-heavy") return {DemoScene::effects, DemoAction::heavy};
    if (flag == "--profile-effects") return {DemoScene::effects, DemoAction::profile};

    constexpr std::string_view prefix = "--verify-";
    const bool verify = flag.substr(0, prefix.size()) == prefix;
    if (verify) flag.remove_prefix(prefix.size());
    else if (flag.substr(0, 2) == "--") flag.remove_prefix(2);
    else return {};

    const auto action = verify ? DemoAction::verify : DemoAction::show;
    if (flag == "walls") return {DemoScene::walls, action};
    if (flag == "planes") return {DemoScene::planes, action};
    if (flag == "sprites") return {DemoScene::sprites, action};
    if (flag == "materials") return {DemoScene::materials, action};
    if (flag == "effects") return {DemoScene::effects, action};
    if (flag == "fisheye") return {DemoScene::fisheye, action};
    return {}; // Unrecognized first arguments are driver names.
}

struct Scene {
    SDL_GPUDevice* gpu;
    bool good=true;
    SDL_GPUTexture* texture{};
    SDL_GPUSampler* sampler{};
    SDL_GPUGraphicsPipeline* pipeline{};

    ~Scene() {
        if (pipeline) SDL_ReleaseGPUGraphicsPipeline(gpu, pipeline);
        if (sampler) SDL_ReleaseGPUSampler(gpu, sampler);
        if (texture) SDL_ReleaseGPUTexture(gpu, texture);
    }

    SDL_GPUShader* shader(bool fragment) {
        SDL_GPUShaderCreateInfo info{};
        const char* stage = fragment ? "fs" : "vs";
        auto use=[&](const auto& code) { info.code=code; info.code_size=sizeof(code)-1; };
#ifdef __APPLE__
        info.format=SDL_GPU_SHADERFORMAT_MSL;
        use(triangle_metal);
#else
        if(SDL_GetGPUShaderFormats(gpu) & SDL_GPU_SHADERFORMAT_DXIL) {
            info.format=SDL_GPU_SHADERFORMAT_DXIL;
            if(fragment) use(triangle_fs_dxil); else use(triangle_vs_dxil);
        } else {
            info.format=SDL_GPU_SHADERFORMAT_SPIRV;
            if(fragment) use(triangle_fs_spv); else use(triangle_vs_spv);
        }
#endif
        info.entrypoint = stage;
        info.stage = fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
        info.num_samplers = fragment ? 1 : 0;
        return SDL_CreateGPUShader(gpu,&info);
    }

    bool initialize(SDL_Window* window) {
        SDL_GPUTextureCreateInfo ti{};
        ti.type = SDL_GPU_TEXTURETYPE_2D;
        ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        ti.width = ti.height = 2;
        ti.layer_count_or_depth = ti.num_levels = 1;
        if (!SDL_GPUTextureSupportsFormat(gpu, ti.format, ti.type, ti.usage))
            return SDL_SetError("RGBA8 sampled textures unavailable");
        texture = SDL_CreateGPUTexture(gpu, &ti);
        if (!texture) return false;
        SDL_GPUSamplerCreateInfo si{};
        sampler = SDL_CreateGPUSampler(gpu, &si);
        if (!sampler) return false;
        auto* vertex = shader(false);
        if (!vertex) return false;
        auto* fragment = shader(true);
        if (fragment) {
            SDL_GPUColorTargetDescription color{};
            color.format = SDL_GetGPUSwapchainTextureFormat(gpu, window);
            SDL_GPUGraphicsPipelineCreateInfo pi{};
            pi.vertex_shader = vertex;
            pi.fragment_shader = fragment;
            pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            pi.target_info.color_target_descriptions = &color;
            pi.target_info.num_color_targets = 1;
            pipeline = SDL_CreateGPUGraphicsPipeline(gpu, &pi);
            SDL_ReleaseGPUShader(gpu, fragment);
        }
        SDL_ReleaseGPUShader(gpu, vertex);
        if (!pipeline) return false;

        constexpr Uint8 pixels[] = {255,80,40,255, 255,210,40,255, 30,180,255,255, 40,230,110,255};
        return vortex::gpu::uploadRgba(gpu,texture,pixels,2,2);
    }

    static void draw(void* context, SDL_GPUCommandBuffer* commands, SDL_GPUTexture* drawable,
                     Uint32, Uint32) noexcept {
        auto& scene = *static_cast<Scene*>(context);
        SDL_GPUColorTargetInfo target{};
        target.texture = drawable;
        target.load_op = SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        target.clear_color = {0.02f,0.03f,0.05f,1};
        scene.good=vortex::gpu::recordRenderPass(commands,target,nullptr,[&](SDL_GPURenderPass* pass) {
            SDL_BindGPUGraphicsPipeline(pass, scene.pipeline);
            SDL_GPUTextureSamplerBinding binding{scene.texture, scene.sampler};
            SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
            SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        });
    }
};

bool run(SDL_Window* window, const char* driver, bool verify) {
    vortex::gpu::Device device;
    if (!device.open(window, demoShaderFormats, driver, verify)) return false;
    Scene scene{device.handle()};
    if (!scene.initialize(window)) return false;
    std::printf("GPU driver %s\n", SDL_GetGPUDeviceDriver(device.handle()));
    constexpr int sizes[][2] = {{1920,1080},{2560,1440},{3840,2160}};
    int index = 0;
    Uint64 deadline = SDL_GetTicks() + 5000;
    while (true) {
        SDL_Event event;
        while (SDL_PollEvent(&event))
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                return !verify || SDL_SetError("Window closed during verification");
        Uint32 w{}, h{};
        if (!device.present(Scene::draw, &scene, w, h) || !scene.good) return false;
        if (!verify) continue;
        if (w == Uint32(sizes[index][0]) && h == Uint32(sizes[index][1])) {
            std::printf("Submitted %" PRIu32 "x%" PRIu32 "\n", w, h);
            if (++index == 3) return SDL_WaitForGPUIdle(device.handle());
            if (!SDL_SetWindowSize(window,sizes[index][0],sizes[index][1])) return false;
            deadline = SDL_GetTicks() + 5000;
        } else if (SDL_GetTicks() > deadline) {
            return SDL_SetError("Swapchain remained at %" PRIu32 "x%" PRIu32, w, h);
        }
    }
}
}
int main(int argc, char** argv) {
    const auto mode = parseMode(argc > 1 ? argv[1] : "");
    const bool walls = mode.scene != DemoScene::triangle;
    const bool verify = mode.verify();
    const int driverIndex = walls || verify ? 2 : 1;
    const char* driver = argc > driverIndex ? argv[driverIndex] : nullptr;
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr,"%s\n",SDL_GetError());
        return 1;
    }
    auto* window = SDL_CreateWindow("Vortex GPU",verify ? 1920 : 960,verify ? 1080 : 540,
        SDL_WINDOW_RESIZABLE | (verify ? SDL_WINDOW_BORDERLESS : 0));
    bool ok = false;
    try {
        if (window) ok = walls ? runWalls(window, driver, mode) : run(window, driver, verify);
    } catch (const std::exception& e) {
        SDL_SetError("%s", e.what());
    }
    if (!ok) std::fprintf(stderr,"%s\n",SDL_GetError());
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    return ok ? 0 : 1;
}
