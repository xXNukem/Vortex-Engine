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
CASES = {"room_lateral", "room_vertical", "room_regions", "room_lighting", "room_field", "room_grid", "room_map", "room_layers", "room_audio",
         "room_run", "room_combined", "room_navigation", "room_neighborhoods", "room_timing", "room_effects"}


def run(args, **kwargs):
    return subprocess.run(list(map(str, args)), check=True, text=True, **kwargs)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def manifest(prefix):
    lines = []
    inputs = [p for d in ("include/vortex", "src/vortex", "cmake") for p in (ROOT / d).rglob("*") if p.is_file()]
    inputs += [ROOT / "CMakeLists.txt", ROOT / "docs/architecture-contract.md"]
    for path in sorted(inputs, key=lambda p: p.relative_to(ROOT).as_posix()):
        relative = path.relative_to(ROOT).as_posix()
        digest = sha(path)
        lines.append(f"{digest}  {relative}\n")
        if relative.startswith("include/") and path.suffix in {".h", ".hpp", ".tpp"}:
            if digest != sha(prefix / relative):
                raise ValueError(f"Incorrect installed header {relative}")
    expected = "".join(lines).encode()
    records = list(prefix.rglob("VortexSourceManifest.txt"))
    if len(records) != 1 or records[0].read_bytes().replace(b"\r\n", b"\n") != expected:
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


def by_architecture(command):
    """Clang requires a separate dependency scan for each Darwin target."""
    common, architectures = [], []
    args = iter(command)
    for arg in args:
        if arg == "-arch":
            arch = next(args)
            if arch not in architectures:
                architectures.append(arch)
        else:
            common.append(arg)
    return [[*common, "-arch", arch] for arch in architectures] or [common]


def dependency_paths(output, directory):
    names = shlex.split(output.split("room:", 1)[1].replace("\\\n", " "))
    return [(Path(directory) / item).resolve() for item in names]


def toolchain_roots(command, directory):
    """Ask the selected compiler for its default search, independent of client flags."""
    # Some drivers omit system or resource paths from CMake's implicit directories.
    flags = []
    for option in ("-arch", "-isysroot", "--sysroot", "-target", "--target"):
        if option in command:
            flags.extend(command[command.index(option):command.index(option)+2])
    flags.extend(arg for arg in command if arg.startswith(("--sysroot=", "--target=", "-stdlib=", "-fsanitize=")))
    env = {k: v for k, v in os.environ.items() if k not in
           {"CPATH", "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "OBJC_INCLUDE_PATH"}}
    env["LC_ALL"] = "C"
    probe = run([command[0], *flags, "-M", "-MT", "room", "-x", "c++", "-v", "-"],
                cwd=directory, input="", capture_output=True, env=env)
    search = probe.stderr.partition("#include <...> search starts here:")[2].partition("End of search list.")[0]
    roots = [(Path(directory) / p.strip().removesuffix(" (framework directory)")).resolve()
             for p in search.splitlines() if p.strip() and p.startswith(" ")]
    # For example, Clang lists the built-in ASan ignorelist even for empty
    # input. Trust these exact files only. No user ignorelist, forced include
    # or client search path reaches the probe.
    roots.extend(p for p in dependency_paths(probe.stdout, directory) if p.is_file())
    return roots


def check_headers(headers, source, prefix, roots, private=ROOT):
    """Only public, manifested Vortex headers and the copied client can come from our sources."""
    public = prefix / "include/vortex"
    for dependency in headers:
        path = dependency.resolve(strict=True)
        if path.is_relative_to(source):
            continue
        if path.is_relative_to(public):
            original = private / path.relative_to(prefix)
            if (path.suffix in {".h", ".hpp", ".tpp"} and original.is_file()
                    and sha(path) == sha(original)):
                continue
            raise ValueError(f"Unmanifested installed dependency {path}")
        if path.is_relative_to(prefix) or path.is_relative_to(private):
            raise ValueError(f"Private dependency {path}")
        # A compiler/SDK may live next to the repository, even below an
        # ancestor named 'vortex'. Compare components *relative to* its root.
        # Arbitrary siblings, build output and client -I/-isystem paths are
        # not system include roots. Reject any other Vortex header tree.
        matches = [d for d in roots if path.is_relative_to(d) and d.parent != d]
        if not matches:
            raise ValueError(f"Undeclared dependency {path}")
        for root in matches:
            if "vortex" in {p.casefold() for p in path.relative_to(root).parts} or root.name.casefold() == "vortex":
                raise ValueError(f"Private dependency {path}")


def check_cases(inventory, required):
    actual = {t["name"] for t in inventory["tests"] if not any(
        p["name"] == "DISABLED" and p["value"] for p in t.get("properties", []))}
    if required - actual:
        raise ValueError(f"Missing enabled cases: {sorted(required-actual)}")


def check_results(results, required):
    passed = {case.get("name") for case in results.iter("testcase")
              if case.get("status", "run") == "run" and not any(
                  case.find(tag) is not None for tag in ("skipped", "failure", "error"))}
    if required - passed:
        raise ValueError(f"Required cases did not run successfully: {sorted(required-passed)}")


def inspect_client(build, source, prefix, config, metal=False, sdl=False):
    def paths(filename):
        return [Path(p).resolve() for p in (build / filename).read_text().split(";") if p]

    libraries = paths(f"sdl-lib-{config}.txt") if (build / f"sdl-lib-{config}.txt").exists() else []
    linkdirs = paths("compiler-libdirs.txt")
    # CMake can include CPATH and project search paths in its implicit list.
    # Unix drivers report the actual toolchain defaults in a clean environment.
    allowed = paths("compiler-includes.txt") if sys.platform == "win32" else []
    if sys.platform == "darwin":
        allowed.append(Path(run(["xcrun", "--show-sdk-path"], capture_output=True).stdout.strip()).resolve())
    if sys.platform == "win32":
        allowed.extend(Path(d).resolve() for d in os.environ.get("INCLUDE", "").split(";") if d)
        # Native IDE builds can discover their SDK without a Developer Prompt.
        for key in ("ProgramFiles", "ProgramFiles(x86)"):
            root = os.environ.get(key)
            if root:
                allowed.extend([Path(root) / "Windows Kits", Path(root) / "Microsoft Visual Studio"])

    artifacts = (build / f"vortex-artifacts-{config}.txt").read_text().splitlines()
    imported = {key: Path(path).resolve(strict=True) for key, path in (line.split("=", 1) for line in artifacts)}
    basic = {"CPU", "Audio"}
    components = {"room": set(basic), "room_cases": basic}
    if sdl:
        components["room"].add("InputSDL")
        components["room_devices"] = basic | {"InputSDL", "AudioSDL", "PresentationSDL"}
    if metal:
        components["room"].add("GPU")
        components["room_metal"] = basic | {"GPU"}
    targets = {name: t for name, t in model(build, config).items() if t["type"] == "EXECUTABLE"}
    if (targets.keys() != components.keys() or set.union(*components.values()) != imported.keys() or
            len(set(imported.values())) != len(artifacts) or
            any(not p.is_relative_to(prefix) for p in imported.values())):
        raise ValueError(f"Unexpected client executables or imported Vortex libraries {imported}")
    for name, target in targets.items():
        linked = set()
        expected = {imported[component] for component in components[name]}
        for fragment in target["link"]["commandFragments"]:
            if fragment["role"] not in {"libraries", "libraryPath"}:
                continue
            for item in shlex.split(fragment["fragment"], posix=sys.platform != "win32"):
                item = item.strip('"')
                if item.startswith(("-L", "/LIBPATH:")):
                    directory = (build / (item[2:] if item.startswith("-L") else item[9:])).resolve()
                    if directory not in linkdirs and not directory.is_relative_to(prefix):
                        raise ValueError(f"Undeclared link search path in {name}: {item}")
                    continue
                path = Path(item)
                if path.is_absolute() or (build / path).is_file():
                    path = (build / path).resolve(strict=True)
                    if path in expected:
                        linked.add(path)
                    elif path in imported.values() or path.is_relative_to(ROOT) or (
                            path not in libraries and path.parent not in linkdirs):
                        raise ValueError(f"Undeclared library in {name}: {path}")
                elif item.startswith("-l") and not any(
                        list(d.glob(f"lib{item[2:]}.*")) for d in linkdirs):
                    raise ValueError(f"Unresolved system library in {name}: {item}")
        if expected != linked:
            raise ValueError(f"{name} did not link its expected imported libraries: {expected-linked}")

    def claim_unit(filename):
        unit = Path(filename).resolve(strict=True)
        if unit not in sources:
            raise ValueError(f"Unexpected or duplicate client source {unit}")
        sources.remove(unit)
        return unit

    def inspect_unit(unit, headers, roots):
        if unit.name in {"metal.cpp", "main.cpp", "devices.cpp"} and (build / "sdl-includes.txt").exists():
            roots += [(p / "SDL3").resolve() for p in paths("sdl-includes.txt")]
        check_headers(headers, source, prefix, roots)

    units = {"main", "cases"} | ({"metal"} if metal else set())
    if sdl:
        units.add("devices")
    sources = {source / f"{stem}.cpp" for stem in units}
    reports = sorted(build.glob("includes-*.json"))
    if reports:
        if {p.stem[9:] for p in reports} != units:
            raise ValueError("Missing compiled translation-unit report")
        for report in reports:
            data = json.loads(report.read_text(encoding="utf-8-sig"))["Data"]
            unit = claim_unit(data["Source"])
            if unit.stem != report.stem[9:]:
                raise ValueError(f"Incorrect report for compiled source {unit}")
            inspect_unit(unit, map(Path, data["Includes"]), list(allowed))
        if sources:
            raise ValueError(f"Missing compiled translation units {sources}")
        return
    commands = json.loads((build / "compile_commands.json").read_text())
    if len(commands) != len(sources) or {Path(unit["file"]).stem for unit in commands} != units:
        raise ValueError("Missing or unexpected compiled translation units")
    for unit in commands:
        filename = claim_unit(Path(unit["directory"]) / unit["file"])
        command = unit["arguments"] if "arguments" in unit else shlex.split(unit["command"])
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
        # Each architecture can have different implicit roots and different
        # conditional includes. Require the translation unit exactly once.
        for scan in by_architecture(args):
            unit_roots = allowed + toolchain_roots(scan, unit["directory"])
            if "-isysroot" in scan:
                unit_roots.append(Path(scan[scan.index("-isysroot") + 1]).resolve())
            deps = run([*scan, "-M", "-MT", "room"], cwd=unit["directory"], capture_output=True).stdout
            inspect_unit(filename, dependency_paths(deps, unit["directory"]), unit_roots)
    if sources:
        raise ValueError(f"Missing compiled translation units {sources}")


def verify(work, engine, metal, config, run_example, sdl=False):
    sdl = sdl or (metal and engine is None)
    prefix, source, client = work / "prefix", work / "source", work / "client"
    if engine is None:
        engine = work / "engine"
        run(["cmake", "-S", ROOT, "-B", engine, "-DBUILD_TESTING=OFF", "-DVORTEX_BUILD_GPU_DEMO=OFF",
             f"-DCMAKE_BUILD_TYPE={config}", f"-DVORTEX_ENABLE_GPU={'ON' if metal else 'OFF'}",
             f"-DVORTEX_ENABLE_SDL3={'ON' if sdl else 'OFF'}"])
        run(["cmake", "--build", engine, "--config", config, "--parallel", "6"])
    run(["cmake", "--install", engine, "--prefix", prefix, "--config", config], stdout=subprocess.DEVNULL)
    identity = manifest(prefix)
    package, = prefix.rglob("VortexConfig.cmake")
    if metal:
        sdl = sdl or (package.parent / "VortexInputSDLTargets.cmake").is_file()
    shutil.copytree(ROOT / "examples/room", source)
    query = client / ".cmake/api/v1/query"
    query.mkdir(parents=True)
    (query / "codemodel-v2").touch()
    generator = [] if sys.platform == "win32" else ["-G", "Unix Makefiles"]
    configure = ["cmake", *generator, "-S", source, "-B", client, f"-DVortex_DIR={package.parent}",
                 "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", f"-DCMAKE_BUILD_TYPE={config}",
                 f"-DROOM_METAL={'ON' if metal else 'OFF'}", f"-DROOM_INPUT={'ON' if sdl else 'OFF'}"]
    if sys.platform == "darwin":
        for line in (engine / "CMakeCache.txt").read_text().splitlines():
            if line.startswith("CMAKE_OSX_ARCHITECTURES:") and line.partition("=")[2]:
                configure.append("-DCMAKE_OSX_ARCHITECTURES=" + line.partition("=")[2])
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
        inspect_client(client, source, prefix, config, metal, sdl)
    except ValueError as failure:
        if str(probe.resolve()) not in str(failure):
            raise
    else:
        raise ValueError("Private-header control did not reject the dependency")
    main.write_bytes(clean)
    run(build_client)
    inspect_client(client, source, prefix, config, metal, sdl)
    tests = ["ctest", "--test-dir", client, "-C", config]
    inventory = json.loads(run([*tests, "--show-only=json-v1"], capture_output=True).stdout)
    required = CASES | ({"room_metal"} if metal else set()) | ({"room_input", "room_devices"} if sdl else set())
    check_cases(inventory, required)
    report = work / "results.xml"
    run([*tests, "--output-on-failure", "--no-tests=error", "--output-junit", report])
    check_results(ET.parse(report), required)
    if run_example:
        artifact, = model(client, config)["room"]["artifacts"]
        run([client / artifact["path"], "lateral", *run_example, *(["metal"] if metal else [])])
    print(f"Installed Vortex {identity}. Wrong fingerprint and private header rejected. {len(required)} required cases.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine-build", type=Path)
    parser.add_argument("--config", default="Release")
    parser.add_argument("--metal", action="store_true")
    parser.add_argument("--sdl", action="store_true", help="Exercise SDL input, presentation and dummy audio independently of the GPU")
    parser.add_argument("--frames", type=Path, help="directory for the finite room sequence")
    options = parser.parse_args()
    frames = []
    if options.frames:
        options.frames.mkdir(parents=True, exist_ok=True)
        frames = [str(options.frames.resolve() / "frame-")]
    with tempfile.TemporaryDirectory(prefix="vortex-room-") as directory:
        verify(Path(directory).resolve(), options.engine_build, options.metal, options.config, frames, options.sdl)
