# CDDA FSR 3.1 (Windows/D3D12, super resolution only)

FSR 3.1.4 is supplied by [AMD FidelityFX SDK 1.1.4](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/releases/tag/v1.1.4). Build with that release's `ffx-api/include` on the C++ include path. Ordinary Windows builds without those headers and non-Windows builds use a harmless stub. Retain the AMD SDK license when redistributing its runtime. The official signed x64 runtime is `PrebuiltSignedDLL/amd_fidelityfx_dx12.dll`; copy it beside the game executable when building a verified FSR 3.1 package.

The official API records native D3D12 commands. Stock SDL_GPU cannot supply a D3D12 command list or promise the state of native resources, so do not reinterpret the game's SDL handles or use an independent D3D12 device. Build a separate [SDL 3.4.18](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.18) checkout. From the CDDA source root:

```powershell
python tools/fp3d_fsr3_patch_sdl.py C:/path/to/SDL3-3.4.18
cmake -S C:/path/to/SDL3-3.4.18 -B C:/tmp/cdda-fsr3-sdl -G Ninja -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
cmake --build C:/tmp/cdda-fsr3-sdl --target SDL3-shared
```

Use this SDL DLL for the FSR 3.1 build only after running QA. The patch leaves SDL in charge of resource lifetimes, transitions, frame submission, fences, presentation, and window management. It records one synchronous FSR callback inline on SDL's open D3D12 command list, between SDL GPU passes. The upscale path requires no swapchain change, extra graphics device or image readback. A build launched against stock SDL reports FSR 3.1 unavailable and can render normally.

The patch also registers an independent optional D3D12 timestamp API. It can upgrade an SDL tree already patched with both FSR callbacks. To record timestamps during frame QA, set `CDDA_FP3D_FRAME_SELFTEST=1`, `CDDA_FP3D_FRAME_REPORT=<report path>` and `CDDA_QA_D3D12_TIMESTAMPS=1`. The renderer reads query values only after an existing fence or idle wait completes. No extra wait is added.

- `<report path>.frames.csv` groups work between successful presents. The world GPU column sums completed 3D world command lists submitted during that interval. The world copy column counts only their main SDL copy passes. It includes atlas copies and optional auxiliary readbacks and excludes later mipmap generation. A blank value means no submission or incomplete coverage. A later present can display that work.
- `<report path>.gpu-times.csv` identifies individual submissions, the main copy pass and up to 256 Iris stages per list. Copy and stage times are included in the world duration. Read `status` before comparing samples. Unsupported bridges report `unavailable` and outstanding queries may still be `pending` at report time. These measurements exclude SDL UI and the 2D renderer.

Frame input textures all belong to the same SDL GPU device, are sampler-capable, and contain only one 2D subresource:
- Render-resolution RGBA8 UNORM SDR scene color, D32Float depth, and RG16Float motion in render pixels (previous minus current).
- Optional R8 UNORM reactive mask at render resolution.
- Output-resolution RGBA8 UNORM texture with both sampler and compute-storage-write usage.
- Supply actual jitter in pixels, frame time in milliseconds and vertical FOV in radians. Keep the adapter alive between frames. Call `release()` before destroying the SDL GPU device, and invalidate history after discontinuities. Draw HUD/menus at output resolution after the 3D upscale.

For a standalone dispatch test, compile `tools/fp3d_fsr3_smoke.cpp` with mode/headers as above and link SDL3; place the two tested DLLs beside that executable and run it. With only stock SDL, run with `--stock` to check graceful fallback. The harness uses an intentional CPU download solely to check pixels and reinitialization in QA.

## Optional FSR 3.1 frame generation

With the same AMD 1.1.4 library, the patched SDL D3D12 code exposes a separate
versioned frame generation bridge. It does not replace a swapchain. Only enable
frame generation explicitly. Submit HUD-free presentation-size scene color plus
render-size depth and motion; pass a separate presentation-size RGBA8 sampler/UAV
output as well as the world-space view basis. The SDK generates one true midpoint.
The caller controls time order, present pacing, and UI composition. Never present
a generated image when an input camera/scene/resolution jump reset history or when
the presentation cadence cannot show both generated and real frames.

Compile and run tools/fp3d_fsr3_fg_smoke.cpp beside the patched SDL DLL and AMD
runtime to verify SDK interpolation. The QA moves a synthetic scene by 12 display
pixels per real frame, reads generated texture pixels only in the test, and verifies
that the output matches the intermediate motion rather than the two input endpoints.
Production recording does not download pixels or own the window/swapchain.
