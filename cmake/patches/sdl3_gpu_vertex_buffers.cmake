# SDL 3.4.16's GPU renderer has one vertex buffer, made anew whenever a batch needs more room than
# any before it. That lets go of every copy of it the frames in flight cycle through, so each batch
# of the next frames (one per render target switch) makes a buffer of the new size: with some fifty
# batches a frame, three frames of 50-270 ms the first time a fuller scene comes into view. This
# keeps a buffer per power of two instead: a batch takes the smallest it fits in, and a big batch
# leaves the small ones alone (which stay small too).
# Run as part of the FetchContent PATCH_COMMAND, in the SDL source directory.
set(file "src/render/gpu/SDL_render_gpu.c")
file(READ "${file}" text)
string(FIND "${text}" "vertex_sizes" done)
if(done EQUAL -1)
    macro(nox_replace before after)
        string(FIND "${text}" "${before}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "sdl3_gpu_vertex_buffers: the code it patches isn't in ${file} (a new SDL?)")
        endif()
        string(REPLACE "${before}" "${after}" text "${text}")
    endmacro()
    nox_replace([==[        Uint32 buffer_size;
    } vertices;
]==] [==[        Uint32 buffer_size;
    } vertices, vertex_sizes[16]; // the batch's own, and one per size: 64 KB, 128 KB, 256 KB...
]==])
    nox_replace([==[    if (data->vertices.buffer) {
        SDL_ReleaseGPUBuffer(data->device, data->vertices.buffer);
    }

    if (data->vertices.transfer_buf) {
        SDL_ReleaseGPUTransferBuffer(data->device, data->vertices.transfer_buf);
    }

    data->vertices.buffer_size = 0;
]==] [==[    for (int i = 0; i < (int)SDL_arraysize(data->vertex_sizes); i += 1) {
        if (data->vertex_sizes[i].buffer) {
            SDL_ReleaseGPUBuffer(data->device, data->vertex_sizes[i].buffer);
        }

        if (data->vertex_sizes[i].transfer_buf) {
            SDL_ReleaseGPUTransferBuffer(data->device, data->vertex_sizes[i].transfer_buf);
        }
    }

    SDL_zeroa(data->vertex_sizes);
    SDL_zero(data->vertices);
]==])
    nox_replace([==[    if (vertsize > data->vertices.buffer_size) {
        ReleaseVertexBuffer(data);
        if (!InitVertexBuffer(data, (Uint32)vertsize)) {
            return false;
        }
    }
]==] [==[    int size_class = 0;
    while (((size_t)1 << (16 + size_class)) < vertsize) {
        size_class += 1;
        if (size_class == (int)SDL_arraysize(data->vertex_sizes)) {
            return SDL_SetError("Too many vertices in one batch");
        }
    }

    data->vertices = data->vertex_sizes[size_class];
    if (!data->vertices.buffer_size) {
        const bool made = InitVertexBuffer(data, (Uint32)1 << (16 + size_class));
        data->vertex_sizes[size_class] = data->vertices; // (what was made of it is let go with the rest)
        if (!made) {
            return false;
        }
    }
]==])
    nox_replace([==[    // FIXME: What's a good initial size?
    if (!InitVertexBuffer(data, 1 << 16)) {
        return false;
    }

]==] "")
    file(WRITE "${file}" "${text}")
endif()
