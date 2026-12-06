# FSR 2 SDL GPU backend

This backend uses the AMD FidelityFX Super Resolution 2.2.1 host core and compute shaders, pinned to GPUOpen commit `1680d1edd5c034f88ebbbb793d8b88f8842cf804`. Use the [official permissive license](https://github.com/GPUOpen-Effects/FidelityFX-FSR2/blob/v2.2.1/LICENSE.txt) for notices when distributing binaries built with the optional backend. Keep the game's license and AMD notice separate.

The Windows shader tool builds the upstream FP32, normally exposed SDR, forward-Z, low-resolution unjittered-motion permutations with DXC (Shader Model 6.2). It remaps reflected texture, sampler, UAV and uniform slots to SDL's D3D12 compute binding conventions, then recompiles and checks the reflected result against the expected slots. Shader algorithms remain upstream. No native D3D12 calls or wrapper device are used by this adapter.

Standalone verification without rebuilding the game, from the source root (example paths, with SDL3 development files and DXC available):

```text
python tools/fp3d_fsr2_compile.py <dxc.exe> <FSR2-root> <output-dir>/fp3d_fsr2_dxil.inc
g++ -std=c++23 -O2 -DCDDA_FSR2_SDL_ENABLED -I src -I <FSR2-root>/src/ffx-fsr2-api -I <output-dir> tools/fp3d_fsr2_smoke.cpp src/fp3d_fsr2_sdl.cpp <FSR2-root>/src/ffx-fsr2-api/ffx_fsr2.cpp <FSR2-root>/src/ffx-fsr2-api/ffx_assert.cpp -lSDL3 -o <output-dir>/fsr2-smoke.exe
```

Run it with SDL3 and its dependencies available. The smoke records a D3D12 command buffer through SDL GPU, upscales a 128×96 fixture to 192×144, and reads the center pixel of the result on three frames, including history accumulation and a reset. It checks the adapter, not live world reprojection or quality in motion. SDL handles copy/compute ordering in the same recorded command buffer. Destroy a long-lived adapter context before destroying its SDL GPU device.
