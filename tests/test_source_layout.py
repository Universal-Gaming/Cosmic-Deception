"""Regressions for an independent game repository containing a separate SDK checkout."""

from __future__ import annotations

import importlib.util
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

PROJECT = Path(__file__).resolve().parents[1]


def load_tool(name: str):
    spec = importlib.util.spec_from_file_location(name, PROJECT / "tools" / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


VALIDATOR = load_tool("validate_content")
PACKAGER = load_tool("package_game")
with mock.patch.object(sys, "path", [str(PROJECT / "tools"), *sys.path]):
    COMPLETE_PACKAGER = load_tool("package_complete")


class SourceLayoutTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary = tempfile.TemporaryDirectory(prefix="cosmic-source-layout-")
        self.addCleanup(self.temporary.cleanup)
        self.project = Path(self.temporary.name).resolve()
        self.write("main.oscn", '[orb_scene format=3]\nasset="res://assets/panel.ores"\n')
        self.write("assets/panel.ores", '[orb_resource format=3]\ntexture="res://assets/icon.svg"\n')
        self.write("assets/icon.svg", '<svg xmlns="http://www.w3.org/2000/svg" width="1" height="1"/>\n')

    def write(self, name: str, content: str) -> None:
        path = self.project / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8")

    def test_authored_references_are_counted(self) -> None:
        self.write("maps/extra.oscn", '[orb_scene format=3]\nasset="res://assets/panel.ores"\n')
        self.assertEqual(VALIDATOR.resource_references(self.project), 3)

    def test_ignored_sdk_and_cache_directories_are_pruned(self) -> None:
        forbidden = {"_engine", ".git", ".orblit", "Build", "runtime", "__pycache__"}
        for name in forbidden:
            self.write(name + "/samples/broken.oscn", 'asset="res://../missing-outside.svg"\n')
        self.write("custom-sdk/.oignore", "")
        self.write("custom-sdk/samples/broken.ores", 'asset="res://missing-custom-sdk.svg"\n')
        scandir = os.scandir

        def guarded_scandir(path):
            if Path(path).name in forbidden | {"custom-sdk"}:
                self.fail("Ignored directory was traversed: " + str(path))
            return scandir(path)

        with mock.patch("os.scandir", side_effect=guarded_scandir):
            self.assertEqual(VALIDATOR.resource_references(self.project), 2)

    def test_authored_missing_map_resource_still_fails(self) -> None:
        self.write("maps/broken.oscn", '[orb_scene format=3]\nasset="res://assets/missing.svg"\n')
        with self.assertRaisesRegex(ValueError, "Missing native resource"):
            VALIDATOR.resource_references(self.project)

    def test_authored_reference_cannot_escape_project(self) -> None:
        self.write("maps/broken.oscn", '[orb_scene format=3]\nasset="res://../outside.svg"\n')
        with self.assertRaisesRegex(ValueError, "escapes project"):
            VALIDATOR.resource_references(self.project)

    def test_packaging_retains_sdk_recipe_and_source_metadata(self) -> None:
        self.write(".gitignore", "_engine/\nBuild/\n")
        self.write(".gitattributes", "* text=auto eol=lf\n")
        self.write(".github/workflows/windows.yml", "name: game\n")
        self.write("publishing/engine-compatibility.json", '{"schema_version":1}\n')
        self.write("publishing/ugn-engine-cosmic.patch", "patch content\n")
        self.write("tools/.oignore", "")
        self.write("tools/rebuild.py", "print('source')\n")
        self.write("tools/.env", "private fixture; must not be packaged\n")
        self.write("_engine/engine/unrelated.cpp", "SDK dependency; must not be packaged\n")
        self.write("Build/export.exe", "generated; must not be packaged\n")
        self.write("runtime/cosmic_debug.exe", "verified runtime fixture\n")
        scandir = os.scandir

        def guarded_scandir(path):
            if Path(path).name in {"_engine", "Build"}:
                self.fail("Ignored package directory was traversed: " + str(path))
            return scandir(path)

        with mock.patch("os.scandir", side_effect=guarded_scandir):
            files = {path.relative_to(self.project).as_posix() for path in PACKAGER.source_files(self.project)}
        self.assertTrue(
            {
                ".gitignore",
                ".gitattributes",
                ".github/workflows/windows.yml",
                "publishing/engine-compatibility.json",
                "publishing/ugn-engine-cosmic.patch",
                "tools/.oignore",
                "tools/rebuild.py",
                "runtime/cosmic_debug.exe",
            }
            <= files
        )
        self.assertNotIn("tools/.env", files)
        self.assertFalse(any(name.startswith(("_engine/", "Build/")) for name in files))

    def overlay_fixture(self) -> tuple[Path, Path]:
        source, editable = self.project / "overlay-source", self.project / "overlay-target"
        for relative, text in {
            "project.orblit": "config_version=5\n",
            "native/cosmic_game/game.cpp": "void game() {}\n",
            "assets/icon.svg": '<svg xmlns="http://www.w3.org/2000/svg"/>\n',
        }.items():
            for root in (source, editable):
                target = root / relative
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text(text, encoding="utf-8")
        return source, editable

    def test_complete_overlay_prunes_sdk_and_build_before_scanning(self) -> None:
        source, editable = self.overlay_fixture()
        for name in ("_engine", "Build", ".orblit", ".ruff_cache"):
            sentinel = source / name / "must-not-be-exported.txt"
            sentinel.parent.mkdir(parents=True)
            sentinel.write_text("SDK/cache sentinel", encoding="utf-8")
        for relative in ("publishing/engine-compatibility.json", ".github/workflows/preview.yml", "tools/.env"):
            target = source / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text("source fixture", encoding="utf-8")
        scandir = os.scandir

        def guarded_scandir(path):
            if Path(path).name in {"_engine", "Build", ".orblit", ".ruff_cache"}:
                self.fail("Ignored complete-overlay directory was traversed: " + str(path))
            return scandir(path)

        with mock.patch("os.scandir", side_effect=guarded_scandir):
            result = COMPLETE_PACKAGER.overlay_source(source, editable)
        self.assertTrue(result["tested_game_inputs_unchanged"])
        self.assertTrue((editable / "publishing/engine-compatibility.json").is_file())
        self.assertTrue((editable / ".github/workflows/preview.yml").is_file())
        self.assertFalse((editable / "tools/.env").exists())
        self.assertFalse(any((editable / name).exists() for name in ("_engine", "Build", ".orblit", ".ruff_cache")))

    def test_complete_overlay_rejects_changed_native_source(self) -> None:
        source, editable = self.overlay_fixture()
        original = (editable / "native/cosmic_game/game.cpp").read_bytes()
        (source / "native/cosmic_game/game.cpp").write_text("void game() { changed(); }\n", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Untested game input"):
            COMPLETE_PACKAGER.overlay_source(source, editable)
        self.assertEqual((editable / "native/cosmic_game/game.cpp").read_bytes(), original)

    def test_complete_overlay_rejects_missing_tested_asset(self) -> None:
        source, editable = self.overlay_fixture()
        (source / "assets/icon.svg").unlink()
        with self.assertRaisesRegex(ValueError, "missing tested native code, maps, assets"):
            COMPLETE_PACKAGER.overlay_source(source, editable)


if __name__ == "__main__":
    unittest.main()
