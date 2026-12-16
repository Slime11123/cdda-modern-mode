#!/usr/bin/env python3
"""Check the Photon TAA lowering boundaries."""
from pathlib import Path
from runpy import run_path

compiler = run_path(str(Path(__file__).resolve().parents[1] / "compile-iris-d3d12.py"))
lower = compiler["lower_photon_motion_history"]
bypass = compiler["lower_photon_external_upscale"]

# Minimal preprocessed resolve shape. Full Photon/DXIL rendering is covered
# separately by the D3D12 iris_pack_coverage test.
SOURCE = """
const float taau_render_scale = 1.0;
void main() {
    ivec2 texel = ivec2(gl_FragCoord.xy * taau_render_scale);
    vec2 velocity = closest.xy - reproject_scene_space(closest_scene, hand, is_lod).xy;
    vec2 previous_uv = uv - velocity;
    vec3 history_color = catmull_rom_filter_fast_rgb(colortex5, previous_uv, 0.6);
    vec3 current_color = texelFetch(colortex0, texel, 0).rgb;
    current_color = mix(history_color, current_color, alpha);
    result = vec4(current_color, pixel_age * offcenter_rejection);
    if (texel == ivec2(0)) { result.a = exposure; }
    bloom_input = result.rgb;
}
"""

native = lower(SOURCE)
assert native != SOURCE and lower(native) == native
assert "uniform ivec4 cata_iris_actor_counts;" in native
for actor in range(8):
    assert f"greaterThan(uv, cata_iris_actor_bounds_{actor}.xy)" in native
    assert f"greaterThan(previous_uv, cata_iris_previous_actor_bounds_{actor}.xy)" in native
    assert f"cata_iris_actor_counts.x > {actor}" in native
    assert f"cata_iris_actor_counts.y > {actor}" in native
assert "|| cata_actor_reject ||" in native
history_lookup = native.index("catmull_rom_filter_fast_rgb")
assert "uniform vec4 cata_iris_avatar_bounds;" in native
assert "uniform vec4 cata_iris_previous_avatar_bounds;" in native
assert "greaterThan(uv, cata_iris_avatar_bounds.xy)" in native
assert "lessThan(uv, cata_iris_avatar_bounds.zw)" in native
assert "greaterThan(previous_uv, cata_iris_previous_avatar_bounds.xy)" in native
assert "lessThan(previous_uv, cata_iris_previous_avatar_bounds.zw)" in native
reject_history = native.index("if (cata_avatar_now || cata_avatar_before || !cata_in_frame")
assert reject_history < native.index("result = vec4(texelFetch(colortex0, texel, 0).rgb, 1.0)") < history_lookup
assert "cata_hand || cata_sky" in native
assert "dhDepthTex" not in native
assert "cata_iris_previous_dh_depth" not in native
assert "cameraPosition - previousCameraPosition" in native
assert "smoothstep(0.75, 3.0, cata_motion_pixels)" in native
assert "cata_center_is_sky || cata_edge" in native
assert "smoothstep(0.005, 0.035, cata_camera_step)" in native
assert native.index("result.a = mix") < native.index("result.a = exposure") < native.index("bloom_input")
fsr = bypass(native)
assert "uniform int cata_iris_external_upscale;" in fsr
assert fsr.index("if (cata_iris_external_upscale != 0)") < fsr.index("cata_motion_rejection")
assert fsr.index("result.a = exposure") > fsr.index("cata_motion_rejection")
for original in (
    SOURCE.replace("= 1.0;", "= 0.67;"),
    SOURCE.replace("texelFetch(colortex0, texel, 0).rgb;", "catmull_rom_filter(colortex0, uv, confidence).rgb;"),
    SOURCE.replace("reproject_scene_space", "unknown_pack_reprojection"),
    SOURCE.replace("pixel_age * offcenter_rejection", "1.0"),
):
    assert lower(original) == original

for dh_sampler in ("dhDepthTex", "dhDepthTex0"):
    dh_source = SOURCE.replace(
        "    vec2 velocity",
        f"    vec3 closest_lod = get_closest_fragment({dh_sampler}, texel);\n    vec2 velocity",
    )
    dh = lower(dh_source)
    assert f"texelFetch({dh_sampler}, texel, 0).r" in dh
    assert "cata_center_near >= 1.0 && cata_center_lod < 1.0" in dh
    assert "cata_center_uses_lod == is_lod" in dh
    assert "cata_hand = hand && !is_lod" in dh
    assert "texelFetch(cata_iris_previous_scene_depth, cata_previous_texel, 0)" in dh
    assert "texelFetch(cata_iris_previous_dh_depth, cata_previous_texel, 0)" in dh
    assert "abs(cata_measured_depth - cata_previous_center.z) > cata_depth_tolerance" in dh
    assert dh.index("if (cata_avatar_now || cata_avatar_before") < dh.index("catmull_rom_filter_fast_rgb")
    assert lower(dh) == dh and bypass(dh) != dh

print("Photon avatar history rejection, TAA, FSR bypass, and DH depth history: PASS")

# The previous hit must match the previous depth before we sample color history.
reflection = compiler["lower_photon_reflection_history"]
TRACE = """
vec3 trace_specular_ray(vec3 ray_dir) {
    vec3 sky_reflection = vec3(0.0);
    vec3 hit_pos_scene = vec3(0.1);
    vec2 hit_uv_prev = reproject_scene_space(hit_pos_scene, false, false).xy;
    if (clamp01(hit_uv_prev) != hit_uv_prev) { return sky_reflection; }
    vec3 reflection = textureLod(colortex5, hit_uv_prev, 0).rgb;
    return reflection;
}
"""
checked_trace = reflection(TRACE)
assert checked_trace != TRACE and reflection(checked_trace) == checked_trace
assert checked_trace.index("texelFetch(cata_iris_previous_scene_depth") < checked_trace.index("textureLod(colortex5")
assert "cata_reflection_tolerance" in checked_trace
assert reflection(TRACE.replace("colortex5", "colortex4")) == TRACE.replace("colortex5", "colortex4")
assert reflection(native + TRACE).count("uniform sampler2D cata_iris_previous_scene_depth;") == 1
print("Photon previously visible SSR hit validation: PASS")
