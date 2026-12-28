# SDL 3.4.16 makes a whole Direct3D 12 device to ask it two questions, lets go of it and of Direct3D's libraries (and
# the graphics driver's with them), then loads and makes it all again for the renderer. This keeps the first till the
# second is made: Direct3D has one device an adapter in a process, so the second is the first again, there at once.
# Not with the debug layer or a Direct3D of the program's own, which have to be there before any device.
# Run as part of the FetchContent PATCH_COMMAND, in the SDL source directory.
set(file "src/gpu/d3d12/SDL_gpu_d3d12.c")
file(READ "${file}" text)
string(FIND "${text}" "D3D12_KeepPrepared" done)
if(done EQUAL -1)
    macro(nox_replace before after)
        string(FIND "${text}" "${before}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "sdl3_d3d12_one_device: the code it patches isn't in ${file} (a new SDL?)")
        endif()
        string(REPLACE "${before}" "${after}" text "${text}")
    endmacro()
    nox_replace([==[static bool D3D12_PrepareDriver(SDL_VideoDevice *_this, SDL_PropertiesID props)
{
]==] [==[#if !(defined(SDL_PLATFORM_XBOXONE) || defined(SDL_PLATFORM_XBOXSERIES))
// nox: the device D3D12_PrepareDriver made and its libraries, kept till D3D12_CreateDevice is through
typedef struct D3D12Prepared
{
    ID3D12Device *device;
    SDL_SharedObject *d3d12Dll;
    SDL_SharedObject *dxgiDll;
} D3D12Prepared;
static void *D3D12_prepared;

// Keeps this one (NULL: none), and lets go of the one before.
static void D3D12_KeepPrepared(D3D12Prepared *prepared)
{
    D3D12Prepared *before = (D3D12Prepared *)SDL_SetAtomicPointer(&D3D12_prepared, prepared);
    if (before) {
        ID3D12Device_Release(before->device);
        SDL_UnloadObject(before->d3d12Dll);
        SDL_UnloadObject(before->dxgiDll);
        SDL_free(before);
    }
}
#endif

static bool D3D12_PrepareDriver(SDL_VideoDevice *_this, SDL_PropertiesID props)
{
]==])
    nox_replace([==[        ID3D12Device_Release(device);
    }

    IDXGIAdapter1_Release(adapter);
    IDXGIFactory1_Release(factory);

    SDL_UnloadObject(d3d12Dll);
    SDL_UnloadObject(dxgiDll);
]==] [==[        // nox: kept, if it's good for what comes next
        if (SUCCEEDED(res) && (supports_64UAVs || !needs_64UAVs) && (supports_dxil || has_dxbc) &&
            !SDL_GetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, true) &&
            !SDL_HasProperty(props, SDL_PROP_GPU_DEVICE_CREATE_D3D12_AGILITY_SDK_PATH_STRING)) {
            D3D12Prepared *prepared = (D3D12Prepared *)SDL_malloc(sizeof(*prepared));
            if (prepared) {
                prepared->device = device;
                prepared->d3d12Dll = d3d12Dll;
                prepared->dxgiDll = dxgiDll;
                D3D12_KeepPrepared(prepared);
                IDXGIAdapter1_Release(adapter);
                IDXGIFactory1_Release(factory);
                return true;
            }
        }

        ID3D12Device_Release(device);
    }

    IDXGIAdapter1_Release(adapter);
    IDXGIFactory1_Release(factory);

    SDL_UnloadObject(d3d12Dll);
    SDL_UnloadObject(dxgiDll);
]==])
    nox_replace([==[SDL_GPUBootstrap D3D12Driver = {
    "direct3d12",
    D3D12_PrepareDriver,
    D3D12_CreateDevice
};]==] [==[#if !(defined(SDL_PLATFORM_XBOXONE) || defined(SDL_PLATFORM_XBOXSERIES))
static SDL_GPUDevice *D3D12_CreatePreparedDevice(bool debugMode, bool preferLowPower, SDL_PropertiesID props)
{
    SDL_GPUDevice *result = D3D12_CreateDevice(debugMode, preferLowPower, props);
    D3D12_KeepPrepared(NULL);
    return result;
}
#else
#define D3D12_CreatePreparedDevice D3D12_CreateDevice
#endif

SDL_GPUBootstrap D3D12Driver = {
    "direct3d12",
    D3D12_PrepareDriver,
    D3D12_CreatePreparedDevice
};]==])
    file(WRITE "${file}" "${text}")
endif()
