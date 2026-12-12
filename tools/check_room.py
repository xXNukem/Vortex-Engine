#!/usr/bin/env python3
"""Install Vortex, build its independent C++17 client and run the required cases."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
CASES = {"room_lateral", "room_vertical", "room_regions", "room_lighting", "room_layers", "room_audio",
         "room_run", "room_combined", "room_navigation", "room_neighborhoods", "room_timing", "room_effects"}


def run(args, **kwargs):
    return subprocess.run(list(map(str, args)), check=True, text=True, **kwargs)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def manifest(prefix):
    lines = []
    inputs = [p for d in ("include/vortex", "src/vortex", "cmake") for p in (ROOT / d).rglob("*") if p.is_file()]
    inputs += [ROOT / "CMakeLists.txt", ROOT / "docs/architecture-contract.md"]
    for path in sorted(inputs):
        relative = path.relative_to(ROOT).as_posix()
        digest = sha(path)
        lines.append(f"{digest}  {relative}\n")
        if relative.startswith("include/") and path.suffix in {".h", ".hpp", ".tpp"}:
            if digest != sha(prefix / relative):
                raise ValueError(f"Incorrect installed header {relative}")
    expected = "".join(lines).encode()
    records = list(prefix.rglob("VortexSourceManifest.txt"))
    if len(records) != 1 or records[0].read_bytes() != expected:
        raise ValueError("Incorrect installed manifest")
    if sha(records[0].with_name("architecture-contract.md")) != sha(ROOT / "docs/architecture-contract.md"):
        raise ValueError("Incorrect installed contract")
    return hashlib.sha256(expected).hexdigest()


def model(build, config):
    reply = build / ".cmake/api/v1/reply"
    index, = reply.glob("index-*.json")
    catalog = json.loads(index.read_text())["reply"]["codemodel-v2"]
    configs = json.loads((reply / catalog["jsonFile"]).read_text())["configurations"]
    selected, = (c for c in configs if c["name"] == config)
    return {t["name"]: json.loads((reply / t["jsonFile"]).read_text()) for t in selected["targets"]}


def inspect_client(build, source, prefix, config):
    def paths(filename):
        return [Path(p).resolve() for p in (build / filename).read_text().split(";") if p]

    libraries = paths(f"sdl-lib-{config}.txt") if (build / f"sdl-lib-{config}.txt").exists() else []
    linkdirs = paths("compiler-libdirs.txt")
    allowed = [*paths("compiler-includes.txt"), build]
    if sys.platform == "darwin":
        allowed.append(Path(run(["xcrun", "--show-sdk-path"], capture_output=True).stdout.strip()).resolve())
    if sys.platform == "win32":
        allowed.extend(Path(d).resolve() for d in os.environ.get("INCLUDE", "").split(";") if d)
        # Native IDE builds can discover their SDK without a Developer Prompt.
        for key in ("ProgramFiles", "ProgramFiles(x86)"):
            root = os.environ.get(key)
            if root:
                allowed.extend([Path(root) / "Windows Kits", Path(root) / "Microsoft Visual Studio"])

    expected = [Path(p).resolve(strict=True) for p in
                (build / f"vortex-artifacts-{config}.txt").read_text().splitlines()]
    if not expected or any(not p.is_relative_to(prefix) for p in expected):
        raise ValueError(f"Unexpected imported Vortex libraries {expected}")
    linked = set()
    for name, target in model(build, config).items():
        if target["type"] != "EXECUTABLE":
            continue
        for fragment in target["link"]["commandFragments"]:
            if fragment["role"] not in {"libraries", "libraryPath"}:
                continue
            for item in shlex.split(fragment["fragment"], posix=sys.platform != "win32"):
                item = item.strip('"')
                if item.startswith(("-L", "/LIBPATH:")):
                    directory = Path(item[2:] if item.startswith("-L") else item[9:]).resolve()
                    if directory not in linkdirs and not directory.is_relative_to(prefix):
                        raise ValueError(f"Undeclared link search path in {name}: {item}")
                    continue
                path = Path(item)
                if path.is_absolute() or (build / path).is_file():
                    path = (build / path).resolve(strict=True)
                    if path in expected:
                        linked.add(path)
                    elif path not in libraries and path.parent not in linkdirs:
                        raise ValueError(f"Undeclared library in {name}: {path}")
                elif item.startswith("-l") and not any(
                        list(d.glob(f"lib{item[2:]}.*")) for d in linkdirs):
                    raise ValueError(f"Unresolved system library in {name}: {item}")
    if set(expected) != linked:
        raise ValueError("The client did not link its expected imported libraries")

    def check_headers(filename, headers, roots):
        if Path(filename).name in {"metal.cpp", "main.cpp"} and (build / "sdl-includes.txt").exists():
            roots += [(p / "SDL3").resolve() for p in paths("sdl-includes.txt")]
        for path in headers:
            path = path.resolve(strict=True)
            if path.is_relative_to(prefix) or path.is_relative_to(source):
                continue
            if "vortex" in [s.lower() for s in path.parts] or path.is_relative_to(ROOT.parent):
                raise ValueError(f"Private dependency {path}")
            if not any(path.is_relative_to(directory) for directory in roots):
                raise ValueError(f"Undeclared dependency {path}")

    reports = sorted(build.glob("includes-*.json"))
    if reports:
        units = {"main", "cases"} | ({"metal"} if libraries else set())
        if {p.stem[9:] for p in reports} != units:
            raise ValueError("Missing compiled translation-unit report")
        for report in reports:
            data = json.loads(report.read_text(encoding="utf-8-sig"))["Data"]
            check_headers(data["Source"], map(Path, data["Includes"]), list(allowed))
        return
    for unit in json.loads((build / "compile_commands.json").read_text()):
        command = shlex.split(unit["command"])
        unit_roots = list(allowed)
        if "-isysroot" in command:
            unit_roots.append(Path(command[command.index("-isysroot") + 1]).resolve())
        args = []
        i = 0
        while i < len(command):
            if command[i] == "-o":
                i += 2
            elif command[i] == "-c":
                i += 1
            else:
                args.append(command[i])
                i += 1
        deps = run([*args, "-M", "-MT", "room"], cwd=unit["directory"], capture_output=True).stdout
        files = shlex.split(deps.split("room:", 1)[1].replace("\\\n", " "))
        check_headers(unit["file"], (Path(unit["directory"]) / item for item in files), unit_roots)


def verify(work, engine, metal, config, run_example):
    prefix, source, client = work / "prefix", work / "source", work / "client"
    if engine is None:
        engine = work / "engine"
        run(["cmake", "-S", ROOT, "-B", engine, "-DBUILD_TESTING=OFF", "-DVORTEX_BUILD_GPU_DEMO=OFF",
             f"-DCMAKE_BUILD_TYPE={config}", f"-DVORTEX_ENABLE_GPU={'ON' if metal else 'OFF'}",
             f"-DVORTEX_ENABLE_SDL3={'ON' if metal else 'OFF'}"])
        run(["cmake", "--build", engine, "--config", config, "--parallel", "6"])
    run(["cmake", "--install", engine, "--prefix", prefix, "--config", config], stdout=subprocess.DEVNULL)
    identity = manifest(prefix)
    package, = prefix.rglob("VortexConfig.cmake")
    shutil.copytree(ROOT / "examples/room", source)
    query = client / ".cmake/api/v1/query"
    query.mkdir(parents=True)
    (query / "codemodel-v2").touch()
    generator = [] if sys.platform == "win32" else ["-G", "Unix Makefiles"]
    configure = ["cmake", *generator, "-S", source, "-B", client, f"-DVortex_DIR={package.parent}",
                 "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", f"-DCMAKE_BUILD_TYPE={config}",
                 f"-DROOM_METAL={'ON' if metal else 'OFF'}"]
    rejected = subprocess.run([*map(str, configure), "-DROOM_FINGERPRINT=wrong"], text=True, capture_output=True)
    if not rejected.returncode or "Unexpected Vortex source fingerprint" not in rejected.stderr:
        raise ValueError("Wrong-package control did not reject the fingerprint")
    run([*configure, f"-DROOM_FINGERPRINT={identity}"])
    build_client = ["cmake", "--build", client, "--config", config, "--parallel", "6"]
    main = source / "main.cpp"
    clean = main.read_bytes()
    probe = work / "private-probe.h"
    probe.write_text("// Synthetic dependency outside the client and installed package.\n")
    main.write_bytes(clean + b'\n#include "../private-probe.h"\n')
    run(build_client)
    try:
        inspect_client(client, source, prefix, config)
    except ValueError as failure:
        if str(probe.resolve()) not in str(failure):
            raise
    else:
        raise ValueError("Private-header control did not reject the dependency")
    main.write_bytes(clean)
    run(build_client)
    inspect_client(client, source, prefix, config)
    tests = ["ctest", "--test-dir", client, "-C", config]
    inventory = json.loads(run([*tests, "--show-only=json-v1"], capture_output=True).stdout)
    actual = {t["name"] for t in inventory["tests"] if not any(
        p["name"] == "DISABLED" and p["value"] for p in t.get("properties", []))}
    required = CASES | ({"room_metal"} if metal else set())
    if required - actual:
        raise ValueError(f"Missing enabled cases: {sorted(required-actual)}")
    report = work / "results.xml"
    run([*tests, "--output-on-failure", "--no-tests=error", "--output-junit", report])
    passed = {case.get("name") for case in ET.parse(report).iter("testcase")
              if case.get("status", "run") == "run" and not any(
                  case.find(tag) is not None for tag in ("skipped", "failure", "error"))}
    if required - passed:
        raise ValueError(f"Required cases did not run successfully: {sorted(required-passed)}")
    if run_example:
        artifact, = model(client, config)["room"]["artifacts"]
        run([client / artifact["path"], "lateral", *run_example, *(["metal"] if metal else [])])
    print(f"Installed Vortex {identity}. Wrong fingerprint and private header rejected. {len(required)} required cases.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine-build", type=Path)
    parser.add_argument("--config", default="Release")
    parser.add_argument("--metal", action="store_true")
    parser.add_argument("--frames", type=Path, help="directory for the finite room sequence")
    options = parser.parse_args()
    frames = []
    if options.frames:
        options.frames.mkdir(parents=True, exist_ok=True)
        frames = [str(options.frames.resolve() / "frame-")]
    with tempfile.TemporaryDirectory(prefix="vortex-room-") as directory:
        verify(Path(directory).resolve(), options.engine_build, options.metal, options.config, frames)
