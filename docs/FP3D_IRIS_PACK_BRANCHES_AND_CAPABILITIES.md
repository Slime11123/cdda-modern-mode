# Cataclysm Iris pack branches and capability checks

## Sharing a shader pack between Minecraft and CDDA

A pack can keep different shader programs for Minecraft and CDDA in one archive.
In the root `shaders/dimension.properties`:

```properties
dimension.modern = cdda:overworld
dimension.world0 = minecraft:overworld
dimension.default = *
```

Place the CDDA programs under `shaders/modern/`. Selection in CDDA is explicit
`cdda:overworld`, Minecraft Overworld, wildcard, then the shader root. Without a
dimension file, legacy `world0` selection is unchanged. These program namespaces
are pack targets. The CDDA world keeps its original geography and rules at every
storey. Nether and End programs are not selected.

The virtual biome registry also recognizes CDDA's mapped sandy coast and
cranberry bog land uses. Warm dry native brushland is eligible for a savanna
shader analogue, without remapping built-up land with the same climate. Regional
climate input is independent of passing rain. Biome selection is currently
frame-wide, and does not provide Minecraft's per-vertex biome/tint data.

## Geometry stages and voxel extensions

The SDL GPU graphics pipeline used by CDDA exposes vertex and fragment stages.
Pack geometry (`.gsh`) and tessellation (`.tcs`, `.tes`) now produce a
stage-specific diagnostic when selected. Iris packs can implement different
voxelization algorithms within ordinary shadow/compute programs; a pack with
supported image writes and native geometry replay may therefore work without
geometry shaders. Results are pack-specific. `gbuffers_voxels` and
`shadow_voxels` are not defined in the standard Iris program list. Do not claim
support for those named pack extensions or all voxel/LPV implementations based
on storage-image support alone.

Iris documents `dh_terrain`, `dh_water`, and `dh_shadow` for Distant
Horizons. `dh_generic` is not in that contract.

References: [dimension.properties](https://shaders.properties/current/reference/miscellaneous/dimension_properties/),
[SDL GPU shader stages](https://wiki.libsdl.org/SDL3/SDL_GPUShaderStage),
[Iris programs](https://shaders.properties/current/reference/programs/overview/),
[Iris shadows and voxelization controls](https://shaders.properties/current/reference/shadersproperties/ordering/),
[Distant Horizons contract](https://shaders.properties/current/reference/mod-support/distant_horizons/).