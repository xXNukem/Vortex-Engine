#pragma once

#include <SDL3/SDL_gpu.h>
#include <cstddef>

namespace vortex::gpu::detail {

// The embed step adds a trailing zero even to binary programs. Keep the array
// extent until here so embedded zeros and different stage sizes are preserved.
struct ShaderBytes {
    template <std::size_t N>
    constexpr ShaderBytes(const Uint8 (&bytes)[N]) : data(bytes), size(N - 1) {}

    const Uint8* data;
    std::size_t size;
};

#ifdef __APPLE__
inline SDL_GPUShader* createShader(SDL_GPUDevice* device, bool fragment, SDL_GPUShaderCreateInfo info,
                                   ShaderBytes code) {
    info.format = SDL_GPU_SHADERFORMAT_MSL;
#else
inline SDL_GPUShader* createShader(SDL_GPUDevice* device, bool fragment, SDL_GPUShaderCreateInfo info,
                                   ShaderBytes vertexDxil, ShaderBytes fragmentDxil,
                                   ShaderBytes vertexSpirv, ShaderBytes fragmentSpirv) {
    const bool dxil = (SDL_GetGPUShaderFormats(device) & SDL_GPU_SHADERFORMAT_DXIL) != 0;
    info.format = dxil ? SDL_GPU_SHADERFORMAT_DXIL : SDL_GPU_SHADERFORMAT_SPIRV;
    const auto code = dxil ? (fragment ? fragmentDxil : vertexDxil)
                           : (fragment ? fragmentSpirv : vertexSpirv);
#endif
    info.entrypoint = fragment ? "fs" : "vs";
    info.stage = fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
    info.code = code.data;
    info.code_size = code.size;
    return SDL_CreateGPUShader(device, &info);
}

inline SDL_GPUGraphicsPipelineTargetInfo colorTarget(const SDL_GPUColorTargetDescription* color,
                                                      bool withDepth) {
    SDL_GPUGraphicsPipelineTargetInfo target{};
    target.color_target_descriptions = color;
    target.num_color_targets = 1;
    target.has_depth_stencil_target = withDepth;
    target.depth_stencil_format = withDepth ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT : SDL_GPU_TEXTUREFORMAT_INVALID;
    return target;
}

// Overlay and postprocessing render a full-screen triangle without depth.
inline SDL_GPUGraphicsPipeline* createFullscreenPipeline(SDL_GPUDevice* device, SDL_GPUTextureFormat format,
                                                        SDL_GPUShader* (*shader)(SDL_GPUDevice*, bool)) {
    auto* vertex = shader(device, false);
    if (!vertex) return nullptr;
    auto* fragment = shader(device, true);
    SDL_GPUGraphicsPipeline* pipeline = nullptr;
    if (fragment) {
        SDL_GPUColorTargetDescription color{};
        color.format = format;
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader = vertex;
        info.fragment_shader = fragment;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.target_info = colorTarget(&color, false);
        pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
        SDL_ReleaseGPUShader(device, fragment);
    }
    SDL_ReleaseGPUShader(device, vertex);
    return pipeline;
}
}
