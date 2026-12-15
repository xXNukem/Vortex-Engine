"""Regression controls for installed-client isolation and missing coverage."""
import json
import shlex
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
import xml.etree.ElementTree as ET
from check_room import check_headers, check_cases, check_results, inspect_client, toolchain_roots, by_architecture


class RoomIsolation(unittest.TestCase):
    def test_includes(self):
        with tempfile.TemporaryDirectory() as work:
            siblings = Path(work).resolve() / "vortex"
            checkout = siblings / "engine"
            sdk = siblings / "compiler/include"
            client = siblings / "room"
            install = siblings / "install"

            def fixture(path):
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(b"// isolated fixture")
                return path

            def inspect(path, *roots):
                check_headers([path], client, install, [sdk, *roots], checkout)

            # A real compiler path can be under ROOT.parent or have an ancestor named vortex.
            inspect(fixture(sdk / "c++/v1/vector"))
            inspect(fixture(client / "data.h"))
            fixture(checkout / "include/vortex/api.h")
            inspect(fixture(install / "include/vortex/api.h"))
            for path in [siblings / "other-game/include/state.h", siblings / "build/generated.h",
                         sdk / "vortex/private.h", install / "include/vortex/extra.h",
                         install / "src/detail.h", checkout / "src/internal.h"]:
                with self.subTest(path=path), self.assertRaisesRegex(ValueError, path.name):
                    inspect(fixture(path))
            with self.assertRaisesRegex(ValueError, "internal.h"):
                inspect(checkout / "src/internal.h", checkout / "src")
            with self.assertRaisesRegex(ValueError, "api.h"):
                inspect(checkout / "include/vortex/api.h", checkout / "include")
            (install / "include/vortex/api.h").write_bytes(b"// changed")
            with self.assertRaisesRegex(ValueError, "api.h"):
                inspect(install / "include/vortex/api.h")

    def test_imports_and_sources(self):
        with tempfile.TemporaryDirectory() as work:
            root = Path(work).resolve()
            source, prefix, build = root / "client", root / "package", root / "build"
            for directory in (source, prefix, build):
                directory.mkdir()
            for filename in ("compiler-includes.txt", "compiler-libdirs.txt"):
                (build / filename).write_text("")
            artifacts = [prefix / f"{component}.lib" for component in ("CPU", "Audio")]
            for library in artifacts:
                library.touch()
            (build / "vortex-artifacts-Release.txt").write_text(
                "".join(f"{p.stem}={p}\n" for p in artifacts))
            for unit in ("main", "cases"):
                path = source / f"{unit}.cpp"
                path.touch()
                (build / f"includes-{unit}.json").write_text(json.dumps(
                    {"Data": {"Source": str(path), "Includes": []}}))

            def target(items):
                libraries = [{"role": "libraries", "fragment": f'"{path}"'} for path in items]
                return {"type": "EXECUTABLE", "link": {"commandFragments": libraries}}

            def inspect(room):
                with patch("check_room.model", return_value={"room": room, "room_cases": target(artifacts)}):
                    inspect_client(build, source, prefix, "Release")

            inspect(target(artifacts))
            # Linking in room_cases alone is insufficient.
            with self.assertRaisesRegex(ValueError, "did not link"):
                inspect(target(artifacts[1:]))
            foreign = root / "alternate.lib"
            foreign.touch()
            with self.assertRaisesRegex(ValueError, "Undeclared library"):
                inspect(target([*artifacts, foreign]))
            # A missing unit on one route cannot be compensated by another.
            imported = build / "vortex-artifacts-Release.txt"
            paths = imported.read_text()
            imported.write_text(paths.replace(str(artifacts[1]), str(foreign)))
            with self.assertRaisesRegex(ValueError, "imported Vortex libraries"):
                inspect(target([artifacts[0], foreign]))
            imported.write_text(paths)
            (build / "includes-main.json").write_text((build / "includes-cases.json").read_text())
            with self.assertRaisesRegex(ValueError, "duplicate client source"):
                inspect(target(artifacts))
            (build / "includes-main.json").unlink()
            with self.assertRaisesRegex(ValueError, "Missing compiled"):
                inspect(target(artifacts))

            # Some toolchains only emit compile_commands.json. A second
            # architecture cannot hide an extra dependency in a single TU.
            (build / "includes-cases.json").unlink()
            commands = []
            for name in ("cases", "main"):
                path = source / f"{name}.cpp"
                commands.append({"file": str(path), "directory": str(build),
                                 "arguments": ["c++", "-arch", "one", "-arch", "two", "-c", str(path)]})
            (build / "compile_commands.json").write_text(json.dumps(commands))
            with patch("check_room.run") as scan, patch("check_room.toolchain_roots", return_value=[]), \
                    patch("check_room.sys.platform", "linux"):
                scan.return_value.stdout = "room:"
                inspect(target(artifacts))
                self.assertEqual(scan.call_count, 4)
                cross = root / "forbidden.h"
                cross.touch()
                scan.side_effect = [subprocess.CompletedProcess([], 0, stdout="room:"),
                                    subprocess.CompletedProcess([], 0, stdout=f"room: {shlex.quote(cross.as_posix())}")]
                with self.assertRaisesRegex(ValueError, "forbidden.h"):
                    inspect(target(artifacts))

    def test_driver_search(self):
        with tempfile.TemporaryDirectory() as work:
            root = Path(work).resolve()
            search = ("#include <...> search starts here:\n sdk/include\n"
                      " sdk/System/Frameworks (framework directory)\nEnd of search list.\n")
            with patch.dict("os.environ", {"CPATH": str(root / "foreign")}), patch("check_room.run") as run:
                run.return_value.stderr = search
                settings = root / "share/asan_ignorelist.txt"
                settings.parent.mkdir()
                settings.touch()
                run.return_value.stdout = "room: share/asan_ignorelist.txt"
                roots = toolchain_roots(["c++", "-isystem", "foreign", "-Iprivate",
                                         "-fsanitize=address", "-fsanitize-ignorelist=local.txt"], root)
                self.assertEqual(roots, [root / "sdk/include", root / "sdk/System/Frameworks", settings])
                self.assertIn("-fsanitize=address", run.call_args.args[0])
                self.assertNotIn("-fsanitize-ignorelist=local.txt", run.call_args.args[0])
                hidden = settings.with_name("game.h")
                hidden.touch()
                check_headers([settings], root / "client", root / "install", roots)
                with self.assertRaisesRegex(ValueError, "game.h"):
                    check_headers([hidden], root / "client", root / "install", roots)
                self.assertNotIn("CPATH", run.call_args.kwargs["env"])
                self.assertNotIn("foreign", run.call_args.args[0])
                self.assertNotIn("-Iprivate", run.call_args.args[0])

    def test_architectures(self):
        base = ["c++", "-isystem", "include", "main.cpp"]
        self.assertEqual(by_architecture(base), [base])
        commands = by_architecture(["c++", "-arch", "x86_64", *base[1:], "-arch", "arm64"])
        self.assertEqual(commands, [[*base, "-arch", "x86_64"], [*base, "-arch", "arm64"]])

    def test_mandatory(self):
        required = {"room_run"}
        check_cases({"tests": [{"name": "room_run"}]}, required)
        for tests in [[], [{"name": "different"}], [{"name": "room_run",
                      "properties": [{"name": "DISABLED", "value": True}]}]]:
            with self.assertRaisesRegex(ValueError, "room_run"):
                check_cases({"tests": tests}, required)
        check_results(ET.fromstring('<testcase name="room_run" status="run"/>'), required)
        for case in ['<testsuite/>', '<testcase name="room_run" status="notrun"/>',
                     *[f'<testcase name="room_run"><{tag}/></testcase>' for tag in ("skipped", "failure", "error")]]:
            with self.assertRaisesRegex(ValueError, "room_run"):
                check_results(ET.fromstring(case), required)


if __name__ == "__main__":
    unittest.main()
