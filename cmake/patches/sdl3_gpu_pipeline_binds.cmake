# SDL 3.4.16's GPU renderer binds the graphics pipeline anew for every draw, and binding one has the
# D3D12 backend set all of the state again and copy the draw's descriptors, changed or not: of a frame's
# some five hundred draws, nine in ten have the pipeline of the draw before. This leaves a pipeline bound
# that's bound already in the same render pass, and doesn't look it up again for the same parameters.
# Run as part of the FetchContent PATCH_COMMAND, in the SDL source directory.
set(file "src/render/gpu/SDL_render_gpu.c")
file(READ "${file}" text)
string(FIND "${text}" "bound_pipeline" done)
if(done EQUAL -1)
    macro(nox_replace before after)
        string(FIND "${text}" "${before}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "sdl3_gpu_pipeline_binds: the code it patches isn't in ${file} (a new SDL?)")
        endif()
        string(REPLACE "${before}" "${after}" text "${text}")
    endmacro()
    nox_replace([==[        bool scissor_enabled;
        bool scissor_was_enabled;
    } state;
]==] [==[        bool scissor_enabled;
        bool scissor_was_enabled;
        SDL_GPUGraphicsPipeline *bound_pipeline; // nox: the render pass's, NULL for none yet
        GPU_PipelineParameters bound_params;     // (what it was looked up by)
    } state;
]==])
    nox_replace([==[    data->state.color_attachment.load_op = SDL_GPU_LOADOP_LOAD;
    data->state.scissor_was_enabled = false;
]==] [==[    data->state.color_attachment.load_op = SDL_GPU_LOADOP_LOAD;
    data->state.scissor_was_enabled = false;
    data->state.bound_pipeline = NULL;
]==])
    nox_replace([==[    SDL_GPUGraphicsPipeline *pipe = GPU_GetPipeline(&data->pipeline_cache, &data->shaders, data->device, &pipe_params);
    if (!pipe) {
        return;
    }

    SDL_BindGPUGraphicsPipeline(pass, pipe);
]==] [==[    // (Parameters are compared as the pipeline cache compares them.)
    if (!data->state.bound_pipeline || SDL_memcmp(&pipe_params, &data->state.bound_params, sizeof(pipe_params)) != 0) {
        SDL_GPUGraphicsPipeline *pipe = GPU_GetPipeline(&data->pipeline_cache, &data->shaders, data->device, &pipe_params);
        if (!pipe) {
            return;
        }

        SDL_BindGPUGraphicsPipeline(pass, pipe);
        data->state.bound_pipeline = pipe;
        SDL_copyp(&data->state.bound_params, &pipe_params);
    }
]==])
    file(WRITE "${file}" "${text}")
endif()
