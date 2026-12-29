// The compiled shaders embedded in noxsdl (noxsdl/CMakeLists.txt builds them from shaders/*.hlsl):
// DXIL (Direct3D 12) when the build had dxc, SPIR-V (Vulkan: SDL's GPU API on Linux) when it had
// glslang. Each shader is the same HLSL in either format; the device says which one it takes.
#pragma once

#include <SDL3/SDL.h>

#include <cstddef>

namespace noxsdl {

/// Every embedded shader: the fragment shaders by name, view3d_*_vert the 3D view's vertex shaders.
#define NOXSDL_SHADER_LIST(X)                                                                              \
    X(material) X(material_split) X(fx_disc) X(fx_rect) X(fx_glow) X(fx_glowline) X(fx_puff) X(fx_barrier) X(fx_ripple) X(fx_water) \
    X(bloom_blur) X(bloom_bright) X(fx_light) X(fx_light_shadow) X(gamma) X(pending) X(weather) X(haze) X(contact) X(relief) X(relief_who) X(relief_edge) X(light_way) X(shine) X(bounce) X(mist) X(sun) X(view3d_scene) X(view3d_material) X(view3d_particle) X(view3d_sight) X(view3d_model) X(view3d_lava) X(view3d_fire) X(view3d_sky) X(view3d_mist) X(view3d_fog) X(view3d_spell) X(view3d_weather) \
    X(view3d_scene_vert) X(view3d_model_vert) X(view3d_fire_vert) X(view3d_sky_vert) X(view3d_mist_vert) X(view3d_spell_vert) X(view3d_weather_vert) \
    X(view3d_scene_shadowed) X(view3d_material_shadowed) X(view3d_model_shadowed) X(view3d_shadow_solid) X(view3d_shadow_cut) \
    X(view3d_scene_shadowed_vert) X(view3d_shadow_model_vert) X(view3d_shadow_flat_vert) \
    X(view3d_way) X(view3d_far) X(view3d_far_shadowed) X(view3d_water) X(view3d_water_shadowed) X(view3d_water_bed) X(view3d_water_bed_shadowed) X(view3d_far_vert) X(view3d_figure) X(view3d_figure_shadowed) X(view3d_figure_flat) X(view3d_figure_vert) X(view3d_figure_flat_vert) X(view3d_shadow_figure_vert)

enum class ShaderId {
#define NOXSDL_SHADER_ENUM(name) name,
    NOXSDL_SHADER_LIST(NOXSDL_SHADER_ENUM)
#undef NOXSDL_SHADER_ENUM
};

struct ShaderCode {
    const unsigned char* code = nullptr;
    std::size_t size = 0;
    /// Its entry point: "main" for ours; a format whose compiler names it otherwise (one a build
    /// adds of its own) says so here, and every caller passes it on.
    const char* entrypoint = "main";
};

/// The format of ours that `device` takes: DXIL when it takes DXIL and the build has it, else
/// SPIR-V likewise; SDL_GPU_SHADERFORMAT_INVALID for neither (the callers then draw without them).
SDL_GPUShaderFormat embeddedShaderFormat(SDL_GPUDevice* device);

/// `id` in `format` (one embeddedShaderFormat returned); empty if the build hasn't it.
ShaderCode embeddedShader(ShaderId id, SDL_GPUShaderFormat format);

} // namespace noxsdl
