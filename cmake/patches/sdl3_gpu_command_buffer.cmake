# SDL 3.4.16's GPU renderer keeps the command buffer its draws go into to itself. A pass of our own on the
# same device (noxsdl's 3D view) needs what's been drawn so far submitted before it, and the only stock way
# to that is to read a pixel back, which waits until the GPU has done all of it: the CPU and the GPU never
# work at the same time then. This has the renderer say where it keeps the buffer (a property,
# "nox.renderer.gpu.command_buffer", an SDL_GPUCommandBuffer **), so it can be submitted and the next one
# put there, with nothing made and nothing waited for.
# Run as part of the FetchContent PATCH_COMMAND, in the SDL source directory.
set(file "src/render/gpu/SDL_render_gpu.c")
file(READ "${file}" text)
string(FIND "${text}" "nox.renderer.gpu.command_buffer" done)
if(done EQUAL -1)
    set(before [==[    SDL_SetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, data->device);
]==])
    string(FIND "${text}" "${before}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "sdl3_gpu_command_buffer: the code it patches isn't in ${file} (a new SDL?)")
    endif()
    string(REPLACE "${before}" "${before}    SDL_SetPointerProperty(SDL_GetRendererProperties(renderer), \"nox.renderer.gpu.command_buffer\", &data->state.command_buffer);
" text "${text}")
    file(WRITE "${file}" "${text}")
endif()
