"""Preprocess GLSL or compile explicit Vulkan layouts into SDL3 D3D12 bytecode."""

import argparse
import hashlib
import json
import math
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path


def run_tool(command, **options):
    return subprocess.run(command, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0), **options)


GLSL_TEXT = re.compile(
    r'"(?:\\.|[^"\\])*"|//(?:\\\n|[^\n])*|/\*.*?\*/|^[ \t]*#[ \t]*include\b',
    re.DOTALL | re.MULTILINE,
)
TARGET_DIRECTIVE = re.compile(r"/\*\s*(?:RENDERTARGETS|DRAWBUFFERS)\s*:")
TARGET_MARKER = "cata_iris_internal_target_"
COLOR_BUFFER_ALIASES = {
    name: f"colortex{slot}" for slot, name in enumerate(
        ("gcolor", "gdepth", "gnormal", "composite", "gaux1", "gaux2", "gaux3", "gaux4"))
}
BUFFER_NAME = r"((?:colortex|shadowcolor)\d+|" + "|".join(COLOR_BUFFER_ALIASES) + ")"
BUFFER_FORMAT = re.compile(rf"^\s*const\s+int\s+{BUFFER_NAME}Format\s*=\s*([^;\r\n]+);", re.MULTILINE)
BUFFER_CLEAR = re.compile(rf"^\s*const\s+bool\s+{BUFFER_NAME}Clear\s*=\s*(true|false)\s*;", re.MULTILINE)
BUFFER_CLEAR_COLOR = re.compile(rf"^\s*const\s+vec4\s+{BUFFER_NAME}ClearColor\s*=\s*([^;]+);", re.MULTILINE)
BUFFER_MIPMAP = re.compile(rf"^\s*const\s+bool\s+{BUFFER_NAME}MipmapEnabled\s*=\s*(true|false)\s*;", re.MULTILINE)
PACK_SAMPLER = re.compile(
    r"^[ \t]*uniform[ \t]+(?:[iu]?sampler(?:2D|2DArray|3D|Cube)|sampler(?:2D|2DArray|Cube)Shadow)"
    r"[ \t]+([a-zA-Z_][a-zA-Z_0-9]*)[ \t]*;",
    re.MULTILINE,
)
PACK_STORAGE_IMAGE = re.compile(
    r"^[ \t]*(?:layout\s*\(\s*([^()]*)\)\s*)?"
    r"((?:(?:coherent|volatile|restrict|readonly|writeonly|uniform)\s+)+)"
    r"([iu]?image[23]D)\s+(\w+)\s*;",
    re.MULTILINE,
)
FIXED_WORK_GROUPS = re.compile(
    r"\bconst\s+ivec3\s+workGroups\s*=\s*ivec3\s*\(\s*(\d+)"
    r"(?:\s*,\s*(\d+)\s*,\s*(\d+))?\s*\)\s*;"
)
PACK_STORAGE_BUFFER = re.compile(
    r"(?m)^[ \t]*layout\s*\(([^()]*)\)\s*"
    r"((?:(?:coherent|volatile|restrict|readonly|writeonly)\s+)*)buffer\s+(\w+)\s*\{"
)
GLSL_NUMBER = r"((?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?[fF]?)"
RELATIVE_WORK_GROUPS = re.compile(
    rf"\bconst\s+vec2\s+workGroupsRender\s*=\s*vec2\s*\(\s*{GLSL_NUMBER}"
    rf"(?:\s*,\s*{GLSL_NUMBER})?\s*\)\s*;"
)
PACK_UNIFORM = re.compile(
    r"^[ \t]*uniform[ \t]+((?:bool|float|int|uint|[iu]?vec[234]|mat[234]))"
    r"[ \t]+([a-zA-Z_][a-zA-Z_0-9]*)[ \t]*(?:=[ \t]*([^;\r\n]+))?;",
    re.MULTILINE,
)
GROUPED_UNIFORM = re.compile(
    r"^[ \t]*uniform[ \t]+(\w+)[ \t]+([a-zA-Z_]\w*(?:[ \t]*,[ \t]*[a-zA-Z_]\w*)+)[ \t]*;",
    re.MULTILINE,
)
EXPLICIT_VARYING_LOCATION = re.compile(
    r"layout\s*\([^)]*\blocation\s*=[^)]*\)\s*(?:\w+\s+)*?(in|out)\s+"
    r"(?:\w+\s+)+?(\w+)\s*(?:\[[^\]]*\]\s*)*;"
)
HLSL_VARYING_MATRIX = re.compile(
    r"(\b)(float[2-4]x[2-4]\s+\w+(?:\[\d+\])*\s*:\s*TEXCOORD\d+\s*;)"
)
HLSL_SIGNATURE_FIELD = re.compile(
    r"(?P<type>(?:\w+\s+)+)(?P<name>\w+)(?P<array>(?:\[\d+\])*)\s*:\s*(?P<semantic>\w+)\s*;"
)
PACK_ATTRIBUTE = re.compile(
    r"^[ \t]*(?:attribute|in)[ \t]+((?:float|int|uint|[iu]?vec[234]))"
    r"[ \t]+([a-zA-Z_][a-zA-Z_0-9]*)[ \t]*;",
    re.MULTILINE,
)
LEGACY_VERTEX_ATTRIBUTES = {
    "gl_Vertex": "vec4", "gl_Normal": "vec3", "gl_Color": "vec4",
    "gl_MultiTexCoord0": "vec4", "gl_MultiTexCoord1": "vec4", "gl_MultiTexCoord2": "vec4",
}
NATIVE_WATER_INPUTS = {
    "cata_iris_position": "vec3", "cata_iris_local_uv": "vec2", "cata_iris_vertex_color": "vec4",
    "cata_iris_instance_offset": "vec4", "cata_iris_atlas_rect": "vec4",
    "cata_iris_instance_tint": "vec4", "cata_iris_normal": "vec3", "cata_iris_tangent": "uint",
}
NATIVE_TERRAIN_INPUTS = {**NATIVE_WATER_INPUTS, "cata_iris_terrain_light": "uvec2"}
SHADOW_REPLAY_BUFFERS = {
    9: "CataIrisReplayVertices", 10: "CataIrisReplayIndices", 11: "CataIrisReplayInstances",
}
NATIVE_WATER_UNIFORMS = {
    "cata_iris_anchor": "vec3", "cata_iris_lightmap": "vec2", "cata_iris_material": "float",
}
NATIVE_WATER_VALUES = {
    "vaColor": "cata_iris_vertex_color * cata_iris_instance_tint",
    "gl_Vertex": "vec4(cata_iris_position + cata_iris_instance_offset.xyz + cata_iris_anchor, 1.0)",
    "gl_Normal": "cata_iris_normal",
    "gl_Color": "cata_iris_vertex_color * cata_iris_instance_tint",
    "gl_MultiTexCoord0": "vec4(mix(cata_iris_atlas_rect.xy, cata_iris_atlas_rect.zw, cata_iris_local_uv), 0, 1)",
    "gl_MultiTexCoord1": "vec4(cata_iris_lightmap, 0, 1)",
    "gl_MultiTexCoord2": "vec4(cata_iris_lightmap, 0, 1)",
    "at_tangent": "cata_iris_surface_tangent(cata_iris_normal, cata_iris_atlas_rect, cata_iris_tangent)",
    "mc_Entity": "vec4(cata_iris_material, -1, 0, 0)",
    "mc_midTexCoord": "(cata_iris_atlas_rect.xy + cata_iris_atlas_rect.zw) * 0.5",
}
# WorldRenderingPhase ordinals used by Iris StandardMacros.
IRIS_RENDER_STAGES = (
    "NONE", "SKY", "SUNSET", "CUSTOM_SKY", "SUN", "MOON", "STARS", "VOID",
    "TERRAIN_SOLID", "TERRAIN_CUTOUT_MIPPED", "TERRAIN_CUTOUT", "ENTITIES",
    "BLOCK_ENTITIES", "DESTROY", "OUTLINE", "DEBUG", "HAND_SOLID",
    "TERRAIN_TRANSLUCENT", "TRIPWIRE", "PARTICLES", "CLOUDS", "RAIN_SNOW",
    "WORLD_BORDER", "HAND_TRANSLUCENT",
)
FULLSCREEN_VALUES = {
    "gl_Vertex": "vec4(cata_iris_quad, 0, 1)",
    "gl_MultiTexCoord0": "vec4(cata_iris_quad, 0, 1)",
    "gl_MultiTexCoord1": "vec4(0, 0, 0, 1)",
    "gl_MultiTexCoord2": "vec4(0, 0, 0, 1)",
    "gl_Color": "vec4(1)",
}


def preprocess_pack_source(glslang, source, temp_dir, macro_names=()):
    """Keep attachment metadata in the same macro branches as the shader."""
    text = source.read_text(encoding="utf-8-sig")
    if TARGET_MARKER in text:
        raise ValueError("Shader source contains the reserved Iris render target marker.")
    comments = {}
    attachment_comments = []

    def mark(match):
        comment = match.group()
        if comment.lstrip().startswith("#"):
            raise ValueError("Expand shader pack includes before preprocessing attachment metadata.")
        targets = TARGET_DIRECTIVE.match(comment)
        body = comment[2:-2] if comment.startswith("/*") else ""
        if not targets and not any(pattern.search(body)
                                   for pattern in (BUFFER_FORMAT, BUFFER_CLEAR, BUFFER_CLEAR_COLOR, BUFFER_MIPMAP)):
            return comment
        marker = f"{TARGET_MARKER}{len(comments)}_"
        comments[marker] = (comment.replace("\n", " "), None) if targets else ("", body)
        return f" {marker} " + "\n" * comment.count("\n")

    marked = temp_dir / "metadata.frag"
    markers = ""
    if macro_names:
        if "cata_iris_property_macro_" in text:
            raise ValueError("Shader source contains a reserved Iris property macro marker.")
        markers = "\n" + "\n".join(
            f"#ifdef {name}\ncata_iris_property_macro_{index} {name}\n#endif"
            for index, name in enumerate(macro_names)
        ) + "\n"
    marked.write_text(GLSL_TEXT.sub(mark, text) + markers, encoding="utf-8")
    result = run_tool(
        [*glslang, "-E", str(marked)], cwd=source.parent,
        check=True, stdout=subprocess.PIPE, encoding="utf-8",
    ).stdout
    def restore(match):
        code, metadata = comments.get(match.group(), (match.group(), None))
        if metadata is not None:
            attachment_comments.append(metadata)
        return code

    source = re.sub(rf"\b{TARGET_MARKER}[0-9]+_\b", restore, result)
    return source, "\n".join(attachment_comments)


def disable_unmapped_fragment_outputs(source):
    directives = [match.group() for match in GLSL_TEXT.finditer(source)
                  if TARGET_DIRECTIVE.match(match.group())]
    if not directives:
        return source
    directive = re.fullmatch(r"/\*\s*(RENDERTARGETS|DRAWBUFFERS)\s*:\s*([\d,\s]*)\*/",
                             directives[-1])
    if not directive:
        return source  # Keep invalid metadata for the graph's normal diagnostics.
    targets = directive[2].strip()
    if not targets:
        return source
    count = len(targets) if directive[1] == "DRAWBUFFERS" else len(targets.split(","))
    output = re.compile(
        r"(?P<qualifier>\blayout\s*\(\s*location\s*=\s*(?P<location>\d+)\s*\)\s*out\s+)"
        r"(?P<declaration>\w+\s+\w+\s*;)"
    )

    def lower(match):
        if int(match["location"]) < count:
            return match[0]
        # Preserve reads/writes in the shader while removing the unmapped
        # hardware output. Keep preprocessed line numbers for diagnostics.
        return "\n" * match["qualifier"].count("\n") + match["declaration"]

    return output.sub(lower, source)


def insert_pack_declarations(source, declarations):
    if not declarations:
        return source
    # Keep #version and preprocessor directives before the generated GLSL.
    insert_at = source.find("\n")
    for line in source[insert_at + 1:].splitlines(keepends=True):
        if line.strip() and not line.lstrip().startswith("#"):
            break
        insert_at += len(line)
    return source[:insert_at + 1] + "\n".join(declarations) + "\n" + source[insert_at + 1:]


def lower_legacy_pack_io(source, stage):
    if stage not in ("vert", "frag"):
        return source
    direction = "out" if stage == "vert" else "in"
    source = re.sub(r"\bvarying\b", direction, source)
    declarations = []
    if re.search(r"\bgl_FogFragCoord\b", source):
        declarations.append(f"{direction} float cata_iris_fog_coord;")
        source = re.sub(r"\bgl_FogFragCoord\b", "cata_iris_fog_coord", source)
    for field in ("start", "scale"):
        name = f"cata_iris_fog_{field}"
        source, uses = re.subn(rf"\bgl_Fog\s*\.\s*{field}\b", name, source)
        if uses:
            declarations.append(f"uniform float {name} = 0.0;")
    if stage == "vert":
        # The legacy attribute spelling carries one material ID for the draw.
        source = re.sub(r"(?m)^([ \t]*)attribute[ \t]+int[ \t]+(blockEntityId|entityId)[ \t]*;",
                        r"\1uniform int \2;", source)
    else:
        outputs = set()

        def fragment_output(match):
            slot = int(match[1]) if match[1] else 0
            if slot > 31:
                raise ValueError(f"Invalid legacy Iris fragment output slot {slot}.")
            outputs.add(slot)
            return f"cata_iris_frag_data_{slot}"

        source = re.sub(r"\bgl_FragData\s*\[\s*(\d+)\s*\]|\bgl_FragColor\b", fragment_output, source)
        if re.search(r"\bgl_FragData\b", source):
            raise ValueError("Legacy Iris gl_FragData requires a constant output index.")
        declarations.extend(f"layout(location = {slot}) out vec4 cata_iris_frag_data_{slot};"
                            for slot in sorted(outputs))
    # In compatibility GLSL, a sampler named texture can coexist with
    # texture2D(). Rename that sampler before lowering calls to texture().
    if "texture" in PACK_SAMPLER.findall(source):
        source = re.sub(r"\btexture\b(?!\s*\()", "cata_iris_legacy_texture", source)
    source = re.sub(r"\btexture(?:1D|2D|3D|Cube)(ProjGrad|Grad|ProjLod|Proj|Lod)?(?:ARB)?(?=\s*\()",
                    lambda match: "texture" + (match[1] or ""), source)
    for name, texture, coordinates in (("shadow2D", "texture", "vec3"),
                                       ("shadow2DProj", "textureProj", "vec4")):
        source, calls = re.subn(rf"\b{name}\b(?=\s*\()", f"cata_iris_{name}", source)
        if calls:
            declarations.append(
                f"vec4 cata_iris_{name}(sampler2DShadow tex, {coordinates} coord) "
                f"{{ return vec4(vec3({texture}(tex, coord)), 1.0); }}")
            if stage == "frag":
                declarations.append(
                    f"vec4 cata_iris_{name}(sampler2DShadow tex, {coordinates} coord, float bias) "
                    f"{{ return vec4(vec3({texture}(tex, coord, bias)), 1.0); }}")
    return insert_pack_declarations(source, declarations)


def prepare_shadow_image_stores(source, mode):
    """Separate direct, write-only image stores from a native shadow vertex stage."""
    if re.search(r"\bgl_(?:InstanceID|InstanceIndex|BaseInstance|BaseVertex|DrawID)(?:ARB)?\b", source):
        raise ValueError("Iris shadow image replay cannot reproduce draw or instance built-ins yet.")
    if any("readonly" not in match[2].split() for match in PACK_STORAGE_BUFFER.finditer(source)):
        raise ValueError("Iris shadow image replay cannot also write an SSBO.")
    images = list(PACK_STORAGE_IMAGE.finditer(source))
    if not images:
        raise ValueError("Iris shadow image replay needs a write-only image.")
    body = PACK_STORAGE_IMAGE.sub("", source)
    for declaration in images:
        _, qualifiers, kind, name = declaration.groups()
        access = qualifiers.split()
        if "writeonly" not in access or "readonly" in access:
            raise ValueError(f"Iris shadow image replay requires writeonly access to {name}.")
        symbol = re.escape(name)
        store = rf"\bimageStore\s*\(\s*{symbol}\s*,"
        uses = len(re.findall(rf"\b{symbol}\b", body))
        if len(re.findall(store, body)) != uses:
            raise ValueError(f"Iris shadow image replay requires direct imageStore calls for {name}.")
        if mode == "graphics":
            helper = f"cata_iris_discard_store_{name}"
            value = {"u": "uvec4", "i": "ivec4"}.get(kind[0], "vec4")
            source = source.replace(declaration[0], f"void {helper}(ivec{kind[-2]} p, {value} v) {{}}", 1)
            source = re.sub(store, f"{helper}(", source)
    return source


def compile_shadow_replay(args, prepared, directory):
    source = directory / "shadow-replay.glsl"
    source.write_text(prepared, encoding="utf-8")
    command = [sys.executable, str(Path(__file__).resolve()), str(source), str(args.shadow_replay_output),
               "--stage", "comp", "--auto-pack-bindings", "--reflect", "--format", args.format,
               "--native-shadow-vertices", "--shadow-image-stores", "compute", "--allow-empty-shadow-replay",
               "--glslang", args.glslang, "--spirv-val", args.spirv_val, "--spirv-cross", args.spirv_cross,
               "--dxc", args.dxc, "--fxc", args.fxc]
    for image in args.pack_image_format:
        command.extend(("--pack-image-format", image))
    if args.cache:
        command.append("--cache")
    if args.camera_relative_vertices:
        command.append("--camera-relative-vertices")
    if args.pack_archive:
        command.extend(("--pack-archive", str(args.pack_archive)))
    result = run_tool(command, check=True, stdout=subprocess.PIPE, text=True)
    print(result.stdout, end="")
    if "Iris shadow replay inactive" in result.stdout.splitlines():
        return None
    return file_sha256(args.shadow_replay_output)


def lower_shadow_replay_interface(source, prefix, uniforms):
    """Read a native indexed draw in compute with the same inputs as graphics."""
    prefix.extend(f"{kind} {name};" for name, kind in NATIVE_WATER_INPUTS.items())
    prefix.extend((
        "layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;",
        "vec4 cata_iris_replayed_position;",
        "uint cata_iris_replayed_vertex_id;",
    ))
    for (slot, block), stream in zip(SHADOW_REPLAY_BUFFERS.items(), ("vertices", "indices", "instances")):
        prefix.append(f"layout(std430, set = 3, binding = {slot}) readonly buffer {block} "
                      f"{{ uint cata_iris_replay_{stream}[]; }};")
    source = re.sub(r"\bgl_Position\b", "cata_iris_replayed_position", source)
    source = re.sub(r"\bgl_Vertex(?:ID|Index)\b", "int(cata_iris_replayed_vertex_id)", source)
    source = re.sub(r"(?m)^([ \t]*)(?:layout\s*\([^()]*\)\s*)?"
                    r"(?:(?:flat|smooth|noperspective|centroid|sample)\s+)*out\s+"
                    r"(\w+\s+\w+(?:\s*\[[^\]]*\])?\s*;)", r"\1\2", source)
    uniforms.append("cata_iris_replay_draw")
    source += "\nuniform uvec4 cata_iris_replay_draw;"
    initializers = [
        "    if (any(greaterThanEqual(gl_GlobalInvocationID.xy, cata_iris_replay_draw.yw))) return;",
        "    cata_iris_replayed_vertex_id = cata_iris_replay_indices[cata_iris_replay_draw.x + gl_GlobalInvocationID.x];",
        "    uint vertex = 12u * cata_iris_replayed_vertex_id;",
        "    uint instance = 12u * (cata_iris_replay_draw.z + gl_GlobalInvocationID.y);",
    ]
    # Native vertex and mesh_instance records each contain twelve float32 words.
    for field, stream, index, count, offset in (
        ("position", "vertices", "vertex", 3, 0), ("normal", "vertices", "vertex", 3, 3),
        ("local_uv", "vertices", "vertex", 2, 6), ("vertex_color", "vertices", "vertex", 4, 8),
        ("instance_offset", "instances", "instance", 4, 0), ("atlas_rect", "instances", "instance", 4, 4),
        ("instance_tint", "instances", "instance", 4, 8),
    ):
        words = ", ".join(f"cata_iris_replay_{stream}[{index} + {offset + component}u]"
                          for component in range(count))
        initializers.append(f"    cata_iris_{field} = uintBitsToFloat(uvec{count}({words}));")
    return source, initializers


def lower_plant_wind(source):
    # Match authored vertex hooks, independent of the archive name. This runs
    # after preprocessing, so disabled waving options stay disabled.
    def patch_function(signature, transform):
        nonlocal source
        match = re.search(signature + r"\s*\{", source)
        if not match:
            return False
        depth = 1
        for brace in re.finditer(r"[{}]", source[match.end():]):
            depth += 1 if brace.group() == "{" else -1
            if depth == 0:
                end = match.end() + brace.start()
                body = source[match.end():end]
                updated = transform(body)
                if updated != body:
                    source = source[:match.end()] + updated + source[end:]
                    return True
                return False
        return False

    def directional_gust(body):
        body, direction = re.subn(r"const\s+vec2\s+wind_dir\s*=\s*vec2\s*\(\s*cos\s*\(\s*wind_angle\s*\)\s*,\s*sin\s*\(\s*wind_angle\s*\)\s*\)\s*;",
                                  "vec2 wind_dir = cata_iris_wind_axis();", body)
        if not direction:
            return body
        return re.sub(r"return\s+wind_strength\s*\*", "return cata_iris_wind_strength() * wind_strength *", body)

    def cross_plant_wave(body):
        def replace(match):
            # A zero horizontal amplitude denotes a vertical-only effect
            # (for example a flame), not wind-driven foliage.
            return match[0] if float(match[2]) == 0 else "cata_iris_wind_wave(" + match[1] + ")"
        return re.sub(r"(\bCalcMove\s*\([^;]+?\bvec2\s*\(\s*(\d+(?:\.\d*)?)\s*,[^;]+?\)\s*\))", replace, body)

    def foliage_wave(body):
        return re.sub(r"(\bplayerPos\s*\.\s*xyz\s*\+=\s*)(wave\s*\*[^;]+);",
                      r"\1cata_iris_wind_wave(\2);", body)

    changed = patch_function(r"\bvec3\s+get_wind_displacement\s*\([^{};]+\)", directional_gust)
    if changed:
        # CDDA tests physical shelter per draw. Using the terrain lightmap
        # here would give the color and shadow passes different wind gains.
        patch_function(r"\bvec3\s+animate_vertex\s*\([^{};]+\)",
                       lambda body: re.sub(r"(\bwind_strength\s*=\s*)sqr\s*\(\s*skylight\s*\)\s*\*\s*",
                                           r"\1", body))
    changed |= patch_function(r"\bvec3\s+WavingBlocks\s*\(\s*vec3\s+position\s*,\s*int\s+blockID\s*,\s*float\s+istopv\s*\)",
                              cross_plant_wave)
    for name in ("DoWave_Foliage", "DoWave_Leaves", "DoWave"):
        changed |= patch_function(rf"\bvoid\s+{name}\s*\(\s*inout\s+vec3\s+playerPos\s*,[^{{}};]+\)",
                                  foliage_wave)
    if not changed:
        return source

    return insert_pack_declarations(source, ["""
uniform vec2 cata_iris_plant_wind;
uniform float cata_iris_plant_exposure = 1.0;
uniform float cata_iris_plant_height = 0.0;
vec2 cata_iris_wind_axis() {
    // Keep a defined direction in still air for the gentle idle motion.
    float speed = length(cata_iris_plant_wind);
    return speed > 0.0001 ? cata_iris_plant_wind / speed : vec2(1.0, 0.0);
}
float cata_iris_wind_strength() {
    float speed = clamp(length(cata_iris_plant_wind), 0.0, 2.0);
    // Exposed plants retain 6% of peak amplitude in calm weather.
    // Shelter blocks the weather-driven part, not the tiny idle motion.
    float gain = mix(0.04, mix(0.12, 2.0, speed * 0.5), cata_iris_plant_exposure);
    // Extruded pixel edges share physical vertices but not texture coordinates.
    // Use model height for closed foliage, keeping the old rule for trees.
    float rise = cata_iris_plant_height > 0.0
        ? clamp((cata_iris_position.y - 0.015) / cata_iris_plant_height, 0.0, 1.0)
        : 1.0 - cata_iris_local_uv.y;
    return gain * smoothstep(0.0, 0.65, rise);
}
vec3 cata_iris_wind_wave(vec3 wave) {
    vec2 axis = cata_iris_wind_axis();
    vec2 crosswind = vec2(-axis.y, axis.x);
    vec2 bend = axis * (wave.x + 0.35 * length(wave.xz)) + crosswind * (0.35 * wave.z);
    return cata_iris_wind_strength() * vec3(bend.x, wave.y, bend.y);
}
"""])


def shader_function(source, name):
    """Return the complete preprocessed definition, never a call or prototype."""
    match = re.search(rf"\b\w+\s+{name}\s*\([^{{}};]*\)\s*\{{", source)
    if not match:
        return None
    depth = 1
    for token in re.finditer(r"[{}]", source[match.end():]):
        depth += 1 if token[0] == "{" else -1
        if not depth:
            return source[match.start():match.end() + token.end()]
    return None


def lower_photon_cloud_weather(source):
    """Bind Photon's volumetric clouds to CDDA weather and sea-level height."""
    parameters = shader_function(source, "get_clouds_parameters")
    if parameters and "cata_iris_cloud_cover" not in source:
        begin = re.search(r"\bCloudsParameters\s+params\s*;", parameters)
        low = re.search(r"\bparams\.l0_coverage\s*=\s*clouds_l0_coverage\s*\([^;]+;", parameters)
        middle = re.search(r"\bparams\.l1_coverage\s*=\s*clouds_l1_coverage\s*\([^;]+;", parameters)
        high = re.search(r"\bparams\.cirrus_amount\s*=\s*clouds_cirrus_amount\s*\(\s*weather\s*\)\s*;",
                         parameters)
        top = re.search(r"\bparams\.cirrocumulus_amount\s*=\s*clouds_cirrocumulus_amount\s*\(\s*weather\s*\)\s*;",
                        parameters)
        if begin and low and high and top and begin.end() < low.start() < high.start() < top.start():
            weather = """
    // CDDA's cloud cover follows the current weather, while Photon adds
    // local and time-of-day variation. Use the same blend in all consumers,
    // including the low cloud coverage map and cloud shadow rendering.
    float cata_cover = smoothstep(0.0, 0.85, cata_iris_cloud_cover);
    // CDDA's cloudy weather starts at 0.7. Leave it and denser skies intact.
    float cata_clear = cata_iris_cloud_cover < 0.0 ? 0.0
                     : 1.0 - smoothstep(0.0, 0.7, cata_iris_cloud_cover);
    if (cata_iris_cloud_cover >= 0.0) {
        weather.humidity = mix(weather.humidity, mix(0.38, 0.99, cata_cover), 0.86);
    }
"""
            veil = """
    if (cata_iris_cloud_cover >= 0.0) {
        // Keep wispy upper clouds as accents instead of a white veil over
        // the three-dimensional low cumulus. Preserve pack coverage sliders.
        params.cirrus_amount *= mix(0.44, 0.20, cata_cover);
        params.cirrocumulus_amount *= mix(0.87, 0.58, cata_cover);
    }
"""
            # Photon's wind and stratus terms can create an opaque deck even
            # at zero native cloud cover. Scale both layers before computing
            # thickness and extinction so the sky and cloud shadows agree.
            layers = parameters[begin.end():top.end()]
            for match, layer, reduction in ((low, "l0", "0.10"), (middle, "l1", "0.40")):
                if match and low.start() <= match.start() < high.start():
                    layers = layers.replace(match.group(), match.group() +
                                            f"\n    params.{layer}_coverage *= 1.0 - {reduction} * cata_clear;", 1)
            lowered = parameters[:begin.end()] + weather + layers + veil + parameters[top.end():]
            source = source.replace(parameters,
                                    "uniform float cata_iris_cloud_cover = -1.0;\n" + lowered, 1)
    # Iris's native eyeAltitude is already relative to sea level (CDDA z=0).
    # Match only Photon's cloud positions that subtract Minecraft's sea level.
    # Use one origin for render, history reprojection, and shadows.
    sea = r"(?:SEA_LEVEL|[0-9]+(?:\.[0-9]*)?)"
    if (("draw_clouds" in source or "reproject_clouds" in source)
            and "clouds_cumulus_radius" in source and "clouds_cirrus_radius" in source):
        origins = (r"(?P<scale>\b(?:CLOUDS_SCALE|[0-9]+(?:\.[0-9]*)?))\s*\*\s*\(\s*"
                   r"eyeAltitude\s*-\s*" + sea + r"\s*\)(?=\s*\+\s*planet_radius\b)")
        source = re.sub(origins, r"\g<scale> * eyeAltitude", source)
    if "clouds_cumulus_top_radius" in source and "unproject_cloud_shadow_map" in source:
        origin = (r"(?P<sum>\b(?:scene_pos|ray_origin)\.y\s*\+\s*eyeAltitude)\s*-\s*"
                  + sea + r"(?=\s*\))")
        source = re.sub(origin, r"\g<sum>", source)
    return source


def lower_photon_cloud_history(source):
    """Reject covered samples before Photon reuses a checkerboard cloud pixel."""
    main = shader_function(source, "main")
    if not main or "cata_cloud_age" in main or "reproject_clouds(" not in main:
        return source
    covered = re.search(r"\bclouds_data\.y\s*=\s*0\.0+\s*;", main)
    history = re.search(r"\bvec3\s+history_data\s*=\s*texture\(\s*colortex12\s*,"
                        r"\s*(\w+\s*\*\s*taau_render_scale)\s*\)\.xyz\s*;", main)
    reject = re.search(r"\bif\s*\(\s*disocclusion\s*\)\s*\{", main)
    reuse = re.search(r"\bif\s*\(\s*offset_0\s*!=\s*offset_1\s*&&\s*!\s*disocclusion\s*\)", main)
    if not (covered and history and reject and reuse and
            covered.end() < history.start() < reject.start() < reuse.start()):
        return source
    # Terrain stores age zero. A filtered history_data.y can hide that
    # sentinel at a silhouette, so check all four taps before interpolation.
    check = f"""vec4 cata_cloud_age = textureGather(colortex12, {history[1]}, 1);
    disocclusion = disocclusion || any(lessThan(cata_cloud_age, vec4(0.5)));
    """
    return source.replace(main, main[:reject.start()] + check + main[reject.start():], 1)


def lower_photon_motion_history(source):
    """Reject unreliable Photon TAA history at fast-moving silhouettes.

    The nearest-depth dilation is useful on continuous surfaces, but a sky
    pixel beside a thin post inherits the post's motion. With no previous
    depth test it can then sample the post's old silhouette. Sky-only samples
    should reproject by rotation, not follow translation of the camera.
    Only lower the known native-resolution resolve, not TAAU or other packs.
    """
    if not re.search(r"\bconst\s+float\s+taau_render_scale\s*=\s*1(?:\.0+)?\s*;", source):
        return source
    main = shader_function(source, "main")
    if not main or "cata_motion_rejection" in main:
        return source
    # A TAAU resolve ages reconstructed samples differently even at 1x.
    if re.search(r"\bcatmull_rom_filter\s*\(\s*colortex0\b", main):
        return source
    projection = re.search(
        r"\bvec2\s+velocity\s*=\s*closest\.xy\s*-\s*"
        r"reproject_scene_space\(\s*closest_scene\s*,\s*hand\s*,\s*is_lod\s*\)\.xy\s*;\s*"
        r"vec2\s+previous_uv\s*=\s*uv\s*-\s*velocity\s*;",
        main,
    )
    finish = re.search(
        r"\bresult\s*=\s*vec4\(\s*current_color\s*,\s*pixel_age\s*\*\s*offcenter_rejection\s*\)\s*;",
        main,
    )
    blend = re.search(
        r"\bcurrent_color\s*=\s*mix\(\s*history_color\s*,\s*current_color\s*,\s*alpha\s*\)\s*;",
        main,
    )
    if not (projection and finish and blend and projection.end() < blend.start() < finish.start()):
        return source
    dh_depth = re.search(
        r"\bclosest_lod\s*=\s*get_closest_fragment\(\s*(dhDepthTex(?:0)?)\s*,\s*texel\s*\)", main
    )
    # Compare depths from the same projection and reject history at a
    # near/DH boundary when depth dilation picked the other surface.
    center = """
    float cata_center_depth = texelFetch(depthtex0, texel, 0).r;
    bool cata_center_is_sky = cata_center_depth >= 1.0 && !is_lod;
    bool cata_matching_projection = !is_lod;
    bool cata_depth_boundary = false;
    bool cata_hand = hand;
"""
    if dh_depth:
        center = f"""
    float cata_center_near = texelFetch(depthtex0, texel, 0).r;
    float cata_center_lod = texelFetch({dh_depth[1]}, texel, 0).r;
    float cata_center_depth = cata_center_near >= 1.0 && cata_center_lod < 1.0 ? cata_center_lod : cata_center_near;
    bool cata_center_uses_lod = cata_center_near >= 1.0 && cata_center_lod < 1.0;
    bool cata_center_is_sky = cata_center_near >= 1.0 && cata_center_lod >= 1.0;
    bool cata_matching_projection = cata_center_uses_lod == is_lod;
    bool cata_depth_boundary = !cata_matching_projection;
    // At the seam, dilation may have picked a neighboring near-geometry pixel.
    // Use the center DH point for both the history lookup and its depth check.
    if (cata_center_uses_lod) {{
        is_lod = true;
        closest = vec3(uv, cata_center_lod);
        closest_view = screen_to_view_space(closest, false, true);
        closest_scene = view_to_scene_space(closest_view);
    }}
    bool cata_hand = hand && !is_lod;
"""
    intro = "\n    float cata_reference_depth = closest.z;\n" + center + """
    bool cata_sky = cata_center_is_sky && closest.z >= 1.0 && !is_lod;
    vec3 cata_previous = reproject_scene_space(closest_scene, cata_hand || cata_sky, is_lod);
    vec2 velocity = closest.xy - cata_previous.xy;
    vec2 previous_uv = cata_previous.xy + (uv - closest.xy);
    float cata_motion_pixels = length(velocity * view_res);
    float cata_relative_depth_gap = (cata_center_depth - cata_reference_depth)
        / max(1.0 - cata_reference_depth, 1e-5);
    bool cata_edge = cata_depth_boundary || (cata_matching_projection && cata_relative_depth_gap > 0.12);
    // At display rate, ordinary pans and steps often move only a few
    // pixels. Reject stale detail before it can trail across a thin edge.
    float cata_motion_rejection = cata_edge
        ? smoothstep(0.35, 1.25, cata_motion_pixels)
        : smoothstep(0.75, 3.0, cata_motion_pixels);
    // A newly revealed pixel near the focus of expansion can have nearly
    // zero velocity. Include distant terrain silhouettes as well as sky.
    float cata_camera_step = length(cameraPosition - previousCameraPosition);
    if (cata_center_is_sky || cata_edge) {
        cata_motion_rejection = max(cata_motion_rejection,
                                    smoothstep(0.005, 0.035, cata_camera_step));
    }
    vec2 cata_half_texel = 0.5 / view_res;
    bool cata_in_frame = all(greaterThanEqual(previous_uv, cata_half_texel))
        && all(lessThanEqual(previous_uv, 1.0 - cata_half_texel));
"""
    uniforms = """
uniform sampler2D cata_iris_previous_scene_depth;
uniform int cata_iris_depth_history_valid;
uniform vec4 cata_iris_avatar_bounds;
uniform vec4 cata_iris_previous_avatar_bounds;
uniform ivec4 cata_iris_actor_counts;
"""
    # Standalone named vec4s are supported by the SDL3 uniform packer.
    # Match iris_actor_history_limit in the native renderer.
    actor_limit = 8
    for i in range(actor_limit):
        uniforms += f"uniform vec4 cata_iris_actor_bounds_{i};\n"
        uniforms += f"uniform vec4 cata_iris_previous_actor_bounds_{i};\n"
    if dh_depth:
        uniforms += """
uniform sampler2D cata_iris_previous_dh_depth;
"""
    else:
        intro += """
    const bool cata_center_uses_lod = false;
"""
    intro += """
    // Camera motion alone cannot identify a moving character at a fixed
    // camera. Reproject the center surface as well as the dilated lookup,
    // then compare against the actual previously visible depth.
    if (cata_iris_depth_history_valid == 0) {
        cata_motion_rejection = 1.0;
    } else if (cata_in_frame && !cata_hand) {
        float cata_center_projection_depth = cata_center_is_sky ? 1.0 : cata_center_depth;
        vec3 cata_center_scene = view_to_scene_space(screen_to_view_space(
            vec3(uv, cata_center_projection_depth), false, cata_center_uses_lod));
        vec3 cata_previous_center = reproject_scene_space(
            cata_center_scene, cata_center_is_sky, cata_center_uses_lod);
        bool cata_center_in_frame = all(greaterThanEqual(cata_previous_center.xy, cata_half_texel))
            && all(lessThanEqual(cata_previous_center.xy, 1.0 - cata_half_texel));
        if (!cata_center_in_frame) {
            cata_motion_rejection = 1.0;
        } else {
            // Validate the depth of the center and control the actual history
            // sample on revealed silhouettes where dilation chose the foreground.
            ivec2 cata_previous_texel = ivec2(cata_previous_center.xy * view_res);
            float cata_previous_near =
                texelFetch(cata_iris_previous_scene_depth, cata_previous_texel, 0).r;
            float cata_measured_depth = cata_previous_near;
            bool cata_previous_uses_lod = false;
"""
    if dh_depth:
        intro += """
            if (cata_previous_near >= 1.0) {
                cata_measured_depth = texelFetch(cata_iris_previous_dh_depth, cata_previous_texel, 0).r;
                cata_previous_uses_lod = cata_measured_depth < 1.0;
            }
"""
    intro += """
            float cata_depth_tolerance = max(2e-5, (1.0 - cata_previous_center.z) * 0.075);
            bool cata_previous_is_sky = cata_measured_depth >= 1.0;
            if (cata_previous_uses_lod != cata_center_uses_lod ||
                cata_previous_is_sky != cata_center_is_sky ||
                (!cata_center_is_sky && (cata_previous_center.z < 0.0 || cata_previous_center.z >= 1.0 ||
                 abs(cata_measured_depth - cata_previous_center.z) > cata_depth_tolerance))) {
                cata_motion_rejection = 1.0;
            }
        }
    }
"""
    intro += """
    // Depth cannot reject stale colors from alpha blending or motion parallel to
    // the camera plane. Reject history where this frame or its sample covers
    // the animated avatar, including the silhouette it has just moved out of.
    bool cata_avatar_now = all(greaterThan(uv, cata_iris_avatar_bounds.xy))
        && all(lessThan(uv, cata_iris_avatar_bounds.zw));
    bool cata_avatar_before = all(greaterThan(previous_uv, cata_iris_previous_avatar_bounds.xy))
        && all(lessThan(previous_uv, cata_iris_previous_avatar_bounds.zw));
    bool cata_actor_reject = false;
"""
    for i in range(actor_limit):
        intro += f"""
    if (!cata_actor_reject) {{
        cata_actor_reject =
            (cata_iris_actor_counts.x > {i}
                && all(greaterThan(uv, cata_iris_actor_bounds_{i}.xy))
                && all(lessThan(uv, cata_iris_actor_bounds_{i}.zw)))
            || (cata_iris_actor_counts.y > {i}
                && all(greaterThan(previous_uv, cata_iris_previous_actor_bounds_{i}.xy))
                && all(lessThan(previous_uv, cata_iris_previous_actor_bounds_{i}.zw)));
    }}
"""
    intro += """
    if (cata_avatar_now || cata_avatar_before || !cata_in_frame || cata_actor_reject || cata_motion_rejection >= 1.0) {
        result = vec4(texelFetch(colortex0, texel, 0).rgb, 1.0);
    } else {
"""
    modified = (
        main[:projection.start()] + intro
        + main[projection.end():blend.start()]
        + "alpha = mix(alpha, 1.0, cata_motion_rejection);\n    "
        + main[blend.start():finish.end()]
        + "\n    result.a = mix(result.a, 1.0, cata_motion_rejection);\n    }"
        + main[finish.end():]
    )
    return source.replace(main, uniforms + modified, 1)


def lower_photon_external_upscale(source):
    """Export sharp current-frame color for an optional external temporal pass.

    Photon composite4 stores exposure in its history attachment and feeds bloom
    in the same draw that blends TAA. Keep those outputs and skip only blending.
    Require the native-scale Photon shape: TAAU grids and other packs need their
    own integration and must not silently use this path.
    """
    if not re.search(r"\bconst\s+float\s+taau_render_scale\s*=\s*1(?:\.0+)?\s*;", source):
        return source
    definition = shader_function(source, "main")
    if not definition or "cata_iris_external_upscale" in source:
        return source
    start = re.search(
        r"\bivec2\s+texel\s*=\s*ivec2\s*\(\s*gl_FragCoord\s*\.\s*xy\s*\*\s*taau_render_scale\s*\)\s*;",
        definition,
    )
    end = re.search(
        r"\bif\s*\(\s*texel\s*==\s*ivec2\s*\(\s*0\s*\)\s*\)\s*\{\s*result\s*\.\s*a\s*=\s*exposure\s*;",
        definition,
    )
    if not start or not end or end.start() <= start.end() or not re.search(
        r"\bbloom_input\s*=\s*result\s*\.\s*rgb\s*;", definition[end.end():]
    ):
        return source
    taa = definition[start.end():end.start()]
    if not re.search(r"\bresult\s*=\s*(?:vec4\s*\(\s*current_color|texelFetch\s*\(\s*colortex0)", taa):
        return source
    body = (
        definition[:start.end()]
        + "\n    if (cata_iris_external_upscale != 0) {\n"
          "        result = vec4(texelFetch(colortex0, texel, 0).rgb, 1.0);\n"
          "    } else {\n"
        + taa
        + "    }\n    "
        + definition[end.start():]
    )
    return insert_pack_declarations(
        source.replace(definition, body, 1), ["uniform int cata_iris_external_upscale;"]
    )


def lower_photon_reflection_history(source):
    """Reject SSR history when the hit is on a newly revealed surface."""
    trace = shader_function(source, "trace_specular_ray")
    if not trace or "cata_reflection_hit_previous" in trace:
        return source
    hit = re.search(
        r"\bvec2\s+hit_uv_prev\s*=\s*reproject_scene_space\(\s*hit_pos_scene"
        r"\s*,\s*false\s*,\s*false\s*\)\.xy\s*;", trace)
    read = re.search(r"\bvec3\s+reflection\s*=\s*textureLod\(\s*colortex5"
                     r"\s*,\s*hit_uv_prev\s*,", trace)
    if not (hit and read and hit.end() < read.start() and "return sky_reflection;" in trace):
        return source
    gate = """
        vec3 cata_reflection_hit_previous = reproject_scene_space(hit_pos_scene, false, false);
        vec2 hit_uv_prev = cata_reflection_hit_previous.xy;
        ivec2 cata_reflection_extent = textureSize(cata_iris_previous_scene_depth, 0);
        vec2 cata_reflection_margin = 0.5 / vec2(cata_reflection_extent);
        if (cata_iris_depth_history_valid == 0
            || any(lessThan(hit_uv_prev, cata_reflection_margin))
            || any(greaterThan(hit_uv_prev, 1.0 - cata_reflection_margin))
            || !(cata_reflection_hit_previous.z > 0.0 && cata_reflection_hit_previous.z < 1.0)) {
            return sky_reflection;
        }
        float cata_reflection_depth = texelFetch(cata_iris_previous_scene_depth,
            ivec2(hit_uv_prev * vec2(cata_reflection_extent)), 0).r;
        float cata_reflection_tolerance = max(2e-5, (1.0 - cata_reflection_hit_previous.z) * 0.06);
        if (cata_reflection_depth >= 1.0 ||
            abs(cata_reflection_depth - cata_reflection_hit_previous.z) > cata_reflection_tolerance) {
            return sky_reflection;
        }
"""
    updated = trace[:hit.start()] + gate + trace[hit.end():]
    declarations = ""
    if not re.search(r"\buniform\s+sampler2D\s+cata_iris_previous_scene_depth\b", source):
        declarations += "uniform sampler2D cata_iris_previous_scene_depth;\n"
    if not re.search(r"\buniform\s+int\s+cata_iris_depth_history_valid\b", source):
        declarations += "uniform int cata_iris_depth_history_valid;\n"
    return source.replace(trace, declarations + updated, 1)


def lower_photon_surface_daylight(source):
    """Bounce daylight onto walls, furniture sides and ceiling undersides."""
    main = shader_function(source, "main")
    if not main or "cata_surface_bounce" in main or not shader_function(source, "get_sky_lighting"):
        return source
    diffuse = re.search(r"\bfragment_color\s*=\s*get_diffuse_lighting\s*\(\s*material\s*,"
                        r"\s*position_scene\s*,\s*normal\s*,\s*flat_normal\s*,\s*bent_normal\s*,"
                        r"\s*shadows\s*,\s*light_levels\s*,\s*ao\s*,[^;]+\)\s*;", main)
    if not diffuse or not all(re.search(rf"\b{name}\b", main) for name in
                              ("is_hand", "sun_dir", "light_color", "cloud_shadows", "NoL")):
        return source
    if not all(name in source for name in ("rcp_pi", "material.sss_amount", "material.albedo")):
        return source
    # Use the receiving side's propagated sky level, including partial sky
    # under awnings. Never use roof-top light or lamp intensity for this.
    bounce = """
        if (!is_hand && light_levels.y > 0.35 && flat_normal.y < 0.35 && NoL < 0.50) {
            float cata_facing = (1.0 - smoothstep(0.05, 0.35, flat_normal.y))
                * (1.0 - 0.35 * max(0.0, -flat_normal.y));
            float cata_surface_bounce = cata_facing
                * smoothstep(0.35, 1.0, light_levels.y) * smoothstep(0.0, 0.35, sun_dir.y)
                * (1.0 - smoothstep(0.0, 0.50, NoL)) * (1.0 - material.sss_amount);
            // Preserve contrast on pale materials while lifting dark wood and brick.
            float cata_reflectance = dot(material.albedo, vec3(0.25, 0.65, 0.10));
            float cata_fill = mix(0.45, 0.16, smoothstep(0.02, 0.18, cata_reflectance));
            fragment_color += material.albedo * light_color * (cata_fill * rcp_pi * cata_surface_bounce
                * cloud_shadows * ao * ao);
        }
"""
    return source.replace(main, main[:diffuse.end()] + bounce + main[diffuse.end():], 1)


def lower_photon_surface_ao(source):
    """Keep Photon's half-res surface occlusion stable without color history."""
    main = shader_function(source, "main")
    if not main or not re.search(r"\bconst\s+float\s+ao_render_scale\s*=\s*0?\.50*\s*;", source):
        return source
    if not re.search(r"\bcompute_(?:gtao|ssao)\s*\(", main):
        return source
    seed = (r"\bvec2\s+dither\s*=\s*vec2\(\s*"
            r"texelFetch\(\s*noisetex\s*,\s*texel\s*&\s*511\s*,\s*0\s*\)\s*\.b\s*,\s*"
            r"texelFetch\(\s*noisetex\s*,\s*\(\s*texel\s*\+\s*249\s*\)\s*&\s*511\s*,\s*0\s*\)\s*\.b\s*\)\s*;")
    phase = r"\bdither\s*=\s*r2\(\s*frameCounter\s*,\s*dither\s*\)\s*;"
    changed, nc = re.subn(seed, "vec2 dither = vec2(0.5, 0.5);", main)
    changed, np = re.subn(phase, "", changed)
    # Do not fetch history on a disocclusion outside the half-resolution
    # surface attachment. Read metadata without interpolating validity/depth.
    history = (r"vec4\s+history\s*=\s*max(?:0)?\(\s*catmull_rom_filter_fast\(\s*colortex6\s*,\s*"
               r"previous_screen_pos\.xy\s*,\s*0\.65\s*\)(?:\s*,\s*0\.0)?\s*\)\s*;\s*"
               r"vec2\s+history_data\s*=\s*max(?:0)?\(\s*texture\(\s*colortex14\s*,\s*"
               r"previous_screen_pos\.xy\s*\)\s*\.xy(?:\s*,\s*0\.0)?\s*\)\s*;\s*"
               r"if\s*\(\s*clamp(?:01)?\(\s*previous_screen_pos\.xy(?:\s*,\s*0\.0\s*,\s*1\.0)?\s*\)"
               r"\s*==\s*previous_screen_pos\.xy\s*\)\s*\{")
    stable_history = """vec2 cata_ao_extent = vec2(textureSize(colortex14, 0));
    vec2 cata_ao_half_texel = 0.5 / cata_ao_extent;
    // Half-resolution AO has its own history, independent of TAA. Once
    // reprojection moves outside a texel use the current stable samples.
    vec2 cata_ao_motion = (previous_screen_pos.xy - screen_pos.xy) * cata_ao_extent;
    if (dot(cata_ao_motion, cata_ao_motion) <= 1.0 &&
        all(greaterThanEqual(previous_screen_pos.xy, cata_ao_half_texel)) &&
        all(lessThanEqual(previous_screen_pos.xy, 1.0 - cata_ao_half_texel))) {
        vec4 history = max(catmull_rom_filter_fast(colortex6, previous_screen_pos.xy, 0.65), 0.0);
        ivec2 cata_ao_texel = ivec2(previous_screen_pos.xy * cata_ao_extent);
        vec2 history_data = max(texelFetch(colortex14, cata_ao_texel, 0).xy, 0.0);"""
    changed, nh = re.subn(history, stable_history, changed)
    if (nc, np, nh) != (1, 1, 1):
        return source
    lowered = source.replace(main, changed, 1)
    # Two rotated directions rely on temporal convergence. Evaluate at least
    # four directions at the default native preset; honor higher qualities.
    gtao = shader_function(lowered, "compute_gtao")
    if gtao:
        slices = set(re.findall(r"\bfloat\(\s*(\d+)\s*\)", gtao))
        loop = re.search(r"\bfor\s*\(\s*int i\s*=\s*0\s*;\s*i\s*<\s*([12])\s*;", gtao)
        if loop and loop[1] in slices:
            old = loop[1]
            fixed = gtao[:loop.start(1)] + "4" + gtao[loop.end(1):]
            fixed = re.sub(r"\bfloat\(\s*" + old + r"\s*\)", "float(4)", fixed)
            lowered = lowered.replace(gtao, fixed, 1)
    return lowered


def lower_photon_surface_shadows(source):
    """Keep Photon shadow sampling stable on native scene receivers.

    Match the known filter, blocker search and compare shape rather than a pack
    name. Anything with an unrecognised filter or compare stays unchanged.
    """
    filtered = shader_function(source, "get_filtered_shadows")
    if not filtered or "get_shadow_bias" not in filtered or "shadow_screen_pos" not in filtered:
        return source

    seed = (r"float\s+dither\s*=\s*texelFetch\s*\(\s*noisetex\s*,\s*"
            r"ivec2\s*\(\s*gl_FragCoord\s*\.\s*xy\s*\)\s*&\s*511\s*,\s*0\s*\)"
            r"\s*\.\s*b\s*;\s*dither\s*=\s*r1\s*\(\s*frameCounter\s*,\s*dither\s*\)\s*;")
    changed_filter, phase_count = re.subn(seed, "float dither = 0.375;", filtered)
    if phase_count != 1:
        return source

    # Each soft-shadow tap compares against the same receiver plane, not the
    # centre pixel's Z. For oblique panels that difference is large enough for
    # the surface to incorrectly shadow itself. Express the slope in the same
    # undistorted shadow clip XY space as the original tap offsets.
    receiver = """
    vec3 cata_iris_shadow_normal = mat3(shadowModelView) * flat_normal;
    vec2 cata_iris_receiver_plane = vec2(0.0);
    if (abs(cata_iris_shadow_normal.z) > 0.125) {
        float cata_iris_depth_scale = distort_shadow_space(vec3(0.0, 0.0, 1.0)).z * 0.5;
        cata_iris_receiver_plane =
            -cata_iris_shadow_normal.xy / cata_iris_shadow_normal.z
            * (shadowProjection[2].z * cata_iris_depth_scale)
            / vec2(shadowProjection[0].x, shadowProjection[1].y);
    }
    float cata_iris_receiver_bias = min(0.00025, 0.000004
        + dot(abs(cata_iris_receiver_plane), vec2(shadow_map_pixel_size)));
    """
    pcf = shader_function(source, "shadow_pcf")
    blocker = shader_function(source, "blocker_search")
    replacements = []
    if pcf:
        with_params, args_count = re.subn(
            r"(float\s+penumbra_size\s*,\s*float\s+dither)(\s*\)\s*\{)",
            r"\1, vec2 cata_iris_receiver_plane, float cata_iris_receiver_bias\2", pcf)
        adjusted, sample_count = re.subn(
            r"texture\s*\(\s*shadowtex1\s*,\s*vec3\s*\(\s*uv\s*,\s*shadow_screen_pos\s*\.\s*z\s*\)\s*\)",
            """texture(shadowtex1, vec3(uv, shadow_screen_pos.z
                + clamp(dot(cata_iris_receiver_plane, offset), -0.002, 0.002)
                - cata_iris_receiver_bias))""", with_params)
        with_call, call_count = re.subn(
            r"(penumbra_size\s*,\s*dither)(\s*\)\s*;)",
            r"\1, cata_iris_receiver_plane, cata_iris_receiver_bias\2", changed_filter)
        if (args_count, sample_count, call_count) == (1, 2, 1):
            changed_filter = with_call
            replacements.append((pcf, adjusted))
        else:
            return source
    if blocker and re.search(r"\bblocker_search\s*\(", filtered):
        with_params, args_count = re.subn(
            r"(vec3\s+scene_pos\s*,\s*float\s+dither\s*,\s*bool\s+has_sss)(\s*\)\s*\{)",
            r"\1, vec2 cata_iris_receiver_plane, float cata_iris_receiver_bias\2", blocker)
        adjusted, sample_count = re.subn(
            r"(float\s+depth\s*=\s*texelFetch\s*\(\s*shadowtex0\s*,\s*"
            r"ivec2\s*\(\s*uv\s*\*\s*shadow_map_res\s*\)\s*,\s*0\s*\)\s*\.\s*x)(\s*;)",
            r"\1 - clamp(dot(cata_iris_receiver_plane, offset), -0.002, 0.002)\2", with_params)
        adjusted, weight_count = re.subn(r"step\s*\(\s*depth\s*,\s*ref_z\s*\)",
                                        "step(depth, ref_z - cata_iris_receiver_bias)", adjusted)
        with_call, call_count = re.subn(
            r"(blocker_search\s*\(\s*scene_pos\s*,\s*dither\s*,\s*sss_amount\s*>\s*eps)(\s*\))",
            r"\1, cata_iris_receiver_plane, cata_iris_receiver_bias\2", changed_filter)
        if (args_count, sample_count, weight_count, call_count) != (1, 1, 1, 1):
            return source
        changed_filter = with_call
        replacements.append((blocker, adjusted))

    if replacements:
        changed_filter = changed_filter.replace("float dither = 0.375;", receiver + "\n    float dither = 0.375;", 1)
    for before, after in replacements:
        source = source.replace(before, after, 1)
    source = source.replace(filtered, changed_filter, 1)

    # Keep contact shadow rays deterministic too. The normal render-distance
    # path already uses the solar direction; do the same in the DH path.
    contact = shader_function(source, "get_screen_space_shadows")
    if contact:
        changed_contact, count = re.subn(seed, "float dither = 0.5;", contact)
        if count == 1:
            changed_contact = re.sub(
                r"vec2\s+hash\s*=\s*hash2\s*\(\s*gl_FragCoord\s*\.\s*xy\s*\)\s*;"
                r"\s*vec3\s+ray_dir\s*=\s*normalize\s*\(\s*view_light_dir\s*\+\s*"
                r"0\.03\s*\*\s*uniform_sphere_sample\s*\(\s*hash\s*\)\s*\)\s*;",
                "vec3 ray_dir = view_light_dir;", changed_contact, count=1)
            source = source.replace(contact, changed_contact, 1)
    return source


def lower_atlas_coverage(source):
    # Atlas coverage belongs to the host. Pack samplers and output alpha
    # may represent other data. Commit depth only after the coverage test.
    source = re.sub(r"\blayout\s*\(\s*early_fragment_tests\s*\)\s*in\s*;", "", source)
    source, entries = re.subn(r"\bvoid\s+main\s*\(", "void cata_iris_coverage_main(", source)
    if entries != 1:
        raise ValueError("Expected one shader pack fragment entry point for atlas coverage.")
    return source + """
uniform sampler2D cata_iris_coverage_atlas;
in vec2 cata_iris_coverage_uv;
void main() {
    if (cata_iris_coverage_uv.x >= 0.0 &&
        textureLod(cata_iris_coverage_atlas, cata_iris_coverage_uv, 0.0).a == 0.0) discard;
    cata_iris_coverage_main();
}
"""


def lower_pack_source(source, stage, samplers, uniforms, attributes, native_water=False, fullscreen=False, native_terrain=False,
                      native_shadow=False, image_formats=None, water_corner_lights=False,
                      shadow_image_stores=None, camera_relative_vertices=False, native_atlas_coverage=False,
                      native_dh=False):
    """Assign SDL3 registers and convert the supported compatibility vertex inputs."""
    # Legacy packs use 'sampler' as a local name. Vulkan GLSL reserves it.
    if re.search(r"\b[iu]?sampler\w+\s+sampler\b", source):
        source = re.sub(r"\bsampler\b", "cata_iris_legacy_sampler", source)
    prefix = []
    replay = shadow_image_stores == "compute"
    if stage == "vert" or replay:
        initializers = []
        if native_dh:
            source = PACK_ATTRIBUTE.sub(lambda match: "" if match[2] == "dhMaterialId" else match[0], source)
            source = re.sub(r"\bdhMaterialId\b", "int(cata_iris_material)", source)
        native_values = NATIVE_WATER_VALUES if native_water or native_terrain or native_shadow else FULLSCREEN_VALUES if fullscreen else None
        if native_dh and native_values is not None:
            color = ("(cata_iris_vertex_color * cata_iris_instance_tint * "
                     "(cata_iris_instance_offset.w == 0.0 ? vec4(textureLod(cata_iris_dh_atlas, "
                     "(cata_iris_atlas_rect.xy + cata_iris_atlas_rect.zw) * 0.5, 3.0).rgb, 1.0) : vec4(1.0)))")
            native_values = {**native_values, "vaColor": color, "gl_Color": color}
        if native_terrain:
            color = "(cata_iris_vertex_color * cata_iris_instance_tint * vec4(vec3(cata_iris_tint_gain), 1.0))"
            native_values = {**native_values, "vaColor": color, "gl_Color": color}
        if camera_relative_vertices:
            native_values = {**native_values, "gl_Vertex": (
                "vec4(cata_iris_position + cata_iris_instance_offset.xyz + cata_iris_anchor "
                "- cata_iris_camera_offset, 1.0)"
            )}
        if shadow_image_stores and re.search(r"\bat_midBlock\b", PACK_ATTRIBUTE.sub("", source)):
            local_vertex = "cata_iris_position + cata_iris_instance_offset.xyz + cata_iris_anchor"
            if camera_relative_vertices:
                local_vertex += " - cata_iris_camera_offset"
            grid_vertex = f"({local_vertex} + fract(cameraPosition))"
            native_values = {**native_values, "at_midBlock": (
                f"(floor({grid_vertex} - 0.001 * cata_iris_normal) + 0.5 - {grid_vertex}) * 64.0"
            )}
            if "cameraPosition" not in uniforms:
                source += "\nuniform vec3 cameraPosition;"
                uniforms = [*uniforms, "cameraPosition"]
        if fullscreen:
            prefix.append("vec2 cata_iris_quad;")
            initializers.append("    cata_iris_quad = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);")
            source = re.sub(r"\bftransform\s*\(\s*\)",
                            "vec4(cata_iris_quad * 2.0 - 1.0, 0.0, 1.0)", source)
        if shadow_image_stores == "graphics":
            source = re.sub(r"\bgl_VertexID\b", "gl_VertexIndex", source)
        # Atlas coordinates are supplied directly by the draw, in texture space.
        source = re.sub(r"\bgl_TextureMatrix\s*\[\s*0\s*\]", "mat4(1.0)", source)
        if fullscreen:
            source = re.sub(r"\bgl_TextureMatrix\s*\[\s*[12]\s*\]", "mat4(1.0)", source)
        elif native_water or native_terrain or native_shadow:
            lightmap_matrix = ("mat4(vec4(1.0/256.0,0,0,0),vec4(0,1.0/256.0,0,0),"
                               "vec4(0,0,1.0/256.0,0),vec4(1.0/32.0,1.0/32.0,0,1))")
            source = re.sub(r"\bgl_TextureMatrix\s*\[\s*[12]\s*\]", lightmap_matrix, source)
        matrix_prefix = "shadow" if native_shadow else "gbuffer"
        if native_water or native_terrain or native_shadow:
            source = re.sub(r"\bftransform\s*\(\s*\)",
                            f"({matrix_prefix}Projection * {matrix_prefix}ModelView * gl_Vertex)", source)
        if fullscreen:
            # The compatibility modelview/projection maps the normalized screen
            # quad to clip space. Explicit gbuffer matrices still describe the
            # scene camera, including in these fullscreen shaders.
            projection = "mat4(vec4(2,0,0,0),vec4(0,2,0,0),vec4(0,0,1,0),vec4(-1,-1,0,1))"
            inverse = "mat4(vec4(.5,0,0,0),vec4(0,.5,0,0),vec4(0,0,1,0),vec4(.5,.5,0,1))"
            matrices = {
                "gl_ModelViewMatrix": "mat4(1.0)", "gl_ModelViewMatrixInverse": "mat4(1.0)",
                "gl_ProjectionMatrix": projection, "gl_ProjectionMatrixInverse": inverse,
                "gl_ModelViewProjectionMatrix": projection, "gl_NormalMatrix": "mat3(1.0)",
            }
        else:
            matrices = {
                "gl_ModelViewMatrix": matrix_prefix + "ModelView",
                "gl_ProjectionMatrix": matrix_prefix + "Projection",
                "gl_ModelViewMatrixInverse": matrix_prefix + "ModelViewInverse",
                "gl_ProjectionMatrixInverse": matrix_prefix + "ProjectionInverse",
                "gl_ModelViewProjectionMatrix": f"({matrix_prefix}Projection * {matrix_prefix}ModelView)",
                "gl_NormalMatrix": f"transpose(mat3({matrix_prefix}ModelViewInverse))",
            }
        for old, replacement in matrices.items():
            source = re.sub(rf"\b{old}\b", replacement, source)
        for suffix in ("Projection", "ModelView", "ModelViewInverse", "ProjectionInverse"):
            field = matrix_prefix + suffix
            if re.search(rf"\b{field}\b", source) and field not in uniforms:
                source += f"\nuniform mat4 {field};"
                uniforms = [*uniforms, field]
        inputs = {name: index for index, name in enumerate(attributes)}
        if len(inputs) != len(attributes):
            raise ValueError("A shader pack vertex attribute appears more than once in the binding list.")
        declared_inputs = set()

        def vertex_input(kind, name):
            lowered = f"cata_iris_{name[3:]}" if name in LEGACY_VERTEX_ATTRIBUTES else name
            if native_values is not None:
                if name not in native_values:
                    raise ValueError(f"Iris vertex mode cannot supply attribute {name}.")
                value = native_values[name]
                if name == "at_tangent" and replay:
                    value = "cata_iris_surface_tangent(cata_iris_normal, cata_iris_atlas_rect, 0u)"
                if name == "mc_Entity":
                    if native_shadow:
                        value = "vec4(cata_iris_material, cata_iris_render_type, 0, 0)"
                    elif water_corner_lights:
                        value = "vec4(cata_iris_material, 1, 0, 0)"
                    if kind in ("vec2", "vec3"):
                        value = f"({value}).{'xy' if kind == 'vec2' else 'xyz'}"
                if name == "mc_midTexCoord" and kind in ("vec3", "vec4"):
                    value = f"{kind}({value}, {'0, 1' if kind == 'vec4' else '0'})"
                initializers.append(f"    {lowered} = {value};")
                return f"{kind} {lowered};"
            if name not in inputs:
                raise ValueError(f"Shader pack vertex attribute {name} has no SDL3 input location.")
            declared_inputs.add(name)
            return f"layout(location = {inputs[name]}) in {kind} {lowered};"

        attributes_only = PACK_ATTRIBUTE.sub("", source) if native_values is not None else source

        def lower_attribute(match):
            kind, name = match.groups()
            # Some packs declare optional attributes in every variant. Require a
            # binding only if the preprocessed variant can actually reference it.
            if (native_values is not None and (name not in native_values or name == "at_tangent") and
                    not re.search(rf"\b{re.escape(name)}\b", attributes_only)):
                return ""
            return vertex_input(kind, name)

        source = PACK_ATTRIBUTE.sub(lower_attribute, source)
        for name, kind in LEGACY_VERTEX_ATTRIBUTES.items():
            if re.search(rf"\b{name}\b", source):
                prefix.append(vertex_input(kind, name))
                source = re.sub(rf"\b{name}\b", f"cata_iris_{name[3:]}", source)
        if native_water or native_terrain or native_shadow:
            if native_atlas_coverage:
                prefix.append("out vec2 cata_iris_coverage_uv;")
                # Positive native material modes use solid vertex colors.
                initializers.append("    cata_iris_coverage_uv = cata_iris_instance_offset.w > 0.0 ? vec2(-1.0) : "
                                    f"({NATIVE_WATER_VALUES['gl_MultiTexCoord0']}).xy;")
            needs_tangent = any("cata_iris_surface_tangent(" in line for line in initializers)
            if replay:
                source, load_vertices = lower_shadow_replay_interface(source, prefix, uniforms)
                initializers[0:0] = load_vertices
            else:
                mesh_inputs = NATIVE_TERRAIN_INPUTS if native_terrain else NATIVE_WATER_INPUTS
                prefix.extend(f"layout(location = {location}) in {kind} {name};"
                              for location, (name, kind) in enumerate(mesh_inputs.items())
                              if name != "cata_iris_tangent" or needs_tangent)
            if needs_tangent:
                prefix.append("""vec4 cata_iris_surface_tangent(vec3 normal, vec4 atlas_rect, uint packed) {
    vec4 basis = unpackSnorm4x8(packed);
    if (packed == 0u) {
        // Untextured or degenerate faces have no UV derivative.
        basis = vec4(abs(normal.x) > 0.9 ? vec3(0, 0, 1) : vec3(1, 0, 0), 1);
    }
    vec3 tangent = normalize(basis.xyz - normal * dot(normal, basis.xyz));
    vec2 orientation = mix(vec2(1), vec2(-1), lessThan(atlas_rect.zw, atlas_rect.xy));
    return vec4(tangent * orientation.x, basis.w * orientation.x * orientation.y);
}""")
            mesh_uniforms = dict(NATIVE_WATER_UNIFORMS)
            if camera_relative_vertices:
                mesh_uniforms["cata_iris_camera_offset"] = "vec3"
            if native_shadow and any("cata_iris_render_type" in line for line in initializers):
                mesh_uniforms["cata_iris_render_type"] = "float"
            if native_terrain:
                del mesh_uniforms["cata_iris_lightmap"]
                mesh_uniforms["cata_iris_surface_mode"] = "uint"
                prefix.append("vec2 cata_iris_lightmap;")
                prefix.append("float cata_iris_tint_gain;")
                # Opaque wall cells have no propagated sky light. Use the
                # adjacent air cell selected by the world-space face normal.
                # Keep the ordinary terrain/entity light encoding unchanged.
                initializers[0:0] = [
                    "    uint pending_light = cata_iris_terrain_light.x & 255u;",
                    "    uint surface_kind = cata_iris_surface_mode & 3u;",
                    "    uint cata_iris_gain = surface_kind == 0u ? cata_iris_terrain_light.x >> 8u : ((cata_iris_surface_mode & 4u) != 0u ? 4600u : 0u);",
                    "    vec2 cata_iris_surface_light = vec2(pending_light & 15u, pending_light >> 4u);",
                    "    vec3 n = cata_iris_normal;",
                    "    vec3 a = abs(n);",
                    "    if (surface_kind == 1u) {",
                    "        bool down = a.y >= max(a.x, a.z) && n.y < 0.0;",
                    "        uint samples = down ? cata_iris_terrain_light.y : cata_iris_terrain_light.x;",
                    # Use physical X/Z rather than atlas UVs: the underside reverses UV winding.
                    "        vec2 local = clamp(cata_iris_position.xz + vec2(0.5), vec2(0.0), vec2(1.0));",
                    "        vec4 weights = vec4((1.0 - local.x) * (1.0 - local.y), local.x * (1.0 - local.y),",
                    "                            (1.0 - local.x) * local.y, local.x * local.y);",
                    "        cata_iris_surface_light = vec2(0.0);",
                    "        for (int corner = 0; corner < 4; ++corner) {",
                    "            uint pair_light = (samples >> (8u * uint(corner))) & 255u;",
                    "            cata_iris_surface_light += weights[corner] * vec2(pair_light & 15u, pair_light >> 4u);",
                    "        }",
                    "    } else if (surface_kind == 2u) {",
                    "        vec3 weight = a * a;",
                    "        float total = max(dot(weight, vec3(1.0)), 0.0001);",
                    "        uvec3 faces = uvec3(n.x > 0.0 ? 0u : 1u, n.y > 0.0 ? 4u : 5u, n.z > 0.0 ? 2u : 3u);",
                    "        cata_iris_surface_light = vec2(0.0);",
                    "        for (int axis = 0; axis < 3; ++axis) {",
                    "            uint face = faces[axis];",
                    "            uint pair_light = face < 4u ? (cata_iris_terrain_light.x >> (8u * face)) & 255u",
                    "                                        : (cata_iris_terrain_light.y >> (8u * (face - 4u))) & 255u;",
                    "            vec2 value = vec2(pair_light & 15u, pair_light >> 4u);",
                    "            if (face < 4u) {",
                    "                uint natural_slope = (cata_iris_terrain_light.y >> (16u + 2u * face)) & 3u;",
                    "                uint lamp_slope = (cata_iris_terrain_light.y >> (24u + 2u * face)) & 3u;",
                    "                float tangent = clamp(face < 2u ? cata_iris_position.z : cata_iris_position.x, -0.5, 0.5);",
                    "                vec2 slope = vec2(lamp_slope == 1u ? 4.0 : lamp_slope == 2u ? -4.0 : 0.0,",
                    "                                  natural_slope == 1u ? 4.0 : natural_slope == 2u ? -4.0 : 0.0);",
                    "                value = clamp(value + tangent * slope, vec2(0.0), vec2(15.0));",
                    "            }",
                    "            cata_iris_surface_light += (weight[axis] / total) * value;",
                    "        }",
                    "    }",
                    "    cata_iris_lightmap = 16.0 * cata_iris_surface_light;",
                    "    if (surface_kind == 0u && (cata_iris_terrain_light.x & 0x20000000u) != 0u) {",
                    "        uint feet = (cata_iris_terrain_light.x >> 8u) & 255u;",
                    "        uint head = (cata_iris_terrain_light.x >> 16u) & 255u;",
                    "        float height = max(float((cata_iris_terrain_light.x >> 24u) & 31u) * 0.125, 0.125);",
                    "        float y = clamp((cata_iris_position.y - uintBitsToFloat(cata_iris_terrain_light.y)) / height, 0.0, 1.0);",
                    "        vec2 low = 16.0 * vec2(feet & 15u, feet >> 4u);",
                    "        vec2 high = 16.0 * vec2(head & 15u, head >> 4u);",
                    "        cata_iris_lightmap = y < 0.5 ? mix(low, cata_iris_lightmap, y * 2.0) : mix(cata_iris_lightmap, high, y * 2.0 - 1.0);",
                    "        cata_iris_gain = 0u;",
                    "    }",
                    "    cata_iris_tint_gain = 1.0 + float(cata_iris_gain) / 4096.0;",
                ]
            elif water_corner_lights:
                del mesh_uniforms["cata_iris_lightmap"]
                mesh_uniforms["cata_iris_water_lights"] = "uint"
                prefix.append("vec2 cata_iris_lightmap;")
                initializers[0:0] = [
                    "    uint cata_iris_corner = uint(cata_iris_local_uv.x > .5) | "
                    "(uint(cata_iris_local_uv.y > .5) << 1u);",
                    "    uint cata_iris_corner_light = cata_iris_water_lights >> (8u * cata_iris_corner);",
                    "    cata_iris_lightmap = 16.0 * vec2(cata_iris_corner_light & 15u, "
                    "(cata_iris_corner_light >> 4u) & 15u);",
                ]
            uniforms = [*uniforms, *mesh_uniforms]
            source += "\n" + "\n".join(f"uniform {kind} {name};"
                                      for name, kind in mesh_uniforms.items())
        else:
            if missing := inputs.keys() - declared_inputs:
                raise ValueError(f"Missing vertex attributes: {', '.join(sorted(missing))}.")
        source, entries = re.subn(r"\bvoid\s+main\s*\(", "void cata_iris_main(", source)
        if entries != 1:
            raise ValueError("Expected one shader pack vertex entry point.")
        source += "\nvoid main() {\n" + "\n".join(initializers)
        source += "\n    cata_iris_main();\n"
        if fullscreen or (camera_relative_vertices and not replay):
            source += "    gl_Position.y = -gl_Position.y;\n"
        if not replay:
            source += "    gl_Position.z = 0.5 * (gl_Position.z + gl_Position.w);\n"
        source += "}\n"

    texture_set = 2 if stage == "frag" else 0
    def bind_storage_buffer(match):
        clauses, qualifiers, name = match.groups()
        parts = [part.strip() for part in clauses.split(",")]
        packing = [part for part in parts if part in ("std430", "std140")]
        bindings = [re.fullmatch(r"binding\s*=\s*(\d+)", part) for part in parts]
        bindings = [int(binding[1]) for binding in bindings if binding]
        if len(parts) != 2 or len(packing) != 1 or len(bindings) != 1 or bindings[0] > 8:
            raise ValueError(f"Invalid Iris SSBO layout or index for {name}.")
        return f"layout({packing[0]}, set = 3, binding = {bindings[0]}) {qualifiers}buffer {name} {{"

    source = PACK_STORAGE_BUFFER.sub(bind_storage_buffer, source)
    if stage == "comp":
        image_slot = 0
        read_slot = len(samplers)

        def bind_image(match):
            nonlocal image_slot, read_slot
            layout, qualifiers, image_type, name = match.groups()
            clauses = [clause.strip() for clause in layout.split(",")] if layout else []
            formats = [clause for clause in clauses if not re.fullmatch(r"binding\s*=\s*\d+", clause)]
            if len(formats) > 1 or any(not re.fullmatch(r"\w+", part) for part in formats) or len(clauses) > 2:
                raise ValueError(f"Unsupported Iris compute image layout for {name}: {layout}.")
            declared_format = (image_formats or {}).get(name)
            if formats and declared_format and formats[0] != declared_format:
                raise ValueError(f"Iris compute image {name} disagrees with its shaders.properties format.")
            image_format = formats[0] if formats else declared_format
            if not image_format:
                raise ValueError(f"Missing Iris compute image format for {name}.")
            qualifiers = qualifiers.split()
            if qualifiers.count("uniform") != 1 or ("readonly" in qualifiers and "writeonly" in qualifiers):
                raise ValueError(f"Invalid Iris compute image access for {name}.")
            if "readonly" in qualifiers:
                group, slot = 0, read_slot
                read_slot += 1
            else:
                group, slot = 1, image_slot
                image_slot += 1
            return (f"layout({image_format}, set = {group}, binding = {slot}) "
                    f"{' '.join(qualifiers)} {image_type} {name};")

        source = PACK_STORAGE_IMAGE.sub(bind_image, source)
    bindings = {name: index for index, name in enumerate(samplers)}
    if len(bindings) != len(samplers):
        raise ValueError("A shader pack sampler appears more than once in the binding list.")
    declared = set()

    def bind(match):
        name = match.group(1)
        if name not in bindings:
            raise ValueError(f"Shader pack sampler {name} has no SDL3 {stage} binding.")
        declared.add(name)
        return f"layout(set = {texture_set}, binding = {bindings[name]}) " + match.group().lstrip()

    source = PACK_SAMPLER.sub(bind, source)
    if missing := bindings.keys() - declared:
        raise ValueError(f"Missing supported standalone sampler declaration: {', '.join(sorted(missing))}.")
    fields = {}

    def collect_uniform(match):
        kind, name, _ = match.groups()
        if name not in uniforms:
            raise ValueError(f"Shader pack uniform {name} has no SDL3 frame binding.")
        fields[name] = kind
        return ""

    source = PACK_UNIFORM.sub(collect_uniform, source)
    if len(set(uniforms)) != len(uniforms):
        raise ValueError("A shader pack uniform appears more than once in the binding list.")
    if missing := set(uniforms) - fields.keys():
        raise ValueError(f"Missing standalone uniform declaration: {', '.join(sorted(missing))}.")
    version = "#version 450"
    if fields:
        constants = "\n".join(f"    {fields[name]} {name};" for name in uniforms)
        frame_set = 2 if stage == "comp" else texture_set + 1
        prefix.append(f"layout(set = {frame_set}, binding = 0, std140) uniform CataIrisFrame {{\n{constants}\n}};")
    source = insert_pack_declarations(source, prefix)
    return re.sub(r"^#version[ \t]+\d+(?:[ \t]+(?:compatibility|core))?[ \t]*$",
                  version, source, count=1, flags=re.MULTILINE)


def uniform_defaults(prepared):
    defaults = {}
    for kind, name, initializer in PACK_UNIFORM.findall(prepared):
        if not initializer:
            continue
        value = initializer.strip()
        if kind == "bool" and value in ("true", "false"):
            defaults[name] = int(value == "true")
        elif kind == "float" and re.fullmatch(r"[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?[fF]?", value):
            defaults[name] = float(value.rstrip("fF"))
        elif kind in ("int", "uint") and re.fullmatch(r"[+-]?\d+[uU]?", value):
            defaults[name] = int(value.rstrip("uU"))
        else:
            raise ValueError(f"Unsupported initializer for pack uniform {name}: {kind} {value}.")
    return defaults


def varying_interface(reflection, direction, prepared):
    explicit = {name for qualifier, name in EXPLICIT_VARYING_LOCATION.findall(prepared)
                if qualifier == direction}
    types = reflection.get("types", {})

    def shape(entry):
        kind = entry["type"]
        members = types.get(kind, {}).get("members")
        return [kind if members is None else [[member["name"], shape(member)] for member in members],
                entry.get("array", [])]

    return [{"name": entry["name"], "location": entry["location"], "shape": shape(entry),
             "explicit": entry["name"] in explicit}
            for entry in reflection.get("inputs" if direction == "in" else "outputs", [])]


def replace_spirv_input_locations(spirv, moves):
    if not moves:
        return
    data = spirv.read_bytes()
    words = list(struct.unpack(f"<{len(data) // 4}I", data))
    # SPIR-V uses word-count/opcode pairs after its five-word header.
    op_variable, op_decorate, storage_input, decoration_location = 59, 71, 1, 30
    inputs = set()
    locations = []
    offset = 5
    while offset < len(words):
        count, opcode = words[offset] >> 16, words[offset] & 0xffff
        if not count or offset + count > len(words):
            raise ValueError("Invalid SPIR-V instruction size during varying linkage.")
        if opcode == op_variable and count >= 4 and words[offset + 3] == storage_input:
            inputs.add(words[offset + 2])
        elif opcode == op_decorate and count == 4 and words[offset + 2] == decoration_location:
            locations.append((words[offset + 1], offset + 3))
        offset += count
    changed = set()
    for target, index in locations:
        start = words[index]
        if target in inputs and start in moves:
            words[index] = moves[start]
            changed.add(start)
    if changed != moves.keys():
        raise ValueError("Cannot relocate an Iris fragment interface block member.")
    spirv.write_bytes(struct.pack(f"<{len(words)}I", *words))


def compact_spirv_samplers(spirv, textures, sampler_set):
    if any(entry["set"] != sampler_set or "array" in entry for entry in textures):
        raise ValueError("Cannot compact Iris sampler arrays or unrelated descriptor sets.")
    ordered = sorted(textures, key=lambda entry: entry["binding"])
    slots = {entry["binding"]: dense for dense, entry in enumerate(ordered)}
    if len(slots) != len(ordered):
        raise ValueError("Duplicate Iris sampler bindings.")
    data = spirv.read_bytes()
    words = list(struct.unpack(f"<{len(data) // 4}I", data))
    op_decorate, decoration_binding, decoration_set = 71, 33, 34
    sets, bindings = {}, {}
    offset = 5
    while offset < len(words):
        count, opcode = words[offset] >> 16, words[offset] & 0xffff
        if not count or offset + count > len(words):
            raise ValueError("Invalid SPIR-V instruction size during sampler compaction.")
        if opcode == op_decorate and count == 4:
            target, decoration = words[offset + 1:offset + 3]
            if decoration == decoration_set:
                sets[target] = words[offset + 3]
            elif decoration == decoration_binding:
                bindings[target] = offset + 3
        offset += count
    changed = set()
    for target, index in bindings.items():
        original = words[index]
        if sets.get(target) == sampler_set and original in slots:
            words[index] = slots[original]
            changed.add(original)
    if changed != slots.keys():
        raise ValueError("Cannot relocate an Iris sampler descriptor.")
    spirv.write_bytes(struct.pack(f"<{len(words)}I", *words))
    for entry in ordered:
        entry["binding"] = slots[entry["binding"]]


def repair_inlined_image_load_types(spirv):
    """Retain the concrete format when GLSLang inlines an unformatted image argument."""
    data = spirv.read_bytes()
    words = list(struct.unpack(f"<{len(data) // 4}I", data))
    type_image, type_pointer, variable, load = 25, 32, 59, 61
    uniform_constant = 0
    image_types = {}
    pointers = {}
    uniforms = {}
    changed = False
    offset = 5
    while offset < len(words):
        count, opcode = words[offset] >> 16, words[offset] & 0xffff
        if not count or offset + count > len(words):
            raise ValueError("Invalid SPIR-V instruction size during image type repair.")
        operands = words[offset + 1:offset + count]
        if opcode == type_image:
            image_types[operands[0]] = operands[1:]
        elif opcode == type_pointer and operands[1] == uniform_constant:
            pointers[operands[0]] = operands[2]
        elif opcode == variable and operands[2] == uniform_constant and operands[0] in pointers:
            uniforms[operands[1]] = pointers[operands[0]]
        elif opcode == load and operands[2] in uniforms:
            source_type = operands[0]
            target_type = uniforms[operands[2]]
            if source_type != target_type and source_type in image_types and target_type in image_types:
                source = image_types[source_type]
                target = image_types[target_type]
                # OpTypeImage operand 6 is the format. All other properties
                # must already match the original storage image.
                if source[5:7] == [2, 0] and target[6] != 0 and source[:6] == target[:6] and source[7:] == target[7:]:
                    words[offset + 1] = target_type
                    changed = True
        offset += count
    if changed:
        spirv.write_bytes(struct.pack(f"<{len(words)}I", *words))


def link_fragment_varyings(spirv, reflection, prepared, vertex_outputs):
    by_name = {entry["name"]: entry for entry in vertex_outputs}
    by_slot = {entry["location"]: entry for entry in vertex_outputs if entry["explicit"]}
    moves = {}
    used = set()
    for fragment in varying_interface(reflection, "in", prepared):
        vertex = by_name.get(fragment["name"])
        if fragment["explicit"]:
            vertex = by_slot.get(fragment["location"], vertex)
        if vertex is None:
            raise ValueError(f"Iris fragment input {fragment['name']} has no vertex output.")
        if fragment["shape"] != vertex["shape"]:
            raise ValueError(f"Iris varying types differ for {fragment['name']}.")
        start, end = fragment["location"], vertex["location"]
        if fragment["explicit"] and start != end:
            raise ValueError(f"Iris explicit fragment location disagrees for {fragment['name']}.")
        if end in used:
            raise ValueError(f"Multiple Iris fragment inputs select vertex location {end}.")
        used.add(end)
        if start != end:
            moves[start] = end
    replace_spirv_input_locations(spirv, moves)
    for entry in reflection.get("inputs", []):
        entry["location"] = moves.get(entry["location"], entry["location"])


def hlsl_stage_signature(source, direction):
    return re.search(rf"\bstruct\s+SPIRV_Cross_{direction}\s*\{{\s*(.*?)\s*\}};",
                     source, re.DOTALL)


def link_hlsl_input_signature(source, vertex_signature):
    signature = hlsl_stage_signature(source, "Input")
    if signature is None:
        return source
    inputs = {}
    for line in signature[1].splitlines():
        declaration = HLSL_SIGNATURE_FIELD.fullmatch(line.strip())
        if declaration is None:
            raise ValueError(f"Unsupported Iris HLSL input signature field: {line.strip()}")
        inputs[declaration["semantic"].upper()] = line.strip()
    if not any(semantic.startswith("TEXCOORD") for semantic in inputs):
        return source
    ordered = []
    for index, line in enumerate(vertex_signature):
        declaration = HLSL_SIGNATURE_FIELD.fullmatch(line)
        if declaration is None:
            raise ValueError(f"Unsupported Iris HLSL vertex output field: {line}")
        semantic = declaration["semantic"].upper()
        if semantic in inputs:
            ordered.append(inputs.pop(semantic))
        elif semantic.startswith("TEXCOORD") or semantic == "SV_POSITION":
            name = f"cata_iris_unused_input_{index}"
            while re.search(rf"\b{name}\b", signature[1]):
                name += "_"
            ordered.append(f"{declaration['type']}{name}{declaration['array']} : {declaration['semantic']};")
    ordered.extend(inputs.values())
    body = "\n    ".join(ordered)
    return source[:signature.start(1)] + body + source[signature.end(1):]


def reflect_pack_layout(reflection, stage, attributes, replay=False):
    sampler_set = 2 if stage == "frag" else 0
    textures = sorted(reflection.get("textures", []), key=lambda texture: texture["binding"])
    if any(texture["set"] != sampler_set or texture["binding"] != slot or "array" in texture
           for slot, texture in enumerate(textures)):
        raise ValueError("Shader pack reflection requires contiguous, non-array sampler bindings.")
    for key in ("separate_images", "separate_samplers", "push_constants", "subpass_inputs"):
        if reflection.get(key):
            raise ValueError(f"Unsupported shader pack reflection resource: {key}.")
    reflected_images = reflection.get("images", [])
    if any(stage != "comp" or not re.fullmatch(r"[iu]?image[23]D", image["type"]) or
           "array" in image or not image.get("format") for image in reflected_images):
        raise ValueError("Iris requires formatted 2D or 3D compute images.")
    readonly_images = sorted((image for image in reflected_images if image.get("readonly")),
                             key=lambda image: image["binding"])
    images = sorted((image for image in reflected_images if not image.get("readonly")),
                    key=lambda image: image["binding"])
    if (any(image["set"] != 1 or image["binding"] != slot for slot, image in enumerate(images)) or
            any(image["set"] != 0 or image["binding"] != slot
                for slot, image in enumerate(readonly_images, len(textures)))):
        raise ValueError("Iris requires contiguous compute image slots in each access group.")
    blocks = reflection.get("ubos", [])
    frame_set = 2 if stage == "comp" else sampler_set + 1
    if len(blocks) > 1 or any(block["name"] != "CataIrisFrame" or block["set"] != frame_set or
                              block["binding"] != 0 or "array" in block for block in blocks):
        raise ValueError("Shader pack reflection requires the generated frame block at slot zero.")
    frame = None
    if blocks:
        block = blocks[0]
        frame = {"size": (block["block_size"] + 15) // 16 * 16,
                 "members": reflection["types"][block["type"]]["members"]}
    inputs = reflection.get("inputs", [])
    if stage == "vert":
        if any(not 0 <= entry.get("location", -1) < len(attributes) for entry in inputs):
            raise ValueError("Shader pack reflection found an undeclared vertex input location.")
        inputs = [{**entry, "name": attributes[entry["location"]]} for entry in inputs]
    layout = {
        "version": 1,
        "stage": stage,
        "samplers": [{"name": texture["name"], "type": texture["type"], "slot": texture["binding"]}
                     for texture in textures],
        "frame": frame,
        "inputs": sorted(inputs, key=lambda entry: entry["location"]),
        "outputs": sorted(reflection.get("outputs", []), key=lambda entry: entry["location"]),
    }
    storage = sorted(reflection.get("ssbos", []), key=lambda buffer: buffer["binding"])
    replay_slots = SHADOW_REPLAY_BUFFERS if replay else {}
    native = [buffer for buffer in storage if buffer["binding"] in replay_slots]
    if replay:
        if any(not buffer.get("readonly") or buffer["name"] != replay_slots[buffer["binding"]]
               for buffer in native) or not images:
            raise ValueError("Iris shadow replay requires bounded vertex reads and a writable image.")
        layout["shadow_replay_buffers"] = [buffer["binding"] for buffer in native]
    if any(buffer["set"] != 3 or "array" in buffer or
           not (0 <= buffer["binding"] <= 8 or buffer["binding"] in replay_slots) for buffer in storage):
        raise ValueError("Invalid Iris SSBO binding. Use a scalar block with an explicit index from zero to eight.")
    if len({buffer["binding"] for buffer in storage}) != len(storage):
        raise ValueError("Iris SSBO indices must be unique within a stage.")
    if stage != "comp" and any(not buffer.get("readonly") for buffer in storage):
        raise ValueError("SDL3 GPU supports SSBO writes only in compute stages.")
    pack_buffers = [buffer for buffer in storage if buffer["binding"] not in replay_slots]
    if pack_buffers:
        layout["storage_buffers"] = [
            {"index": buffer["binding"], "readonly": bool(buffer.get("readonly")),
             "minimum_size": buffer["block_size"]}
            for buffer in pack_buffers
        ]
    if stage == "comp":
        layout["samplers"].extend(
            {"name": image["name"], "type": image["type"].replace("image", "sampler", 1),
             "slot": image["binding"], "readonly_texture": True, "image_format": image["format"]}
            for image in readonly_images
        )
        entry, = reflection["entryPoints"]
        threads = entry.get("workgroup_size")
        if (entry["mode"] != "comp" or not threads or any(n <= 0 for n in threads) or
                any(entry.get("workgroup_size_is_spec_constant_id", []))):
            raise ValueError("Iris compute requires a fixed local workgroup size.")
        layout["threads"] = threads
        layout["write_images"] = [
            {"name": image["name"], "format": image["format"], "read_write": not image.get("writeonly"),
             "dimensions": int(image["type"][-2])}
            for image in images
        ]
    return layout


def read_compute_dispatch(source):
    fixed = FIXED_WORK_GROUPS.findall(source)
    relative = RELATIVE_WORK_GROUPS.findall(source)
    declarations = re.findall(r"\bconst\s+\w+\s+(?:workGroups|workGroupsRender)\b", source)
    if len(declarations) != len(fixed) + len(relative) or len(declarations) > 1:
        raise ValueError("Invalid or conflicting Iris compute work group declarations.")
    if fixed:
        groups = [int(n) for n in fixed[0] if n]
        if len(groups) == 1:
            groups *= 3
        if any(not 1 <= n <= 65535 for n in groups):
            raise ValueError("Iris compute workGroups exceed the dispatch limits.")
        return {"groups": groups}
    scale = [float(n.rstrip("fF")) for n in relative[0] if n] if relative else [1.0, 1.0]
    if len(scale) == 1:
        scale *= 2
    if any(not math.isfinite(n) or n <= 0 for n in scale):
        raise ValueError("Invalid Iris workGroupsRender scale.")
    return {"render_scale": scale}


def bind_storage_buffer_registers(hlsl, layout):
    slots = {}
    next_read = len(layout["samplers"])
    next_write = len(layout.get("write_images", []))
    for buffer in layout.get("storage_buffers", []):
        key = ("t" if buffer["readonly"] else "u", buffer["index"])
        if buffer["readonly"]:
            slots[key] = (next_read, 2 if layout["stage"] == "frag" else 0)
            next_read += 1
        else:
            slots[key] = (next_write, 1)
            next_write += 1
    for binding in layout.get("shadow_replay_buffers", []):
        slots[("t", binding)] = (next_read, 0)
        next_read += 1
    bound = set()

    def replace(match):
        key = (match[1], int(match[2]))
        if key not in slots:
            raise ValueError("Unexpected Iris SSBO register in SPIRV-Cross output.")
        bound.add(key)
        register, space = slots[key]
        return f"register({key[0]}{register}, space{space})"

    hlsl = re.sub(r"register\(([tu])(\d+),\s*space3\)", replace, hlsl)
    if bound != slots.keys():
        raise ValueError("Could not bind every Iris SSBO register.")
    return hlsl


def lower_readonly_textures(hlsl, layout, sampler_limit, stage):
    """Bind integer texel reads and eligible color buffers without samplers."""
    entries = layout["samplers"]
    integer_slots = {entry["slot"] for entry in entries if re.fullmatch(r"[iu]sampler[23]D", entry["type"])}
    image_slots = {entry["slot"] for entry in entries if "image_format" in entry}
    required_storage = integer_slots | image_slots
    unsupported_integer = [entry["name"] for entry in entries
                           if entry["type"].startswith(("isampler", "usampler")) and entry["slot"] not in integer_slots]
    if unsupported_integer or (integer_slots and stage == "vert"):
        raise ValueError(f"Unsupported Iris integer textures in {stage}.")
    if not required_storage and (stage != "frag" or len(entries) <= sampler_limit):
        return hlsl
    space = 2 if stage == "frag" else 0
    declarations = {
        (match["kind"], int(match["slot"])): match
        for match in re.finditer(
            r"(?m)^(?:Texture\w+(?:<[^>]+>)?|Sampler(?:Comparison)?State)\s+"
            rf"(?P<name>\w+)\s*:\s*register\((?P<kind>[ts])(?P<slot>\d+),\s*space{space}\);",
            hlsl)
    }
    identifiers = Counter(re.findall(r"\b[A-Za-z_]\w*\b", hlsl))
    if any(("t", slot) not in declarations for slot in range(len(entries))):
        if required_storage:
            raise ValueError("Cannot bind an Iris read-only texture to a D3D12 storage slot.")
        return hlsl
    readonly = []
    unused = set()
    for entry in entries:
        slot = entry["slot"]
        state = declarations.get(("s", slot))
        name = declarations[("t", slot)]["name"]
        if identifiers[name] == 1 and (state is None or identifiers[state["name"]] == 1):
            unused.add(slot)
            continue
        loads = len(re.findall(rf"\b{re.escape(name)}\s*\.\s*(?:Load|GetDimensions)\s*\(", hlsl))
        if slot in integer_slots:
            loads += len(re.findall(rf"\bspvTextureSize\s*\(\s*{re.escape(name)}\s*,", hlsl))
        texel_only = (loads > 0 and identifiers[name] == loads + 1
                      and (state is None or identifiers[state["name"]] == 1))
        if slot in integer_slots and slot not in image_slots and not texel_only:
            raise ValueError(f"Iris integer texture {entry['name']} requires exact texel reads.")
        if (stage == "frag" and entry["type"] == "sampler2D"
                and re.fullmatch(r"colortex\d+", entry["name"]) and texel_only):
            readonly.append(slot)
    required_storage -= unused
    needed = max(0, len(entries) - len(unused) - len(required_storage) - sampler_limit)
    if len(required_storage) + needed > 8 or needed > len(readonly):
        if required_storage:
            raise ValueError("Iris stage exceeds the SDL3 storage texture or sampler budget.")
        return hlsl
    # Prefer graph-owned images to the imported native scene color.
    readonly.sort(key=lambda slot: entries[slot]["name"] == "colortex0")
    readonly = set(readonly[:needed]) | required_storage
    order = sorted((slot for slot in range(len(entries)) if slot not in unused),
                   key=lambda slot: slot in readonly)
    replacements = [(*match.span(), "") for (_, slot), match in declarations.items() if slot in unused]
    for new_slot, old_slot in enumerate(order):
        for kind in ("t", "s"):
            match = declarations.get((kind, old_slot))
            if match is None:
                continue
            if kind == "s" and old_slot in readonly:
                replacements.append((*match.span(), ""))
            else:
                replacements.append((*match.span("slot"), str(new_slot)))
    for start, end, value in sorted(replacements, reverse=True):
        hlsl = hlsl[:start] + value + hlsl[end:]
    layout["samplers"] = [
        dict(entries[old], slot=new, **({"readonly_texture": True} if old in readonly else {}))
        for new, old in enumerate(order)
    ]
    return hlsl


def file_sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def pack_cache_key(args, source, profile):
    tools = {}
    commands = {"glslang": args.glslang, "validator": args.spirv_val, "cross": args.spirv_cross,
                "hlsl": args.dxc if args.format == "dxil" else args.fxc}
    for role, command in commands.items():
        executable = shutil.which(command)
        if executable is None:
            raise ValueError(f"Cannot fingerprint missing Iris compiler tool: {command}")
        path = Path(executable)
        tools[role] = file_sha256(path)
        if role == "hlsl" and args.format == "dxil":
            for name in ("dxcompiler.dll", "dxil.dll"):
                companion = path.with_name(name)
                if companion.is_file():
                    tools[name] = file_sha256(companion)
    payload = {
        "compiler": file_sha256(Path(__file__)),
        "toolchain": tools,
        "source": source,
        "defines": args.define,
        "profile": profile,
        "pack": file_sha256(args.pack_archive) if args.pack_archive else None,
    }
    return hashlib.sha256(json.dumps(payload, sort_keys=True).encode("utf-8")).hexdigest()


def verified_cache_hit(output, metadata, key, stage, format_name):
    try:
        layout = json.loads(metadata.read_text(encoding="utf-8"))
        return (isinstance(layout, dict) and layout.get("version") == 1
                and layout.get("stage") == stage and layout.get("format") == format_name
                and layout.get("cache_key") == key
                and file_sha256(output) == layout.get("bytecode_sha256"))
    except (OSError, ValueError):
        return False


def bundled_tool(name):
    """Use the private executable next to the packaged compiler, never a PATH search."""
    runtime = Path(__file__).resolve().parent / "bin"
    if (runtime / "glslangValidator.exe").is_file():
        return str(runtime / (name + ".exe"))
    return name


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--stage", choices=("vert", "frag", "comp"), required=True)
    parser.add_argument("--define", action="append", default=[])
    parser.add_argument("--include", type=Path, action="append", default=[])
    parser.add_argument("--preprocess-only", action="store_true",
                        help="preprocess include-expanded graphics GLSL and keep attachment directives")
    parser.add_argument("--probe-macro", action="append", default=[], metavar="NAME",
                        help="with --preprocess-only, return the active values as a JSON object")
    parser.add_argument("--pack-sampler", action="append", default=[], metavar="NAME",
                        help="lower a pack stage with these sampled inputs in binding order")
    parser.add_argument("--pack-uniform", action="append", default=[], metavar="NAME",
                        help="lower a pack stage with these fields in its std140 frame block")
    parser.add_argument("--pack-attribute", action="append", default=[], metavar="NAME",
                        help="lower a pack vertex stage with these input locations in order")
    parser.add_argument("--auto-pack-bindings", action="store_true",
                        help="reflect supported sampler and uniform declarations after preprocessing")
    parser.add_argument("--pack-image-format", action="append", default=[], metavar="NAME=FORMAT",
                        help="supply the storage format declared by shaders.properties")
    vertices = parser.add_mutually_exclusive_group()
    vertices.add_argument("--native-water-vertices", "--native-world-vertices", action="store_true",
                        help="use the native SDL3 water vertex and instance streams")
    vertices.add_argument("--native-terrain-vertices", action="store_true",
                        help="use the SDL3 terrain vertex and instance streams with per-instance light")
    vertices.add_argument("--native-shadow-vertices", action="store_true",
                        help="supply native geometry with shadow-space compatibility matrices")
    vertices.add_argument("--fullscreen-vertices", action="store_true",
                          help="supply compatibility quad inputs from an SDL3 fullscreen triangle")
    parser.add_argument("--water-corner-lights", action="store_true",
                        help="supply equal light values at shared water vertices")
    parser.add_argument("--native-dh-vertices", action="store_true",
                        help="supply the Distant Horizons material identifier from native draw constants")
    parser.add_argument("--native-dh-water-depth", action="store_true",
                        help="reject DH water covered by native geometry using both inverse projections")
    parser.add_argument("--native-atlas-coverage", action="store_true",
                        help="discard empty native diffuse atlas texels in compatibility geometry")
    parser.add_argument("--camera-relative-vertices", action="store_true",
                        help="use camera-relative pack transforms and top-left screen coordinates")
    parser.add_argument("--shadow-image-stores", choices=("graphics", "compute"),
                        help="split a native shadow shader with write-only image stores")
    parser.add_argument("--shadow-replay-output", type=Path,
                        help="write a companion compute stage when native shadow stores are active")
    parser.add_argument("--allow-empty-shadow-replay", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--glslang", default=bundled_tool("glslangValidator"))
    parser.add_argument("--spirv-val", default=bundled_tool("spirv-val"))
    parser.add_argument("--spirv-cross", default=bundled_tool("spirv-cross"))
    parser.add_argument("--fxc", default="fxc")
    parser.add_argument("--dxc", default=bundled_tool("dxc"))
    parser.add_argument("--format", choices=("dxbc", "dxil"), default="dxbc")
    parser.add_argument("--reflect", action="store_true",
                        help="write an Iris layout sidecar beside the compiled pack stage")
    parser.add_argument("--cache", action="store_true",
                        help="reuse a matching, verified bytecode and reflection pair")
    parser.add_argument("--link-vertex-layout", type=Path,
                        help="align fragment inputs to the verified vertex interface sidecar")
    parser.add_argument("--pack-archive", type=Path,
                        help="include the selected ZIP contents in the cache identity")
    args = parser.parse_args()
    replay = args.shadow_image_stores == "compute"
    if args.shadow_replay_output and (args.stage != "vert" or not args.native_shadow_vertices or
                                      args.shadow_image_stores or not args.reflect or not args.auto_pack_bindings or
                                      args.shadow_replay_output.resolve() == args.output.resolve()):
        parser.error("A shadow replay output requires reflected native shadow vertex compilation")
    if args.allow_empty_shadow_replay and not replay:
        parser.error("Empty shadow replay is only valid for companion compute stages")
    native_vertices = (args.native_water_vertices or args.native_terrain_vertices or
                       args.native_shadow_vertices or args.fullscreen_vertices)
    if args.camera_relative_vertices and (not native_vertices or args.fullscreen_vertices):
        parser.error("--camera-relative-vertices requires a native geometry mode")
    lower_pack = args.pack_sampler or args.pack_uniform or args.pack_attribute or native_vertices or args.auto_pack_bindings
    pack_source = args.preprocess_only or lower_pack
    if pack_source and args.include:
        parser.error("Pack preprocessing requires include-expanded source")
    if args.pack_attribute and args.stage != "vert":
        parser.error("--pack-attribute requires --stage vert")
    if args.auto_pack_bindings and (args.pack_sampler or args.pack_uniform):
        parser.error("--auto-pack-bindings replaces --pack-sampler and --pack-uniform")
    image_formats = {}
    for option in args.pack_image_format:
        if (args.stage != "comp" and not args.shadow_replay_output) or not re.fullmatch(r"[A-Za-z_]\w*=[a-z][a-z0-9_]*", option):
            parser.error("--pack-image-format requires a compute image name and format")
        name, image_format = option.split("=")
        if name in image_formats:
            parser.error(f"Duplicate compute image format for {name}")
        image_formats[name] = image_format
    if args.shadow_image_stores and (not args.native_shadow_vertices or not args.auto_pack_bindings or
                                     not args.reflect or args.stage != ("comp" if replay else "vert")):
        parser.error("Shadow image stores require reflected automatic native shadow bindings for the selected stage")
    if native_vertices and ((args.stage != "vert" and not replay) or args.pack_attribute):
        parser.error("The native vertex modes require --stage vert and replace --pack-attribute")
    if args.water_corner_lights and not args.native_water_vertices:
        parser.error("--water-corner-lights requires --native-water-vertices")
    if args.native_atlas_coverage and (not args.auto_pack_bindings or
                                      not (args.stage == "frag" or args.native_terrain_vertices or
                                           args.native_water_vertices or args.native_shadow_vertices)):
        parser.error("--native-atlas-coverage requires automatic bindings and native graphics geometry")
    if args.preprocess_only and lower_pack:
        parser.error("--preprocess-only cannot be combined with pack bindings")
    if args.probe_macro and (not args.preprocess_only or
                             any(not re.fullmatch(r"[A-Za-z_]\w*", name) for name in args.probe_macro)):
        parser.error("--probe-macro requires --preprocess-only and valid GLSL identifiers")
    if args.reflect and not lower_pack:
        parser.error("--reflect requires shader pack bindings")
    if args.cache and not args.reflect:
        parser.error("--cache requires --reflect")
    if args.link_vertex_layout and (args.stage != "frag" or not args.reflect):
        parser.error("--link-vertex-layout requires a reflected fragment stage")
    vertex_outputs = None
    vertex_signature = None
    if args.link_vertex_layout:
        vertex_layout = json.loads(args.link_vertex_layout.read_text(encoding="utf-8"))
        if (vertex_layout.get("version") != 1 or vertex_layout.get("stage") != "vert" or
                vertex_layout.get("format") != args.format or not isinstance(vertex_layout.get("varyings"), list)):
            raise ValueError("Incompatible Iris vertex interface sidecar.")
        vertex_outputs = vertex_layout["varyings"]
        vertex_signature = vertex_layout.get("hlsl_output_signature")
    if args.pack_archive and not args.cache:
        parser.error("--pack-archive requires --cache")
    if args.auto_pack_bindings:
        supplied = {definition.split("=", 1)[0] for definition in args.define}
        args.define.extend(
            f"MC_RENDER_STAGE_{stage}={value}"
            for value, stage in enumerate(IRIS_RENDER_STAGES)
            if f"MC_RENDER_STAGE_{stage}" not in supplied
        )
    shader_model = "60" if args.format == "dxil" else "51"
    profile_prefix = {"vert": "vs", "frag": "ps", "comp": "cs"}
    profile = f"{profile_prefix[args.stage]}_{shader_model[0]}_{shader_model[1]}"
    glslang = [
        args.glslang, "-S", "vert" if replay else args.stage,
        *(f"-D{definition}" for definition in args.define),
        *(f"-I{directory.resolve()}" for directory in args.include),
    ]
    output = args.output.resolve()
    metadata = output.with_suffix(output.suffix + ".json")
    cache_key = None
    shadow_replay_digest = None
    with tempfile.TemporaryDirectory(prefix="iris-", dir=output.parent) as folder:
        source = args.source.resolve()
        attachment_comments = ""
        if pack_source:
            prepared, attachment_comments = preprocess_pack_source(glslang, source, Path(folder), args.probe_macro)
        if args.preprocess_only:
            preprocessed = Path(folder) / "source.glsl"
            if args.probe_macro:
                active = {
                    args.probe_macro[int(index)]: value.strip()
                    for index, value in re.findall(
                        r"(?m)^[ \t]*cata_iris_property_macro_(\d+)[ \t]*([^\n]*)$", prepared)
                }
                prepared = json.dumps(active)
            preprocessed.write_text(prepared, encoding="utf-8")
            preprocessed.replace(output)
            return
        defaults = {}
        if lower_pack:
            prepared = lower_legacy_pack_io(prepared, "vert" if replay else args.stage)
            if args.auto_pack_bindings:
                prepared = lower_photon_cloud_weather(prepared)
            if args.shadow_replay_output and PACK_STORAGE_IMAGE.search(prepared):
                shadow_replay_digest = compile_shadow_replay(args, prepared, Path(folder))
                args.shadow_image_stores = "graphics"
            if (args.stage == "vert" or replay) and (args.native_terrain_vertices or args.native_shadow_vertices):
                prepared = lower_plant_wind(prepared)
            if args.shadow_image_stores:
                prepared = prepare_shadow_image_stores(prepared, args.shadow_image_stores)
            if args.stage == "frag" and args.auto_pack_bindings:
                prepared = disable_unmapped_fragment_outputs(prepared)
                prepared = lower_photon_cloud_history(prepared)
                motion_history = lower_photon_motion_history(prepared)
                if motion_history != prepared:
                    print("Iris: Photon fast-motion history rejection")
                    prepared = motion_history
                temporal_bypass = lower_photon_external_upscale(prepared)
                if temporal_bypass != prepared:
                    print("Iris: optional Photon external temporal upscale")
                    prepared = temporal_bypass
                if not args.native_atlas_coverage:
                    reflection_history = lower_photon_reflection_history(prepared)
                    if reflection_history != prepared:
                        print("Iris: Photon screen-space reflection history validation")
                        prepared = reflection_history
                prepared = lower_photon_surface_daylight(prepared)
                stable_ao = lower_photon_surface_ao(prepared)
                if stable_ao != prepared:
                    print("Iris: stable Photon surface occlusion")
                    prepared = stable_ao
                stable_shadows = lower_photon_surface_shadows(prepared)
                if stable_shadows != prepared:
                    print("Iris: stable Photon surface shadows")
                    prepared = stable_shadows
                if args.native_atlas_coverage:
                    prepared = lower_atlas_coverage(prepared)
            prepared = GROUPED_UNIFORM.sub(
                lambda match: "\n".join(f"uniform {match[1]} {name.strip()};"
                                        for name in match[2].split(",")), prepared)
            if args.auto_pack_bindings:
                # Reflection retains unused members of the generated block.
                # A declaration-only name cannot affect the preprocessed shader.
                identifiers = Counter(re.findall(r"\b[A-Za-z_]\w*\b", prepared))
                prepared = PACK_UNIFORM.sub(
                    lambda match: "" if identifiers[match[2]] == 1 else match.group(),
                    prepared,
                )
                prepared = PACK_SAMPLER.sub(
                    lambda match: "" if identifiers[match[1]] == 1 else match.group(),
                    prepared,
                )
            if args.native_dh_vertices and args.stage == "vert":
                prepared += "\nuniform sampler2D cata_iris_dh_atlas;\n"
            if args.native_dh_water_depth and args.stage == "frag":
                prepared, count = re.subn(r"\bvoid\s+main\s*\(", "void cata_iris_dh_water_main(", prepared)
                if count != 1:
                    raise ValueError("Expected one DH water fragment entry point.")
                prepared += """
uniform sampler2D cata_iris_dh_near_depth;
uniform mat4 cata_iris_dh_inverse_near;
uniform mat4 cata_iris_dh_inverse_far;
void main() {
    float nativeDepth = texelFetch(cata_iris_dh_near_depth, ivec2(gl_FragCoord.xy), 0).r;
    if (nativeDepth < 1.0) {
        vec4 farView = cata_iris_dh_inverse_far * vec4(0.0, 0.0, gl_FragCoord.z * 2.0 - 1.0, 1.0);
        vec4 nearView = cata_iris_dh_inverse_near * vec4(0.0, 0.0, nativeDepth * 2.0 - 1.0, 1.0);
        if (abs(nearView.z / nearView.w) < abs(farView.z / farView.w)) discard;
    }
    cata_iris_dh_water_main();
}
"""
            defaults = uniform_defaults(prepared)
            if args.auto_pack_bindings:
                args.pack_sampler = list(dict.fromkeys(PACK_SAMPLER.findall(prepared)))
                args.pack_uniform = list(dict.fromkeys(name for _, name, _ in PACK_UNIFORM.findall(prepared)))
            source = Path(folder) / f"lowered.{args.stage}"
            lowered = lower_pack_source(prepared, args.stage, args.pack_sampler,
                                        args.pack_uniform, args.pack_attribute,
                                        args.native_water_vertices, args.fullscreen_vertices, args.native_terrain_vertices,
                                        args.native_shadow_vertices, image_formats, args.water_corner_lights,
                                        args.shadow_image_stores, args.camera_relative_vertices,
                                        args.native_atlas_coverage, args.native_dh_vertices)
            if args.cache:
                cache_key = pack_cache_key(args, lowered + json.dumps(
                    [defaults, vertex_outputs, vertex_signature, attachment_comments, shadow_replay_digest],
                    sort_keys=True),
                                          profile)
                if verified_cache_hit(output, metadata, cache_key, args.stage, args.format):
                    print(f"Iris cache hit: {output.name}")
                    return
            source.write_text(lowered, encoding="utf-8")
            glslang = [args.glslang, "-S", args.stage, "--auto-map-locations"]
        spirv = Path(folder) / "source.spv"
        hlsl = Path(folder) / "source.hlsl"
        binary = Path(folder) / f"source.{args.format}"
        def compile_spirv(output_path, options=()):
            run_tool([
                *glslang, *options, "-V", "--target-env", "vulkan1.1",
                "-o", str(output_path), str(source),
            ], check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                encoding="utf-8", errors="replace")

        def reflect_spirv(path):
            return json.loads(run_tool(
                [args.spirv_cross, str(path), "--reflect"],
                check=True, stdout=subprocess.PIPE, encoding="utf-8",
            ).stdout)

        inline_images = lower_pack and args.stage == "comp" and re.search(
            r"[(,]\s*(?:(?:readonly|writeonly|restrict|coherent|volatile)\s+)*[iu]?image[23]D\s+\w+", prepared)
        optimized_first = replay or inline_images
        compile_spirv(spirv, ("-Os",) if optimized_first else ())
        if inline_images:
            repair_inlined_image_load_types(spirv)
        if args.reflect:
            reflection = reflect_spirv(spirv)
            if args.allow_empty_shadow_replay and not reflection.get("images"):
                print("Iris shadow replay inactive")
                return
            if optimized_first:
                compact_spirv_samplers(spirv, reflection.get("textures", []), 0)
            sampler_limit = 16
            if (args.auto_pack_bindings and not optimized_first and len(reflection.get("textures", [])) > sampler_limit
                    and not any(image.get("readonly") for image in reflection.get("images", []))):
                optimized = Path(folder) / "optimized.spv"
                compile_spirv(optimized, ("-Os",))
                candidate = reflect_spirv(optimized)
                textures = candidate.get("textures", [])
                if len(textures) <= sampler_limit:
                    compact_spirv_samplers(optimized, textures, 2 if args.stage == "frag" else 0)
                    optimized.replace(spirv)
                    reflection = candidate
            if vertex_outputs is not None:
                link_fragment_varyings(spirv, reflection, prepared, vertex_outputs)
        run_tool([args.spirv_val, "--target-env", "vulkan1.1", str(spirv)], check=True)
        if args.reflect:
            attributes = args.pack_attribute
            if args.native_terrain_vertices:
                attributes = list(NATIVE_TERRAIN_INPUTS)
            elif args.native_water_vertices or args.native_shadow_vertices:
                attributes = list(NATIVE_WATER_INPUTS)
            layout = reflect_pack_layout(reflection, args.stage, attributes, replay)
            if args.stage == "comp" and not replay:
                layout.update(read_compute_dispatch(prepared))
            if args.stage == "vert":
                layout["varyings"] = varying_interface(reflection, "out", prepared)
            if args.native_terrain_vertices:
                defaults.setdefault("cata_iris_surface_mode", 0)
            if layout["frame"]:
                for member in layout["frame"]["members"]:
                    if member["name"] in defaults:
                        member["default"] = defaults[member["name"]]
            resolutions = set(re.findall(r"\bconst\s+int\s+shadowMapResolution\s*=\s*(\d+)\s*;",
                                         prepared))
            if len(resolutions) > 1:
                raise ValueError("Conflicting shadowMapResolution constants.")
            if resolutions:
                layout["shadow_resolution"] = int(resolutions.pop())
            resolutions = set(re.findall(r"\bconst\s+int\s+noiseTextureResolution\s*=\s*(\d+)\s*;",
                                         prepared))
            if len(resolutions) > 1:
                raise ValueError("Conflicting noiseTextureResolution constants.")
            if resolutions:
                layout["noise_resolution"] = int(resolutions.pop())
            # Only use resolved literals for spatial pruning. Arbitrary
            # GLSL expressions remain valid shaders and cannot narrow a bound.
            for name, key in (("shadowDistance", "shadow_distance"),
                              ("shadowDistanceRenderMul", "shadow_render_mul"),
                              ("voxelDistance", "voxel_distance")):
                matches = re.findall(rf"\bconst\s+float\s+{name}\s*=\s*([^;]+);", prepared)
                if not matches:
                    continue
                try:
                    values = {float(re.sub(r"^([-+])\s+", r"\1", m.strip()).rstrip("fF"))
                              for m in matches}
                except ValueError:
                    values = set()
                if len(values) == 1:
                    value = values.pop()
                    if math.isfinite(value) and 0 <= value <= 3.402823466e38:
                        layout[key] = value
                        continue
                # Nonpositive multipliers disable the distance cutoff.
                if key == "shadow_render_mul":
                    layout[key] = 0.0
            for name, key in (("wetnessHalflife", "wetness_half_life"),
                              ("drynessHalflife", "dryness_half_life"),
                              ("eyeBrightnessHalflife", "eye_brightness_half_life")):
                matches = re.findall(rf"\bconst\s+float\s+{name}\s*=\s*([^;]+);", prepared)
                amounts = set()
                for match in matches:
                    value = float(re.sub(r"^([-+])\s+", r"\1", match.strip()).rstrip("fF"))
                    if not math.isfinite(value) or not 0 <= value <= 3.402823466e38:
                        raise ValueError(f"Invalid {name}.")
                    amounts.add(value)
                if len(amounts) > 1:
                    raise ValueError(f"Conflicting {name} constants.")
                if amounts:
                    layout[key] = amounts.pop()
            if args.stage == "frag":
                targets = [match.group() for match in GLSL_TEXT.finditer(prepared)
                           if TARGET_DIRECTIVE.match(match.group())]
                layout["target_directive"] = targets[-1] if targets else ""
                attachments = prepared + "\n" + attachment_comments
                layout["buffer_formats"] = [{"image": COLOR_BUFFER_ALIASES.get(image, image), "format": value.strip()}
                                            for image, value in BUFFER_FORMAT.findall(attachments)]
                layout["buffer_clears"] = [{"image": COLOR_BUFFER_ALIASES.get(image, image), "enabled": value == "true"}
                                           for image, value in BUFFER_CLEAR.findall(attachments)]
                mipmaps = {COLOR_BUFFER_ALIASES.get(image, image): enabled == "true"
                           for image, enabled in BUFFER_MIPMAP.findall(attachments)}
                if mipmaps:
                    layout["buffer_mipmaps"] = sorted(image for image, enabled in mipmaps.items() if enabled)
                clear_colors = []
                for image, expr in BUFFER_CLEAR_COLOR.findall(attachments):
                    image = COLOR_BUFFER_ALIASES.get(image, image)
                    match = re.fullmatch(r"vec4\s*\(([^()]*)\)", expr.strip())
                    if not match:
                        raise ValueError(f"Unsupported Iris clear color expression for {image}.")
                    color = [float(re.sub(r"^([-+])\s+", r"\1", component.strip()).rstrip("fF")) for component in match[1].split(",")]
                    if len(color) == 1:
                        color *= 4
                    if len(color) != 4 or not all(math.isfinite(value) for value in color):
                        raise ValueError(f"Invalid Iris clear color for {image}.")
                    clear_colors.append({"image": image, "color": color})
                layout["buffer_clear_colors"] = clear_colors
        hlsl_storage_options = (
            ["--hlsl-nonwritable-uav-texture-as-srv"]
            if args.reflect and any("image_format" in entry for entry in layout["samplers"]) else []
        )
        run_tool([
            args.spirv_cross, str(spirv), "--hlsl", "--shader-model", shader_model,
            *hlsl_storage_options, "--output", str(hlsl),
        ], check=True)
        if lower_pack:
            hlsl_source = hlsl.read_text(encoding="utf-8")
            # SPIRV-Cross represents each GLSL matrix column as an HLSL row.
            # Match the reserved locations for matrices in the stage signature.
            normalized = HLSL_VARYING_MATRIX.sub(r"\1row_major \2", hlsl_source)
            if vertex_signature:
                # DXIL linkage matches register and component masks as well as
                # semantic indices. Keep the producer's packing when a consumer
                # reads only a subset of the GLSL varyings.
                normalized = link_hlsl_input_signature(normalized, vertex_signature)
            if args.reflect and args.auto_pack_bindings:
                normalized = lower_readonly_textures(normalized, layout, sampler_limit, args.stage)
                normalized = bind_storage_buffer_registers(normalized, layout)
            if re.search(r"\bnew\b", normalized):
                name = "cata_iris_hlsl_new"
                identifiers = set(re.findall(r"\b[a-zA-Z_]\w*\b", normalized))
                while name in identifiers:
                    name += "_"
                normalized = re.sub(r"\bnew\b", name, normalized)
            if args.reflect and args.stage == "vert":
                signature = hlsl_stage_signature(normalized, "Output")
                if signature is not None:
                    layout["hlsl_output_signature"] = [line.strip() for line in signature[1].splitlines()]
            if normalized != hlsl_source:
                hlsl.write_text(normalized, encoding="utf-8")
        hlsl_command = [
            args.dxc if args.format == "dxil" else args.fxc, "/nologo", "/T", profile, "/E", "main",
            "/Fo", str(binary), str(hlsl),
        ]
        if inline_images and args.format == "dxil":
            result = run_tool(hlsl_command)
            if result.returncode & 0xffffffff == 0xc0000005:
                print("Retrying an Iris image-parameter shader after a DXC optimizer crash.", file=sys.stderr)
                binary.unlink(missing_ok=True)
                run_tool([*hlsl_command, "/O0"], check=True)
            else:
                result.check_returncode()
        else:
            run_tool(hlsl_command, check=True)
        if args.reflect:
            layout["format"] = args.format
            layout["bytecode_sha256"] = file_sha256(binary)
            if shadow_replay_digest:
                layout["shadow_replay_sha256"] = shadow_replay_digest
            if cache_key is not None:
                layout["cache_key"] = cache_key
            sidecar = Path(folder) / "layout.json"
            sidecar.write_text(json.dumps(layout, indent=2) + "\n", encoding="utf-8")
            sidecar.replace(metadata)
        binary.replace(output)


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        diagnostic = (error.stdout or "").strip()
        sys.exit(f"{Path(error.cmd[0]).name} failed with exit code {error.returncode}.\n{diagnostic}")
    except (OSError, ValueError) as error:
        sys.exit(str(error))
