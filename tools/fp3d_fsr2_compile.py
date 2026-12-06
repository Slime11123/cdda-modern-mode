"""Compile official FSR 2.2.1 HLSL for the SDL GPU compute binding ABI."""
import argparse
import pathlib
import re
import subprocess
import tempfile

PASSES = (
    ("depth_clip", 0),
    ("reconstruct_previous_depth", 0),
    ("lock", 0),
    ("accumulate", 0),
    ("accumulate", 1),
    ("rcas", 0),
    ("compute_luminance_pyramid", 0),
    ("autogen_reactive", 0),
    ("tcr_autogen", 0),
)
GLUE = """cbuffer ClearValue : register(b0, space2) { %s4 value; };
RWTexture2D<%s4> dst : register(u0, space1);
[numthreads(8,8,1)]
void CS(uint3 p : SV_DispatchThreadID) {
    uint w,h; dst.GetDimensions(w,h);
    if (p.x<w && p.y<h) dst[p.xy]=value;
}"""
SINGLE = """cbuffer ClearValue : register(b0, space2) { %s4 value; };
RWTexture2D<%s> dst : register(u0, space1);
[numthreads(8,8,1)]
void CS(uint3 p : SV_DispatchThreadID) {
    uint w,h; dst.GetDimensions(w,h);
    if (p.x<w && p.y<h) dst[p.xy]=value.x;
}"""
DUAL = SINGLE.replace("dst[p.xy]=value.x", "dst[p.xy]=value.xy").replace(
    "RWTexture2D<%s>", "RWTexture2D<%s2>"
)

def run(*args):
    result = subprocess.run([str(a) for a in args], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if result.returncode:
        raise RuntimeError(str(result.returncode) + " " + " ".join(map(str, args)) + "\n" + (result.stderr + result.stdout).decode(errors="replace"))
    return result.stdout.decode(errors="replace")

def parse_dump(dump):
    block = dump.split("; Resource Bindings:", 1)[1].split("target datalayout", 1)[0]
    groups = {key: [] for key in "tusb"}
    for line in block.splitlines():
        item = re.search(r"^;\s+(\w+)\s+.*\s((?:cb|[tusb])\d+)(?:,\s*space\d+)?\s+1\s*$", line)
        if item:
            name, reg = item.groups()
            reg = reg.replace("cb", "b")
            groups[reg[0]].append((int(reg[1:]), name))
    for group in groups.values():
        group.sort()
    return groups

def write_bytes(out, name, data):
    out.write(f"inline constexpr unsigned char {name}[] = {{\n")
    for pos in range(0, len(data), 24):
        out.write(",".join(f"0x{x:02x}" for x in data[pos:pos+24]) + ",\n")
    out.write("};\n")

def compile_all(dxc, sdk, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        tmp = pathlib.Path(tmp)
        p1 = tmp / "initial.dxil"
        p2 = tmp / "sdl.dxil"
        pre = tmp / "unmapped.hlsl"
        patched = tmp / "mapped.hlsl"
        target.parent.mkdir(parents=True, exist_ok=True)
        dest = target.with_suffix(".tmp")
        with dest.open("w", encoding="ascii", newline="\n") as out:
            out.write("// Generated from FidelityFX FSR 2.2.1. AMD source: 1680d1edd5c034f88ebbbb793d8b88f8842cf804 (MIT)\n")
            for index, (fname, sharpen) in enumerate(PASSES):
                source = sdk / "src" / "ffx-fsr2-api" / "shaders" / f"ffx_fsr2_{fname}_pass.hlsl"
                base = [dxc, "-T", "cs_6_2", "-E", "CS", "-DFFX_GPU=1", "-DFFX_HLSL=1",
                        "-DFFX_HLSL_6_2=1", "-DFFX_HALF=0", "-DFFX_FSR2_PREFER_WAVE64=",
                        "-DFFX_FSR2_OPTION_LOW_RESOLUTION_MOTION_VECTORS=1",
                        f"-DFFX_FSR2_OPTION_APPLY_SHARPENING={sharpen}"]
                run(*base, "-Fo", p1, source)
                groups = parse_dump(run(dxc, "-dumpbin", p1))
                run(*base, "-P", pre, source)
                text = pre.read_text(encoding="utf-8-sig")
                # Integer R32 texture loads require SDL storage-read rather than sampling.
                groups["t"].sort(key=lambda entry: entry[1] == "r_reconstructed_previous_nearest_depth")
                # Spaces match SDL_CreateGPUComputePipeline's D3D12 binding ABI.
                maps = {k: {old: new for new, (old, _) in enumerate(v)} for k, v in groups.items()}
                def replace(m):
                    k, i = m.groups()
                    i = int(i)
                    return f"register({k}{maps[k].get(i, i+100)}, space{dict(t=0,s=0,u=1,b=2)[k]})"
                text = re.sub(r"register\(\s*([tusb])(\d+)\s*\)", replace, text)
                patched.write_text(text, encoding="utf-8")
                run(dxc, "-T", "cs_6_2", "-E", "CS", "-Fo", p2, patched)
                reflection = parse_dump(run(dxc, "-dumpbin", p2))
                if any(reflection[k] != [(i, n) for i, (_, n) in enumerate(groups[k])] for k in groups):
                    raise RuntimeError(f"register remapping failed for {fname}: {reflection} vs {groups}")
                name = f"pass_{index}"
                dims = tuple(map(int, re.search(r"\[numthreads\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\)\]", text).groups()))
                write_bytes(out, name, p2.read_bytes())
                for key in "tusb":
                    names = ", ".join(f'L"{rname}"' for _, rname in groups[key])
                    size = len(groups[key])
                    out.write(f"inline constexpr std::array<const wchar_t *, {size}> {name}_{key}{{ {names} }};\n")
                out.write(f"inline constexpr std::array<Uint32,3> {name}_threads{{ {dims[0]}, {dims[1]}, {dims[2]} }};\n")
            for name, fmt, shader in (("float4", "float", GLUE), ("float2", "float", DUAL), ("float1", "float", SINGLE), ("uint1", "uint", SINGLE)):
                patched.write_text(shader % (fmt, fmt), encoding="ascii")
                run(dxc, "-T", "cs_6_2", "-E", "CS", "-Fo", p2, patched)
                write_bytes(out, f"clear_{name}", p2.read_bytes())
        dest.replace(target)

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dxc", type=pathlib.Path)
    parser.add_argument("sdk", type=pathlib.Path)
    parser.add_argument("output", type=pathlib.Path)
    args = parser.parse_args()
    compile_all(args.dxc.resolve(), args.sdk.resolve(), args.output.resolve())
