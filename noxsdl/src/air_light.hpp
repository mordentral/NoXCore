// The light in the air under nox.weather's fog, snow and rain (weather.hpp; GPU renderer). Not in the game.
//
// Air with something in it scatters the light that goes through it. The frame's light over the view
// (LightMap: the ambient light and every light, less what the walls and things in its way stop) is drawn
// small and blurred, which is how it looks from inside the haze, and that:
//
//   - lights the haze itself (the haze shader), screened over the scene: a glow round every light, and a
//     shaft of dark behind what stands in one's way. Not over what the player can't see (the sight's mask);
//   - lights the flakes, drops and dust by what's near them (WeatherFx::draw).
#pragma once

#include "camera.hpp"
#include "lighting.hpp"

#include <SDL3/SDL.h>

#include <array>

namespace noxsdl {

class SightMap;

class AirLight {
public:
    /// What hangs in the air (WeatherFx::haze).
    struct Haze {
        float thick = 0;                           ///< 0-1
        float ambient = 0;                         ///< how much it shows of the ambient light
        float lights = 0;                          ///< and of the lights
        float patchy = 0;                          ///< 0: even, 1: in banks and wisps
        std::array<float, 3> color{1, 1, 1};
        float driftX = 0, driftY = 0;              ///< how far it has gone, world units
    };

    /// `haze` and `blur` are GpuShaders::haze() / blur(), `white` a white pixel.
    AirLight(SDL_GPURenderState* haze, SDL_GPURenderState* blur, SDL_Texture* white) : haze_(haze), blur_(blur), white_(white) {}
    ~AirLight();
    AirLight(const AirLight&) = delete;
    AirLight& operator=(const AirLight&) = delete;

    /// A new frame, with its line of sight (null: everything's seen).
    void begin(const SightMap* sight);
    /// The softened light over the view, once LightMap::drawPerPixel has drawn the frame's; null: there's
    /// none (the game's light grid, no lighting, or no memory for it).
    SDL_Texture* soften(SDL_Renderer* renderer, const Camera& camera, LightMap& light);
    /// The haze over the scene, lit by `softened` (null: by `ambient` alone).
    void draw(SDL_Renderer* renderer, const Camera& camera, const Haze& haze, SDL_Texture* softened, Rgb ambient);

    /// The sight's mask this frame; null: everything's seen.
    SDL_Texture* seen() const { return seen_; }
    /// The sight's mask, faded out over the last units before its edge, so no haze ends in a line there: worked out once a
    /// frame. Null: everything's seen.
    SDL_Texture* fadedMask(SDL_Renderer* renderer, const Camera& camera);

private:
    void pass(SDL_Renderer* renderer, SDL_Texture* from, SDL_Texture* to, float dx, float dy);

    SDL_GPURenderState* haze_;
    SDL_GPURenderState* blur_;
    SDL_Texture* white_;
    SDL_Texture* a_ = nullptr; ///< the blur's two targets, a quarter of the view's size
    SDL_Texture* b_ = nullptr;
    SDL_Texture* maskA_ = nullptr; ///< fadedMask's, likewise
    SDL_Texture* maskB_ = nullptr;
    SDL_Texture* over_ = nullptr; ///< the haze as it's screened over the scene, half the view's size
    SDL_Texture* seen_ = nullptr;  ///< the sight's mask this frame
    SDL_Texture* faded_ = nullptr; ///< and that faded, once it's asked for
};

} // namespace noxsdl
