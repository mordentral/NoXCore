# SDL 3.4.16's GPU renderer makes a GPU buffer for every texture update and lets go of it again: on D3D12
# a kernel allocation each way, a sixth of the CPU's time where a texture is updated every frame (the
# dynamic shadows' rows). This keeps one: a frame's updates go into it one after the other, the next
# frame's into another of its copies while the GPU may still read this one's. An update that no longer
# fits this frame, as while a map's images load, has a buffer of its own as before, so what's kept stays
# small. Rows are laid out as D3D12 copies them, whose backend put them through one more buffer otherwise
# on GPUs that need that.
# Run as part of the FetchContent PATCH_COMMAND, in the SDL source directory.
set(file "src/render/gpu/SDL_render_gpu.c")
file(READ "${file}" text)
string(FIND "${text}" "UPLOAD_BUFFER_SIZE" done)
if(done EQUAL -1)
    macro(nox_replace before after)
        string(FIND "${text}" "${before}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "sdl3_gpu_texture_uploads: the code it patches isn't in ${file} (a new SDL?)")
        endif()
        string(REPLACE "${before}" "${after}" text "${text}")
    endmacro()
    nox_replace([==[typedef struct GPU_RenderData
{
    bool external_device;
    SDL_GPUDevice *device;
]==] [==[#define UPLOAD_BUFFER_SIZE (2u << 20) // nox: the texture updates' kept buffer
#define UPLOAD_ROW_ALIGNMENT 256u     // (D3D12_TEXTURE_DATA_PITCH_ALIGNMENT)
#define UPLOAD_ALIGNMENT 512u         // (D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT)

typedef struct GPU_RenderData
{
    bool external_device;
    SDL_GPUDevice *device;
    SDL_GPUTransferBuffer *upload_buf; // nox: the texture updates' kept buffer
    Uint32 upload_used;                // how much of it this frame's have taken
]==])
    nox_replace([==[    SDL_GPUTransferBufferCreateInfo tbci;
    SDL_zero(tbci);
    tbci.size = (Uint32)data_size;
    tbci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;

    SDL_GPUTransferBuffer *tbuf = SDL_CreateGPUTransferBuffer(renderdata->device, &tbci);
    if (tbuf == NULL) {
        return false;
    }

    Uint8 *output = SDL_MapGPUTransferBuffer(renderdata->device, tbuf, false);
    if (!output) {
        return false;
    }
    if ((size_t)pitch == row_size) {
]==] [==[    SDL_GPUTransferBufferCreateInfo tbci;
    SDL_zero(tbci);
    tbci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;

    // nox: into the kept buffer when it has the room
    const size_t kept_row = (row_size + UPLOAD_ROW_ALIGNMENT - 1) & ~(size_t)(UPLOAD_ROW_ALIGNMENT - 1);
    if (data_size > 0 && kept_row % bpp == 0 && kept_row <= UPLOAD_BUFFER_SIZE && (size_t)h <= UPLOAD_BUFFER_SIZE / kept_row &&
        kept_row * h <= UPLOAD_BUFFER_SIZE - renderdata->upload_used) {
        if (!renderdata->upload_buf) {
            tbci.size = UPLOAD_BUFFER_SIZE;
            renderdata->upload_buf = SDL_CreateGPUTransferBuffer(renderdata->device, &tbci);
        }
        Uint8 *kept = renderdata->upload_buf ? SDL_MapGPUTransferBuffer(renderdata->device, renderdata->upload_buf, renderdata->upload_used == 0) : NULL;
        if (kept) {
            kept += renderdata->upload_used;
            if ((size_t)pitch == kept_row) {
                SDL_memcpy(kept, pixels, kept_row * (h - 1) + row_size); // (the rows' padding too, but the last one's)
            } else {
                for (int i = 0; i < h; ++i) {
                    SDL_memcpy(kept + i * kept_row, (const Uint8 *)pixels + i * (size_t)pitch, row_size);
                }
            }
            SDL_UnmapGPUTransferBuffer(renderdata->device, renderdata->upload_buf);

            SDL_GPUTextureTransferInfo kept_src;
            SDL_zero(kept_src);
            kept_src.transfer_buffer = renderdata->upload_buf;
            kept_src.offset = renderdata->upload_used;
            kept_src.rows_per_layer = h;
            kept_src.pixels_per_row = (Uint32)(kept_row / bpp);

            SDL_GPUTextureRegion kept_dst;
            SDL_zero(kept_dst);
            kept_dst.texture = texture;
            kept_dst.x = x;
            kept_dst.y = y;
            kept_dst.w = w;
            kept_dst.h = h;
            kept_dst.d = 1;

            SDL_UploadToGPUTexture(cpass, &kept_src, &kept_dst, false);
            renderdata->upload_used = (renderdata->upload_used + (Uint32)(kept_row * h) + UPLOAD_ALIGNMENT - 1) & ~(UPLOAD_ALIGNMENT - 1);
            return true;
        }
    }

    tbci.size = (Uint32)data_size;
    SDL_GPUTransferBuffer *tbuf = SDL_CreateGPUTransferBuffer(renderdata->device, &tbci);
    if (tbuf == NULL) {
        return false;
    }

    Uint8 *output = SDL_MapGPUTransferBuffer(renderdata->device, tbuf, false);
    if (!output) {
        return false;
    }
    if ((size_t)pitch == row_size) {
]==])
    nox_replace([==[    data->state.command_buffer = SDL_AcquireGPUCommandBuffer(data->device);

    return true;
}

static void GPU_DestroyTexture(]==] [==[    data->state.command_buffer = SDL_AcquireGPUCommandBuffer(data->device);
    data->upload_used = 0; // nox: the next frame's updates start over, in another copy

    return true;
}

static void GPU_DestroyTexture(]==])
    nox_replace([==[    data->state.command_buffer = SDL_AcquireGPUCommandBuffer(data->device);

    void *mapped_tbuf =]==] [==[    data->state.command_buffer = SDL_AcquireGPUCommandBuffer(data->device);
    data->upload_used = 0; // nox: (as after a present)

    void *mapped_tbuf =]==])
    nox_replace([==[    ReleaseVertexBuffer(data);
    GPU_DestroyPipelineCache(&data->pipeline_cache);
]==] [==[    ReleaseVertexBuffer(data);
    if (data->upload_buf) {
        SDL_ReleaseGPUTransferBuffer(data->device, data->upload_buf);
    }
    GPU_DestroyPipelineCache(&data->pipeline_cache);
]==])
    file(WRITE "${file}" "${text}")
endif()
