#!/usr/bin/env python3
"""Regression for Photon surface AO without relying on temporal convergence."""
from pathlib import Path
from runpy import run_path
from sys import argv

compiler = Path(argv[1]) if len(argv) > 1 else Path(__file__).resolve().parents[1] / "compile-iris-d3d12.py"
lower = run_path(str(compiler))["lower_photon_surface_ao"]

SOURCE = """
const float ao_render_scale = 0.5;
void compute_gtao() {
    for (int i = 0; i < 2; ++i) {
        float slice_angle = (i + dither.x) * (pi / float(2));
    }
    ao *= rcp(float(2));
    ambient_sss *= rcp(float(2));
}
void main() {
    vec2 dither = vec2(
        texelFetch(noisetex, texel & 511, 0).b,
        texelFetch(noisetex, (texel + 249) & 511, 0).b
    );
    dither = r2(frameCounter, dither);
    ao = compute_gtao(screen_pos, view_pos, view_normal, dither, is_lod, bent_normal);
    vec4 history = max0(catmull_rom_filter_fast(colortex6, previous_screen_pos.xy, 0.65));
    vec2 history_data = max0(texture(colortex14, previous_screen_pos.xy).xy);
    if (clamp01(previous_screen_pos.xy) == previous_screen_pos.xy) {
        ao = mix(ao, history.xy, history_weight);
    }
}
"""

native = lower(SOURCE)
assert native != SOURCE and lower(native) == native
assert "vec2 dither = vec2(0.5, 0.5)" in native
assert "r2(frameCounter" not in native and "noisetex" not in native
assert "i < 4;" in native and native.count("float(4)") == 3
assert native.index("lessThanEqual") < native.index("catmull_rom_filter_fast")
assert "vec2(textureSize(colortex14, 0))" in native
assert "previous_screen_pos.xy - screen_pos.xy" in native
assert native.index("dot(cata_ao_motion, cata_ao_motion) <= 1.0") < native.index("catmull_rom_filter_fast")
assert "texelFetch(colortex14, cata_ao_texel, 0)" in native
assert "ao = mix(ao, history.xy, history_weight)" in native
higher = SOURCE.replace("i < 2", "i < 8").replace("float(2)", "float(8)")
assert lower(higher).count("float(8)") == 3 and "i < 8;" in lower(higher)
ssao = SOURCE.replace("ao = compute_gtao(", "ao.x = compute_ssao(")
assert "ao.x = compute_ssao(" in lower(ssao)
for other in (
    SOURCE.replace("ao = compute_gtao", "ao = unrelated_occlusion"),
    SOURCE.replace("ao_render_scale", "some_effect_scale"),
    SOURCE.replace("dither = r2", "dither = another_seed"),
    SOURCE.replace("texture(colortex14", "texture(colortex12"),
):
    assert lower(other) == other

if len(argv) > 2:
    real = Path(argv[2]).read_text(encoding="utf-8")
    fixed = lower(real)
    assert fixed != real and lower(fixed) == fixed
    assert "vec2 dither = vec2(0.5, 0.5)" in fixed
    assert "i < 4;" in fixed
print("Photon surface occlusion checks passed")
