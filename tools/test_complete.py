#!/usr/bin/env python3
"""Verify the combined Cosmic Deception preview archive and native workflows.

This checks the current Windows host. It does not certify clean Windows,
physical editor interaction, internet services or production feature completion.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import struct
import subprocess
import sys
import time
import traceback
import zipfile
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

import package_game
from test_distribution import (
    digest,
    has_embedded_pack,
    portable_editor,
    require,
    run_step,
    safe_members,
    smoke,
    write_json,
)
from test_ui import inspect_png

ROOT_NAME = "CosmicDeception"
GAME_PATH = "Game/CosmicDeception.exe"
PROJECT_PATH = "EditableProject"
RUNTIME_PATH = "EditableProject/runtime/cosmic_debug.exe"
LIMITATIONS = [
    "The release is a preview; the complete production feature set is not accepted.",
    "Tests run on the current development host, not a clean Windows installation.",
    "Headless import/native save-reload does not certify physical editor interaction or human usability.",
    "No WAN, latency/loss, cloud account, moderation or production deployment acceptance is established.",
    "Optional rebuilding changes the extracted project and ordinary engine SCons outputs; it creates no editor package.",
]


def read_json_bytes(data: bytes) -> Any:
    return json.loads(data.decode("utf-8-sig"))


def checked_archive(archive: Path, destination: Path) -> tuple[Path, dict[str, Any]]:
    """Validate every manifest entry and safe path before extracting any bytes."""
    members = safe_members(archive, ROOT_NAME)
    actual_hash = digest(archive)
    sidecar = archive.with_suffix(archive.suffix + ".sha256")
    require(sidecar.is_file(), "Combined archive SHA-256 sidecar is missing")
    checksum = sidecar.read_text(encoding="utf-8-sig").strip().split()
    require(
        len(checksum) == 2 and checksum[0].lower() == actual_hash and checksum[1] == archive.name,
        "Combined archive SHA-256 sidecar does not match",
    )
    require(not destination.exists(), f"Extraction destination already exists: {destination}")
    names = {member.filename for member in members}
    required = {
        "MANIFEST.json",
        "README.md",
        "LIMITATIONS.md",
        "LICENSE.md",
        GAME_PATH,
        RUNTIME_PATH,
        "EditableProject/project.orblit",
        "EditableProject/main.oscn",
        "EditableProject/tools/build_game.ps1",
        "EditableProject/native/cosmic_game/cosmic_runtime.cpp",
    }
    require({f"{ROOT_NAME}/{path}" for path in required} <= names, "Combined archive is missing required files")
    executable_names = sorted(name for name in names if name.lower().endswith(".exe"))
    require(
        executable_names == sorted([f"{ROOT_NAME}/{GAME_PATH}", f"{ROOT_NAME}/{RUNTIME_PATH}"]),
        "Combined archive contains an editor or an unexpected executable",
    )
    with zipfile.ZipFile(archive) as zipped:
        require(zipped.testzip() is None, "Combined archive CRC validation failed")
        manifest = read_json_bytes(zipped.read(f"{ROOT_NAME}/MANIFEST.json"))
        require(isinstance(manifest, dict), "Combined manifest must be an object")
        require(manifest.get("schema_version") == 1, "Unsupported combined manifest schema")
        require(manifest.get("status") == "preview", "Incomplete game must be labeled as a preview")
        require(manifest.get("production_accepted") is False, "Combined manifest incorrectly accepts production")
        require(isinstance(manifest.get("files"), list), "Combined manifest must list all payload files")
        expected = {f"{ROOT_NAME}/MANIFEST.json"}
        for entry in manifest["files"]:
            require(isinstance(entry, dict), "Invalid combined manifest entry")
            relative = entry.get("path")
            require(isinstance(relative, str) and relative != "MANIFEST.json", "Invalid manifest payload path")
            name = f"{ROOT_NAME}/{relative}"
            require(name in names and name not in expected, f"Duplicate or absent manifest payload: {relative}")
            expected.add(name)
            info = zipped.getinfo(name)
            require(info.file_size == entry.get("size_bytes"), f"Payload size mismatch: {relative}")
            hashed = hashlib.sha256()
            with zipped.open(name) as stream:
                for block in iter(lambda: stream.read(1024 * 1024), b""):
                    hashed.update(block)
            require(hashed.hexdigest() == entry.get("sha256"), f"Payload checksum mismatch: {relative}")
        require(expected == names, "Combined archive contains unmanifested payload files")
        game_hash = hashlib.sha256(zipped.read(f"{ROOT_NAME}/{GAME_PATH}")).hexdigest()
        require(manifest.get("executable_sha256") == game_hash, "Combined game hash differs from its manifest")
        screenshots = sorted(
            name for name in names if name.startswith(f"{ROOT_NAME}/Screenshots/") and name.endswith(".png")
        )
        require(len(screenshots) >= 8, "Combined archive must include eight actual native screenshots")
        report_names = [name for name in names if name.startswith(f"{ROOT_NAME}/Reports/") and name.endswith(".json")]
        require(report_names, "Combined archive is missing actual JSON reports")
        verified_game_reports = []
        for name in sorted(report_names):
            report = read_json_bytes(zipped.read(name))
            if (
                isinstance(report, dict)
                and report.get("executable_sha256") == game_hash
                and report.get("passed") is True
            ):
                verified_game_reports.append(name)
        require(len(verified_game_reports) >= 6, "Combined archive lacks six passing reports bound to this game")
        limitation_text = zipped.read(f"{ROOT_NAME}/LIMITATIONS.md").decode("utf-8-sig").lower()
        require(
            "preview" in limitation_text and "unfinished" in limitation_text,
            "Preview limitations must clearly document unfinished work",
        )
        destination.mkdir(parents=True)
        base = destination.resolve()
        for member in members:
            target = destination / Path(*member.filename.split("/"))
            require(target.resolve().is_relative_to(base), f"Unsafe extraction path: {member.filename}")
            target.parent.mkdir(parents=True, exist_ok=True)
            with zipped.open(member) as source, target.open("xb") as output:
                shutil.copyfileobj(source, output, length=1024 * 1024)
    extracted = destination / ROOT_NAME
    for entry in manifest["files"]:
        path = extracted / Path(*entry["path"].split("/"))
        require(
            path.stat().st_size == entry["size_bytes"] and digest(path) == entry["sha256"],
            f"Extracted payload mismatch: {entry['path']}",
        )
    screenshot_results = []
    for name in screenshots:
        path = destination / Path(*name.split("/"))
        info = inspect_png(path)
        screenshot_results.append({"path": name, **info})
    return extracted, {
        "archive": archive.name,
        "sha256": actual_hash,
        "files": len(members),
        "crc": "passed",
        "manifest": "passed",
        "sidecar": "passed",
        "extracted_payload_hashes": "passed",
        "status": manifest["status"],
        "engine_revision": manifest.get("engine_revision"),
        "executable_sha256": game_hash,
        "game_bound_passing_reports": verified_game_reports,
        "screenshots": screenshot_results,
    }


def verify(args: argparse.Namespace, result: dict[str, Any]) -> None:
    output = args.output_dir.resolve()
    archive = args.archive.resolve(strict=True)
    editor = args.editor_exe.resolve(strict=True)
    require(archive.name == "Cosmic-Deception-Complete-Windows-x64.zip", "Unexpected combined archive filename")
    root, checked = checked_archive(archive, output / "extracted")
    result["archive"] = checked
    result["archive_sha256"] = checked["sha256"]
    result["editor_sha256"] = digest(editor)
    game, project, runtime = root / GAME_PATH, root / PROJECT_PATH, root / RUNTIME_PATH
    package_game.pe_imports(game)
    package_game.pe_imports(runtime)
    require(has_embedded_pack(game), "Combined Windows game lacks its embedded native OPCK pack")
    require(
        not has_embedded_pack(runtime),
        "Editable project runtime must load editable native scenes, not an embedded pack",
    )
    result["executable_sha256"] = digest(game)
    result["project_runtime_sha256"] = digest(runtime)
    result["steps"]["renamed_windows_game_smoke"] = smoke(game, output / "game-smoke")
    import_directory = output / "project-import"
    command = [
        str(editor),
        "--headless",
        "--log-file",
        str(import_directory / "engine.log"),
        "--path",
        str(project),
        "--editor",
        "--import",
    ]
    result["steps"]["editable_project_editor_import"] = run_step(command, import_directory, project, 180)
    result["steps"]["editable_project_runtime_smoke"] = smoke(runtime, output / "project-smoke", project)
    if args.rebuild:
        require(args.engine_root is not None, "--rebuild requires --engine-root")
        engine = args.engine_root.resolve(strict=True)
        require((engine / "build_engine.py").is_file(), "Engine root must contain build_engine.py")
        shell = shutil.which("powershell.exe") or shutil.which("pwsh")
        require(shell is not None, "PowerShell is required to rebuild this Windows project")
        rebuilt = output / "rebuilt-game"
        command = [
            str(shell),
            "-NoLogo",
            "-NonInteractive",
            "-ExecutionPolicy",
            "Bypass",
            "-File",
            str(project / "tools/build_game.ps1"),
            "-EngineRoot",
            str(engine),
            "-EditorExe",
            str(editor),
            "-PythonExe",
            sys.executable,
            "-OutputDirectory",
            str(rebuilt),
            "-Jobs",
            "4",
            "-Smoke",
        ]
        result["steps"]["extracted_source_rebuild"] = run_step(command, output / "project-rebuild", project, 1200)
        rebuilt_game = rebuilt / "UGN-Cosmic-Deception.exe"
        require(
            rebuilt_game.is_file() and has_embedded_pack(rebuilt_game),
            "Extracted rebuild did not export its native game",
        )
        result["steps"]["rebuilt_windows_game_smoke"] = smoke(rebuilt_game, output / "rebuilt-smoke")
        result["rebuilt_executable_sha256"] = digest(rebuilt_game)
        result["rebuild_performed"] = True
    else:
        result["rebuild_performed"] = False
    result["passed"] = True


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", required=True, type=Path)
    parser.add_argument("--editor-exe", required=True, type=Path)
    parser.add_argument("--output-dir", required=True, type=Path)
    parser.add_argument("--engine-root", type=Path)
    parser.add_argument("--rebuild", action="store_true")
    args = parser.parse_args()
    if args.rebuild and args.engine_root is None:
        parser.error("--rebuild requires --engine-root")
    output = args.output_dir.resolve()
    if output.exists() and (not output.is_dir() or any(output.iterdir())):
        print("--output-dir must be new or empty; existing results are never replaced.", file=sys.stderr)
        return 2
    output.mkdir(parents=True, exist_ok=True)
    result: dict[str, Any] = {
        "schema_version": 1,
        "passed": False,
        "scope": "Combined preview safe extraction, renamed native Windows smoke, editable native project import/runtime and optional source rebuild on the current host",
        "generated_utc": datetime.now(timezone.utc).isoformat(),
        "harness_sha256": digest(Path(__file__)),
        "steps": {},
        "limitations": LIMITATIONS,
    }
    began = time.monotonic()
    try:
        with portable_editor(args.editor_exe.resolve(strict=True), result):
            verify(args, result)
    except (
        AssertionError,
        OSError,
        ValueError,
        TypeError,
        RuntimeError,
        KeyError,
        struct.error,
        zipfile.BadZipFile,
        subprocess.SubprocessError,
    ) as error:
        result["error"] = str(error)
        result["traceback"] = traceback.format_exc()
    result["elapsed_seconds"] = round(time.monotonic() - began, 3)
    write_json(output / "result.json", result)
    print(json.dumps(result, indent=2))
    return 0 if result["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
