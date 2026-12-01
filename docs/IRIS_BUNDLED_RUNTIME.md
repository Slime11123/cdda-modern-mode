# Cataclysm Iris private compiler runtime

The SDL3 game detects iris/ relative to the game executable and selects its
isolated Python interpreter and private GLSL/SPIR-V/DXC compiler executables
automatically. Existing shaderpack settings, selection, compilation, cache, and
GPU rendering remain unchanged. The developer environment-variable interface
is retained as a fallback for unbundled builds.

Use tools/bundle-iris-runtime.py --help to stage a local runtime from explicit
dependency roots. It validates a reflected DXIL shader and a cache hit with a
sanitized PATH. The runtime contains a private Python interpreter; this is not
a native C++ rewrite of the shader preprocessor or compiler APIs.

Local integration test: Photon v1.4, clean fixture user directory, no Iris
compiler environment variables, sanitized PATH: 85 verified DXIL artifacts and
actual Cataclysm Iris GPU frame submission.

Alpha 0.6.2 bundles upstream DXC release binaries with the corresponding
license files and notices. The bundled compiler passed an isolated DXIL probe;
Photon cold compilation and warm cache were tested, and the packaged EXE/runtime
submitted a GPU frame using the separate development fixture data. A clean
Windows installation and exhaustive visual/hardware checks remain unverified.
Do not include shaderpacks, player saves, development paths or test artifacts
in the release package. Keep the existing shader settings UI.
