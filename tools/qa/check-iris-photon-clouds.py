"""Check that the Photon-only cloud lowering shares weather and altitude."""
from pathlib import Path
import runpy

lower = runpy.run_path(str(Path(__file__).resolve().parents[1] / "compile-iris-d3d12.py"))[
    "lower_photon_cloud_weather"]
params = """
CloudsParameters get_clouds_parameters(Weather weather) {
    CloudsParameters params;
    params.l0_coverage = clouds_l0_coverage(weather, 0.0);
    params.cirrus_amount = clouds_cirrus_amount(weather);
    params.cirrocumulus_amount = clouds_cirrocumulus_amount(weather);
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
