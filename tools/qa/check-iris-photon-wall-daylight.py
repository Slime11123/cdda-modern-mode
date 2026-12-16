"""Check the Photon deferred daylight correction and its compatibility guards."""
from pathlib import Path
import runpy

lower = runpy.run_path(str(Path(__file__).resolve().parents[1] / "compile-iris-d3d12.py"))[
    "lower_photon_surface_daylight"]

source = """
vec3 get_sky_lighting() { return vec3(0.0); }
void main() {
    bool is_hand = false;
    float NoL = dot(normal, sun_dir);
    float cloud_shadows = 1.0;
    fragment_color = get_diffuse_lighting(
        material, position_scene, normal, flat_normal, bent_normal, shadows,
        light_levels, ao, ambient_sss, sss_depth, NoL, NoV, NoH, LoV);
    fragment_color += light_color * material.albedo * material.sss_amount * rcp_pi;
}
"""
mapped = lower(source)
assert mapped.index("get_diffuse_lighting(") < mapped.index("float cata_surface_bounce") < mapped.index(
    "fragment_color += light_color")
assert "!is_hand && light_levels.y > 0.35 && flat_normal.y < 0.35" in mapped
assert "smoothstep(0.35, 1.0, light_levels.y)" in mapped
assert "max(0.0, -flat_normal.y)" in mapped and "abs(flat_normal.y)" not in mapped
assert "smoothstep(0.0, 0.35, sun_dir.y)" in mapped
assert "light_levels.x" not in mapped
assert "cloud_shadows * ao * ao" in mapped
assert lower(mapped) == mapped
for symbol in ("get_sky_lighting", "flat_normal", "is_hand", "sun_dir", "cloud_shadows",
               "get_diffuse_lighting", "light_color", "material.sss_amount", "rcp_pi"):
    other = source.replace(symbol, "other")
    assert lower(other) == other, symbol
print("Photon wall, ceiling, partial skylight and fallback checks passed")
