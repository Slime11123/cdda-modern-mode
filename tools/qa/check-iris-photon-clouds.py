"""Check that the Photon-only cloud lowering shares weather and altitude."""
from pathlib import Path
import runpy

compiler = runpy.run_path(str(Path(__file__).resolve().parents[1] / "compile-iris-d3d12.py"))
lower = compiler["lower_photon_cloud_weather"]
params = """
CloudsParameters get_clouds_parameters(Weather weather) {
    CloudsParameters params;
    params.l0_coverage = clouds_l0_coverage(weather, 0.0);
    params.l0_altitude_scale = clouds_l0_altitude_scale(weather, params.l0_coverage);
    params.l1_coverage
        = clouds_l1_coverage(weather, params.l1_cumulus_stratus_blend);
    params.cirrus_amount = clouds_cirrus_amount(weather);
    params.cirrocumulus_amount = clouds_cirrocumulus_amount(weather);
    params.l0_shadow = dot(params.l1_coverage, vec2(0.25, 0.75));
    return params;
}
"""
clouds = """
const float clouds_cumulus_radius = planet_radius + 1200.0;
const float clouds_cirrus_radius = planet_radius + 8000.0;
vec3 reproject_clouds(vec2 uv, float distance_to_cloud);
float y = 10.0 * (eyeAltitude - 63) + planet_radius;
"""
shadow = """
const float clouds_cumulus_top_radius = planet_radius + 2400.0;
vec3 unproject_cloud_shadow_map(vec2 uv);
float h = planet_radius + (scene_pos.y + eyeAltitude - 63.0) * 10.0;
vec3 p = vec3(ray_origin.xz, ray_origin.y + eyeAltitude - 63).xzy * 10.0;
"""
mapped = lower(params)
assert "uniform float cata_iris_cloud_cover = -1.0;" in mapped
assert mapped.index("weather.humidity = mix(") < mapped.index("params.l0_coverage = ")
assert "cata_iris_cloud_cover < 0.0 ? 0.0" in mapped
assert "1.0 - smoothstep(0.0, 0.7, cata_iris_cloud_cover)" in mapped
assert (mapped.index("clouds_l0_coverage(") < mapped.index("params.l0_coverage *=")
        < mapped.index("clouds_l0_altitude_scale("))
assert (mapped.index("clouds_l1_coverage(") < mapped.index("params.l1_coverage *=")
        < mapped.index("params.l0_shadow ="))
single_layer = lower(params.replace("clouds_l1_coverage", "unused"))
assert "params.l0_coverage *=" in single_layer and "params.l1_coverage *=" not in single_layer
assert "params.cirrus_amount *= mix(0.44, 0.20, cata_cover);" in mapped
assert "10.0 * eyeAltitude + planet_radius" in lower(clouds)
assert "eyeAltitude -" not in lower(shadow)
assert lower(mapped + lower(clouds) + lower(shadow)) == mapped + lower(clouds) + lower(shadow)
assert lower("float y = 10.0 * (eyeAltitude - 63) + planet_radius;") != lower(clouds)
assert lower("float y = 10.0 * (eyeAltitude - 63) + planet_radius;") == (
    "float y = 10.0 * (eyeAltitude - 63) + planet_radius;")
assert lower(params.replace("clouds_l0_coverage", "other_pack")) == params.replace(
    "clouds_l0_coverage", "other_pack")
print("Photon weather, cumulus and cirrus preserve pack controls, and cloud altitude matches shadows")

reject_covered = compiler["lower_photon_cloud_history"]
resolve = """
void main() {
    if (covered) {
        clouds_data.y = 0.0;
        return;
    }
    vec2 previous_uv = reproject_clouds(uv, distance_to_cloud).xy;
    vec3 history_data = texture(colortex12, previous_uv * taau_render_scale).xyz;
    bool disocclusion = outside;
    if (disocclusion) { history = current; }
    if (offset_0 != offset_1 && !disocclusion) { current = history; }
}
"""
for coord in ("previous_uv", "previous_uv_clamped"):
    mapped = reject_covered(resolve.replace("previous_uv", coord))
    assert f"textureGather(colortex12, {coord} * taau_render_scale, 1)" in mapped
    check = "disocclusion = disocclusion || any(lessThan(cata_cloud_age, vec4(0.5)))"
    assert mapped.index("bool disocclusion") < mapped.index(check) < mapped.index("if (disocclusion)")
    assert reject_covered(mapped) == mapped
for token in ("clouds_data.y", "colortex12", "reproject_clouds", "offset_1", "if (disocclusion)"):
    other = resolve.replace(token, "unrelated")
    assert reject_covered(other) == other
print("Photon checkerboard clouds reject covered history before reuse")
