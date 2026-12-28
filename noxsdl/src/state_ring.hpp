// Render states alike but for the numbers they're given, for draws that each bring their own (a
// sprite's colours): each takes the next one. SDL draws all it has queued before it changes the
// numbers of a state that's in the queue: with one state, every such draw would end the render pass
// and start another.
#pragma once

#include <SDL3/SDL.h>

#include <array>
#include <cstddef>
#include <memory>

namespace noxsdl {

class StateRing {
public:
    /// Null (SDL_GetError says why) if they can't all be made.
    static std::unique_ptr<StateRing> create(SDL_Renderer* renderer, const SDL_GPURenderStateCreateInfo& info)
    {
        std::unique_ptr<StateRing> out(new StateRing);
        for (SDL_GPURenderState*& state : out->states_) {
            state = SDL_CreateGPURenderState(renderer, &info);
            if (!state) {
                return nullptr;
            }
        }
        return out;
    }
    ~StateRing()
    {
        for (SDL_GPURenderState* state : states_) {
            if (state) {
                SDL_DestroyGPURenderState(state);
            }
        }
    }
    StateRing(const StateRing&) = delete;
    StateRing& operator=(const StateRing&) = delete;

    SDL_GPURenderState* next()
    {
        at_ = (at_ + 1) % states_.size();
        return states_[at_];
    }

private:
    StateRing() = default;
    std::array<SDL_GPURenderState*, 16> states_{};
    std::size_t at_ = 0;
};

} // namespace noxsdl
