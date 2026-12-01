"""Stage a private Cataclysm Iris compiler runtime for Windows development.

No global environment changes. The caller supplies known local dependency roots.
Distribution requires auditing the provenance and redistributability of all inputs.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dest", type=Path, required=True)
    ap.add_argument("--python-root", type=Path, required=True)
    ap.add_argument("--shader-bin", type=Path, required=True)
    ap.add_argument("--dxc-bin", type=Path, required=True)
    ap.add_argument("--ucrt-bin", type=Path, required=True)
    args = ap.parse_args()
    dest = args.dest.resolve()
    assert not dest.exists(), f"Destination already exists: {dest}"
    dest.parent.mkdir(parents=True, exist_ok=True)
    source = Path(__file__).resolve().with_name("compile-iris-d3d12.py")
    with tempfile.TemporaryDirectory(prefix="iris-stage-", dir=dest.parent) as temp:
        stage = Path(temp) / "iris"
        stage.mkdir()
        shutil.copy2(source, stage / source.name)
        py = stage / "python"
        py.mkdir()
        pyroot = args.python_root.resolve()
        for name in ("python.exe", "python3.dll", "LICENSE.txt"):
            shutil.copy2(pyroot / name, py / name)
        core_dlls = list(pyroot.glob("python3[0-9]*.dll"))
        assert len(core_dlls) == 1, core_dlls
        core = core_dlls[0]
        shutil.copy2(core, py / core.name)
        for dll in pyroot.glob("vcruntime*.dll"):
            shutil.copy2(dll, py / dll.name)
        shutil.copytree(pyroot / "Lib", py / "Lib",
                        ignore=shutil.ignore_patterns("site-packages", "__pycache__", "test", "tests", "idlelib", "tkinter", "turtledemo", "ensurepip"))
        shutil.copytree(pyroot / "DLLs", py / "DLLs",
                        ignore=shutil.ignore_patterns("_tkinter.pyd", "tcl*.dll", "tk*.dll", "__pycache__"))
        (py / (core.stem + "._pth")).write_text(".\nLib\nDLLs\n", encoding="ascii")
        shader_bin = args.shader_bin.resolve()
        dxc_bin = args.dxc_bin.resolve()
        ucrt_bin = args.ucrt_bin.resolve()
        bin_dir = stage / "bin"
        bin_dir.mkdir()
        seeds = [(shader_bin, n) for n in ("glslangValidator.exe", "spirv-val.exe", "spirv-cross.exe")]
        seeds += [(dxc_bin, n) for n in ("dxc.exe", "dxcompiler.dll", "dxil.dll")]
        for folder, name in seeds:
            shutil.copy2(folder / name, bin_dir / name)
        system = Path(os.environ["SystemRoot"]) / "System32"
        objdump = ucrt_bin / "objdump.exe"
        env = dict(os.environ)
        env["PATH"] = os.pathsep.join([str(ucrt_bin), str(system)])
        queue = list(bin_dir.iterdir())
        seen = {p.name.lower() for p in queue}
        while queue:
            f = queue.pop()
            output = subprocess.check_output([str(objdump), "-p", str(f)], env=env, text=True, errors="replace")
            for n in re.findall(r"DLL Name:\s*(\S+)", output):
                if n.lower() in seen or n.lower().startswith(("api-ms-win-", "ext-ms-win-")):
                    continue
                found = next((d / n for d in (shader_bin, dxc_bin, ucrt_bin) if (d / n).is_file()), None)
                if found:
                    target = bin_dir / n
                    shutil.copy2(found, target)
                    queue.append(target)
                    seen.add(n.lower())
                elif not (system / n).is_file():
                    raise RuntimeError(f"Missing dependency {n} imported by {f.name}")
        licenses = stage / "licenses"
        for parent, names in [(shader_bin.parent / "share/licenses", ("glslang", "spirv-cross", "spirv-tools", "xxhash")),
                              (ucrt_bin.parent / "share/licenses", ("gcc", "libgcc", "libwinpthread", "winpthreads"))]:
            for name in names:
                if (parent / name).is_dir():
                    shutil.copytree(parent / name, licenses / name, dirs_exist_ok=True)
        licenses.mkdir(exist_ok=True)
        (licenses / "LOCAL-BUILD-PROVENANCE.txt").write_text(
            "Local development build. Python from the supplied CPython installation. "
            "GLSL/SPIR-V tools from the supplied UCRT packages. DXC from the supplied Windows SDK. "
            "Before publishing, replace SDK-derived DXC with verified redistributable upstream binaries "
            "and include their license/third-party notices. Audit all runtime dependency licenses.\n", encoding="utf-8")
        # Run in a sanitized environment, with no system Python or shader compiler on PATH.
        isolated = {k: v for k, v in os.environ.items() if not k.startswith(("PYTHON", "CATA_IRIS"))}
        isolated["PATH"] = os.pathsep.join([str(system), str(system.parent)])
        isolated["PYTHONNOUSERSITE"] = "1"
        with tempfile.TemporaryDirectory(prefix="iris-probe-", dir=dest.parent) as td:
            td = Path(td)
            shader = td / "probe.frag"
            shader.write_text("#version 450\nlayout(location=0) out vec4 color;\nvoid main(){color=vec4(0.25,0.5,0.75,1.0);}\n", encoding="ascii")
            bytecode = td / "probe.dxil"
            cmd = [str(py / "python.exe"), "-c", "import faulthandler,runpy,sys; faulthandler.dump_traceback_later(15,repeat=True); sys.argv=sys.argv[1:]; runpy.run_path(sys.argv[0],run_name='__main__')", str(stage / source.name), str(shader), str(bytecode),
                   "--stage", "frag", "--auto-pack-bindings", "--format", "dxil", "--reflect", "--cache"]
            subprocess.run([str(py / "python.exe"), "-c", "from pathlib import Path; import sys; p=Path(sys.argv[1]).resolve() / 'mkdir-test'; print(p, flush=True); p.mkdir(); p.rmdir()", str(td)], check=True, env=isolated, cwd=td, timeout=15)
            subprocess.run(cmd, check=True, env=isolated, cwd=td, timeout=40)
            assert bytecode.read_bytes()[:4] == b"DXBC"
            metadata = Path(str(bytecode) + ".json")
            assert metadata.is_file()
            digest = hashlib.sha256(bytecode.read_bytes()).hexdigest()
            assert json.loads(metadata.read_text(encoding="utf-8"))["bytecode_sha256"] == digest
            subprocess.run(cmd, check=True, env=isolated, cwd=td, timeout=40)
            print("ISOLATED DXIL COMPILE + CACHE PASS", digest, flush=True)
        manifest = {f.relative_to(stage).as_posix(): hashlib.sha256(f.read_bytes()).hexdigest()
                    for f in stage.rglob("*") if f.is_file()}
        (stage / "manifest.sha256.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
        shutil.move(str(stage), str(dest))
    print("PRIVATE RUNTIME READY", dest, flush=True)


if __name__ == "__main__":
    main()
