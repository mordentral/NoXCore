# SDL 3.4.16's D3D12 backend moves on to fresh GPU descriptor heaps in the middle of a draw's binding
# when one is full. What was bound before from the old heaps (a storage buffer kept over many draws, say)
# isn't bound again then, and the GPU reads through a table that's no longer there: the device is lost.
# Many samplers a draw get there, the 3D view's figures in a crowd with their shadows. This looks before a
# draw's binding whether all it could bind still fits, and binds everything again after a switch.
# Run as part of the FetchContent PATCH_COMMAND, in the SDL source directory.
set(file "src/gpu/d3d12/SDL_gpu_d3d12.c")
file(READ "${file}" text)
string(FIND "${text}" "nox: a draw's descriptors" done)
if(done EQUAL -1)
    set(before [==[    if (commandBuffer->gpuDescriptorHeaps[0] == NULL) {
        D3D12_INTERNAL_SetGPUDescriptorHeaps(commandBuffer);
    }

    D3D12_CPU_DESCRIPTOR_HANDLE cpuHandles[MAX_TEXTURE_SAMPLERS_PER_STAGE];
    D3D12_GPU_DESCRIPTOR_HANDLE gpuDescriptorHandle;
    D3D12_VERTEX_BUFFER_VIEW]==])
    string(FIND "${text}" "${before}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "sdl3_d3d12_heap_switch: the code it patches isn't in ${file} (a new SDL?)")
    endif()
    set(after [==[    if (commandBuffer->gpuDescriptorHeaps[0] == NULL) {
        D3D12_INTERNAL_SetGPUDescriptorHeaps(commandBuffer);
    } else if (
        /* nox: a draw's descriptors all fit, or all go into fresh heaps */
        commandBuffer->gpuDescriptorHeaps[0]->currentDescriptorIndex + 2 * (MAX_TEXTURE_SAMPLERS_PER_STAGE + MAX_STORAGE_TEXTURES_PER_STAGE + MAX_STORAGE_BUFFERS_PER_STAGE) > commandBuffer->gpuDescriptorHeaps[0]->maxDescriptors ||
        commandBuffer->gpuDescriptorHeaps[1]->currentDescriptorIndex + 2 * MAX_TEXTURE_SAMPLERS_PER_STAGE > commandBuffer->gpuDescriptorHeaps[1]->maxDescriptors) {
        D3D12_INTERNAL_SetGPUDescriptorHeaps(commandBuffer);
        commandBuffer->needVertexSamplerBind = true;
        commandBuffer->needVertexStorageTextureBind = true;
        commandBuffer->needVertexStorageBufferBind = true;
        commandBuffer->needFragmentSamplerBind = true;
        commandBuffer->needFragmentStorageTextureBind = true;
        commandBuffer->needFragmentStorageBufferBind = true;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE cpuHandles[MAX_TEXTURE_SAMPLERS_PER_STAGE];
    D3D12_GPU_DESCRIPTOR_HANDLE gpuDescriptorHandle;
    D3D12_VERTEX_BUFFER_VIEW]==])
    string(REPLACE "${before}" "${after}" text "${text}")
    file(WRITE "${file}" "${text}")
endif()
