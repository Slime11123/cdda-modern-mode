# Cataclysm Iris: surface receivers and remaining Minecraft compatibility

## Why the reference shadows keep detail

Minecraft supplies two lightmap channels, block light and sky exposure. Iris makes
them available to shader packs. Photon v1.4 combines them with sun/moon shadowing,
ambient sky irradiance (optionally spherical harmonics), AO, approximate bounced
light, and a separately tunable cave-light term. AO attenuates light; it does not
create any. The example screenshots do not identify their exact shader or profile.

- [Iris lightmap inputs](https://shaders.properties/current/guides/your-first-shaderpack/2_gbuffers/)
- [Iris deferred lighting](https://shaders.properties/current/guides/your-first-shaderpack/3_deferred_lighting/)
- [Photon v1.4](https://modrinth.com/shader/photon-shader/version/v1.4)
- Photon v1.4 implementation: `shaders/include/lighting/diffuse_lighting.glsl`

## Receiver change

- An opaque slab has independent top and bottom two-channel lightmap samples.
  Explicit ceilings and metal decks read down-facing light only from the air
  below the slab. Walls now have six sky directions; the old wall block-light
  sample is retained. Direct shadow casting and the native no-pack look are
  unchanged.
- Both sides of a slab interpolate four two-channel corner samples in
  physical X/Z, independent of atlas UV orientation. The two sets are packed
  in the existing 8-byte instance stream; a draw uniform selects the layout.
  The two sides sample separate storeys. A dark receiver does not borrow light
  from an adjacent bright tile, and missing side samples block the diagonal.
- Cardinal walls add small horizontal receiver gradients when both adjacent
  air samples in the same plane are valid for that light channel. These use
  spare packet bits; they never borrow light from another storey.
- Opaque/cutout walls, doors, furniture, stair and tower surfaces now carry
  both sky and local light for each of the six normals. The CPU fallback and
  resident D3D12 compute write the same two-word instance format.
- Vehicle opaque/cutout ranges use bounded, ordered runs of triangles
  sampling their own cells; pathological ranges keep their center fallback.
  Glass, cutaway fades and depth ordering are not repartitioned. VRM and PMX
  interpolate feet/torso/head and weight nearby open columns while moving;
  closed floors and blocked corners prevent cross-room light transfer.
- Visible geometry omits air by design. Iris's light-volume capture adds a bounded
  set of real empty-space cells adjacent to known slabs, so lateral light can
  reach an exposed soffit. Capped cells do not get direct sky seeds. Empty-space
  cells are checked against native bounds, floor and transparency caches, and
  do not add meshes or reveal objects.
- Metal undersides no longer combine the native ambient tint with the pack's
  ambient term. The native fallback retains its existing tint.

## What remains

| Priority | Current implementation and gap |
| --- | --- |
| 1. Surface light sampling | Floors/ceilings and many static surfaces now have directional two-channel lighting. Both slab sides and water have four-corner paths. Walls have lateral gradients along their receiving plane. Full corner sampling for arbitrary vertical and moving geometry is still separate work. |
| 2. Moving and large objects | Vehicle opaque/cutout geometry is partitioned by cell within bounded runs; pathological runs retain the center fallback. VRM/PMX support vertical and conservative lateral interpolation. True per-pixel illumination across every large mesh or sprite is still separate work. |
| 3. Transparency and special passes | Water and standard glass have dedicated paths. True blended VRM/PMX materials can use a pack's enabled entity-translucent pass; BSL and Complementary provide it, while Photon v1.4 disables it. Proximity fades and unsupported/custom-queue materials retain native sorting. Dedicated block-translucent variants and some particles remain incomplete. |
| 4. Voxel features and pack parity | Compute, SSBO, per-buffer blending and compatible 2D/3D custom images exist. Voxel geometry/shadow programs and some Iris feature flags are still absent; custom image support alone does not imply full voxel/LPV parity. The virtual registry now selects cold/frozen/warm water, frozen rivers, snowy coasts/taiga and warm humid saltwater swamps from the native climate. Packs still select the Overworld/default branch, and not every Minecraft biome has a native analogue. |
| 5. Distant Horizons and regression | DH terrain, water and shadows have partial routes; generic DH stages and end-to-end behavior by pack remain to verify. Test near/far seams, daylight-to-interior and flashlight-to-dark transitions at fixed exposure and camera angles. |

Related: [Iris flags](https://shaders.properties/current/reference/shadersproperties/flags/),
[Iris transparency ordering](https://shaders.properties/current/reference/shadersproperties/ordering/).
## In-game receiver fixture

In a disposable copy of the `Iris_Feature_QA` world, set
`CDDA_FP3D_IRIS_FEATURE_QA` to an existing output folder and
`CDDA_FP3D_IRIS_RECEIVER_QA` to `tower`, `window`, or `basement`.
The fixture fixes noon and clear weather, constructs only synthetic terrain,
and captures a fixed first-person view after stable GPU frames with the expected
renderer. Use `CDDA_FP3D_IRIS_RECEIVER_QA_NATIVE=1` with the pack disabled for the
matching native frame. The diagnostic mode is deliberately ineffective in
ordinary saves.
