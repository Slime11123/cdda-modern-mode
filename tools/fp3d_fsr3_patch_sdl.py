#!/usr/bin/env python3
"""Add CDDA's small FSR bridge to a clean, separately built SDL 3.4.18 source tree."""
import argparse
import pathlib
import re

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("sdl_source", type=pathlib.Path)
args = parser.parse_args()
header = (args.sdl_source / "include/SDL3/SDL_version.h").read_text(encoding="utf-8")
expected = {"MAJOR": "3", "MINOR": "4", "MICRO": "18"}
for key, value in expected.items():
    if not re.search(r"^#define SDL_" + key + r"_VERSION\s+" + value + r"\s*$", header, re.M):
        parser.error("bridge pins SDL 3.4.18")
source_path = args.sdl_source / "src/gpu/d3d12/SDL_gpu_d3d12.c"
source = source_path.read_text(encoding="utf-8")
tag = "CDDA_GPU_D3D12_FSR_BRIDGE_PROPERTY"
if tag in source:
    print("SDL source is already patched")
    raise SystemExit(0)
bridge = pathlib.Path(__file__).with_name("fp3d_fsr3_sdl_bridge.c.inc").read_text(encoding="utf-8")
functions = "static void D3D12_INTERNAL_SetGPUDescriptorHeaps"
property_site = "    renderer->props = SDL_CreateProperties();"
if source.count(functions) != 1 or source.count(property_site) != 1:
    parser.error("unexpected SDL D3D12 source layout")
source = source.replace(functions, bridge + "\n" + functions)
source = source.replace(property_site, property_site + """
#if defined(_WIN32) && !defined(SDL_PLATFORM_XBOXSERIES) && !defined(SDL_PLATFORM_XBOXONE)
    SDL_SetPointerProperty(renderer->props, CDDA_GPU_D3D12_FSR_BRIDGE_PROPERTY, (void *)D3D12_CDDA_FsrRecord);
    SDL_SetPointerProperty(renderer->props, CDDA_GPU_D3D12_FG_BRIDGE_PROPERTY, (void *)D3D12_CDDA_FgRecord);
#endif""")
source_path.write_text(source, encoding="utf-8", newline="\n")
print(source_path)
