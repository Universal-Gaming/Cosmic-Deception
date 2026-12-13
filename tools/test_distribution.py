#!/usr/bin/env python3
"""Verify extracted Windows/project ZIPs using the native runtime and editor.

This is a host-local archive/import/runtime/rebuild regression. It does not
certify a clean Windows installation, physical editor interaction or WAN play.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import stat
import struct
import subprocess
import sys
import time
import traceback
import unicodedata
import zipfile
from contextlib import contextmanager
from datetime import datetime, timezone
from pathlib import Path, PurePosixPath
from typing import Any

import package_game

MARKERS = ("COSMIC_TASK_INPUT_OK", "COSMIC_MAP_ROUNDTRIP_OK", "COSMIC_SMOKE_OK")
ANSI = re.compile(r"\x1b\[[0-9;]*m")
DIAGNOSTICS = re.compile(r"(?m)^\s*(?:ERROR|WARNING|SCRIPT ERROR|USER ERROR):.*$")
IMPORT_FAILURE = re.compile(
    r"Error importing|Parse Error|Failed loading resource|Failed to load resource|Unknown (?:class|resource type)|Cannot open .*res://",
    re.I,
)
DOS_NAME = re.compile(r"^(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\.|$)", re.I)
LIMITATIONS = [
    "Tests run on the current development host, not a clean Windows installation.",
    "Headless native import and scene save/reload do not certify physical editor mouse interaction or visual polish.",
    "No WAN connectivity, packet-loss, latency, account service, moderation or production deployment acceptance is established.",
    "Optional rebuild changes only the extracted project/runtime and the selected engine's ordinary SCons outputs; no editor package is generated.",
]


def require(condition: object, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def digest(path: Path) -> str:
    result = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            result.update(chunk)
    return result.hexdigest()


def write_json(path: Path, data: object) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8", newline="\n")


def safe_members(archive: Path, root_name: str) -> list[zipfile.ZipInfo]:
    """Reject paths that can escape, collide or act as Windows device streams."""
    with zipfile.ZipFile(archive) as zipped:
        members = zipped.infolist()
    require(0 < len(members) <= 50000, f"Invalid archive entry count: {archive.name}")
    total = 0
    seen: set[str] = set()
    for member in members:
        name = member.filename
        require(name and "\\" not in name and "\x00" not in name, f"Unsafe ZIP filename: {name!r}")
        require(member.orig_filename == name, f"ZIP filename was truncated: {name!r}")
        parts = name.split("/")
        require(parts[0] == root_name and len(parts) > 1, f"Unexpected archive root: {name}")
        require(all(part not in {"", ".", ".."} for part in parts), f"Unsafe ZIP path: {name}")
        require(not PurePosixPath(name).is_absolute(), f"Absolute ZIP path: {name}")
        require(
            all(
                not any(ord(char) < 32 or char in ':<>"|?*' for char in part)
                and not part.endswith((" ", "."))
                and not DOS_NAME.match(part)
                for part in parts
            ),
            f"Unsupported Windows ZIP path: {name}",
        )
        canonical = unicodedata.normalize("NFC", name).casefold()
        require(canonical not in seen, f"Colliding ZIP filenames: {name}")
        seen.add(canonical)
        mode = member.external_attr >> 16
        require(
            stat.S_IFMT(mode) in (0, stat.S_IFREG) and not member.is_dir(),
            f"ZIP payload must contain regular files: {name}",
        )
        require(not member.flag_bits & 1, f"Encrypted ZIP payload is unsupported: {name}")
        require(0 <= member.file_size <= 1024 * 1024 * 1024, f"Oversized ZIP payload: {name}")
        total += member.file_size
        require(total <= 2 * 1024 * 1024 * 1024, f"Archive exceeds extraction capacity: {archive.name}")
    return members


def extract_verified(
    archive: Path, destination: Path, root_name: str, required: set[str]
) -> tuple[Path, dict[str, Any]]:
    members = safe_members(archive, root_name)
    checked = package_game.verify_archive(archive, root_name, required | {"MANIFEST.json"})
    sidecar = archive.with_suffix(archive.suffix + ".sha256")
    if sidecar.is_file():
        checksum = sidecar.read_text(encoding="utf-8-sig").strip().split()
        require(
            len(checksum) == 2 and checksum[0].lower() == checked["sha256"] and checksum[1] == archive.name,
            f"ZIP checksum sidecar mismatch: {archive.name}",
        )
        checked["checksum_sidecar"] = "passed"
    else:
        checked["checksum_sidecar"] = "not provided; actual archive SHA-256 recorded"
    require(
        not destination.exists(), f"Extraction directory already exists; choose a fresh --output-dir: {destination}"
    )
    destination.mkdir(parents=True)
    destination_root = destination.resolve()
    with zipfile.ZipFile(archive) as zipped:
        for member in members:
            target = destination / Path(*member.filename.split("/"))
            require(
                target.resolve().is_relative_to(destination_root),
                f"ZIP extraction escaped its destination: {member.filename}",
            )
            target.parent.mkdir(parents=True, exist_ok=True)
            with zipped.open(member) as source, target.open("xb") as output:
                shutil.copyfileobj(source, output, length=1024 * 1024)
    root = destination / root_name
    manifest = json.loads((root / "MANIFEST.json").read_text(encoding="utf-8"))
    for entry in manifest["files"]:
        target = root / Path(*entry["path"].split("/"))
        require(
            target.is_file() and target.stat().st_size == entry["size_bytes"] and digest(target) == entry["sha256"],
            f"Extracted payload differs from manifest: {entry['path']}",
        )
    checked["extracted_payload_hashes"] = "passed"
    checked["extraction_directory"] = str(root)
    checked["engine_revision"] = manifest.get("engine_revision")
    return root, checked


@contextmanager
def portable_editor(editor: Path, result: dict[str, Any]):
    marker = next((editor.parent / name for name in ("._sc_", "_sc_") if (editor.parent / name).is_file()), None)
    created = marker is None
    content = b"Created temporarily by Cosmic Deception extracted-distribution validation.\n"
    if created:
        marker = editor.parent / "._sc_"
        with marker.open("xb") as stream:
            stream.write(content)
    assert marker is not None
    result["editor_portable_mode"] = {
        "marker": str(marker),
        "created_for_this_run": created,
        "cache_directory": str(editor.parent / "editor_data"),
    }
    try:
        yield
    finally:
        if created and marker.is_file() and marker.read_bytes() == content:
            marker.unlink()


def has_embedded_pack(executable: Path) -> bool:
    """Check native OPCK footer/PE pck section, excluding the empty template stub."""
    with executable.open("rb") as binary:
        header = binary.read(64)
        require(len(header) == 64 and header[:2] == b"MZ", f"Not a Windows PE file: {executable}")
        pe_offset = struct.unpack_from("<I", header, 60)[0]
        binary.seek(pe_offset)
        pe = binary.read(24)
        require(len(pe) == 24 and pe[:4] == b"PE\0\0", f"Invalid Windows PE header: {executable}")
        sections = struct.unpack_from("<H", pe, 6)[0]
        optional_size = struct.unpack_from("<H", pe, 20)[0]
        binary.seek(pe_offset + 24 + optional_size)
        table = binary.read(sections * 40)
        require(len(table) == sections * 40, f"Invalid PE section table: {executable}")
        for index in range(sections):
            section = table[index * 40 : (index + 1) * 40]
            if section[:8].rstrip(b"\0") != b"pck":
                continue
            raw_size, raw_offset = struct.unpack_from("<II", section, 16)
            if raw_size:
                binary.seek(raw_offset)
                prefix = binary.read(min(raw_size, 16))
                if b"OPCK" in prefix:
                    return True
        binary.seek(-4, 2)
        return binary.read(4) == b"OPCK"


def run_step(
    command: list[str], directory: Path, cwd: Path, timeout: float, markers: tuple[str, ...] = ()
) -> dict[str, Any]:
    directory.mkdir(parents=True, exist_ok=False)
    stdout, stderr = directory / "stdout.log", directory / "stderr.log"
    began = time.monotonic()
    flags = subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0
    with stdout.open("w", encoding="utf-8") as output, stderr.open("w", encoding="utf-8") as errors:
        process = subprocess.Popen(
            command, cwd=cwd, stdout=output, stderr=errors, stdin=subprocess.DEVNULL, creationflags=flags
        )
        try:
            code = process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=15)
            raise AssertionError(f"Process exceeded {timeout}s; inspect {directory}") from None
    combined = ANSI.sub(
        "",
        stdout.read_text(encoding="utf-8", errors="replace")
        + "\n"
        + stderr.read_text(encoding="utf-8", errors="replace"),
    )
    engine_log = directory / "engine.log"
    if engine_log.is_file():
        combined += "\n" + ANSI.sub("", engine_log.read_text(encoding="utf-8", errors="replace"))
    result = {
        "command": command,
        "cwd": str(cwd),
        "exit_code": code,
        "elapsed_seconds": round(time.monotonic() - began, 3),
        "required_markers": list(markers),
        "observed_markers": [marker for marker in markers if marker in combined],
        "diagnostics": sorted(set(DIAGNOSTICS.findall(combined))),
        "stdout": str(stdout),
        "stderr": str(stderr),
        "passed": code == 0 and all(marker in combined for marker in markers),
    }
    if markers:
        result["passed"] = result["passed"] and not re.search(r"(?m)^\s*(?:ERROR|SCRIPT ERROR|USER ERROR):", combined)
    else:
        result["passed"] = result["passed"] and not IMPORT_FAILURE.search(combined)
    write_json(directory / "result.json", result)
    require(result["passed"], f"Native step failed; inspect {directory / 'result.json'}")
    return result


def smoke(executable: Path, directory: Path, project: Path | None = None) -> dict[str, Any]:
    command = [str(executable), "--headless", "--audio-driver", "Dummy", "--log-file", str(directory / "engine.log")]
    if project:
        command += ["--path", str(project)]
    command += ["--", "--cosmic-smoke", f"--cosmic-profile={directory / 'profile.cfg'}"]
    result = run_step(command, directory, project or executable.parent, 120, MARKERS)
    result["executable_sha256"] = digest(executable)
    task_report = json.loads((directory / "task-input-tests.json").read_text(encoding="utf-8"))
    require(
        task_report.get("passed") is True and len(task_report.get("cases", [])) == 120,
        "Native task input report does not establish 120 passed cases",
    )
    require(
        task_report.get("executable_sha256") == result["executable_sha256"],
        "Native task input report describes a different executable",
    )
    roundtrips = sorted((directory / "native-roundtrip").glob("*.oscn"))
    require(
        len(roundtrips) == 4 and all(path.read_text(encoding="utf-8").startswith("[orb_scene ") for path in roundtrips),
        "Native map roundtrip did not produce four native scenes",
    )
    require((directory / "profile.cfg").is_file(), "Native settings roundtrip did not save its workspace profile")
    result["task_mouse_input_cases"] = 120
    result["roundtrip_scenes"] = [{"path": str(path), "sha256": digest(path)} for path in roundtrips]
    result["profile_sha256"] = digest(directory / "profile.cfg")
    write_json(directory / "result.json", result)
    return result


def verify(args: argparse.Namespace, result: dict[str, Any]) -> None:
    output = args.output_dir.resolve()
    editor = args.editor_exe.resolve(strict=True)
    windows_zip, project_zip = args.windows_zip.resolve(strict=True), args.project_zip.resolve(strict=True)
    result.update({
        "editor_sha256": digest(editor),
        "windows_zip_sha256": digest(windows_zip),
        "project_zip_sha256": digest(project_zip),
    })
    windows, windows_checked = extract_verified(
        windows_zip,
        output / "windows-extracted",
        "UGN-Cosmic-Deception",
        {"UGN-Cosmic-Deception.exe", "README.md", "LICENSE.md", "docs/VALIDATION.md"},
    )
    result["archives"].append(windows_checked)
    project, project_checked = extract_verified(
        project_zip,
        output / "project-extracted",
        "CosmicDeception",
        {
            "project.orblit",
            "main.oscn",
            "runtime/cosmic_debug.exe",
            "tools/build_game.ps1",
            "native/cosmic_game/cosmic_tasks.cpp",
        },
    )
    result["archives"].append(project_checked)
    game, runtime = windows / "UGN-Cosmic-Deception.exe", project / "runtime/cosmic_debug.exe"
    package_game.pe_imports(game)
    package_game.pe_imports(runtime)
    require(has_embedded_pack(game), "Extracted Windows game does not contain a native OPCK pack")
    require(
        not has_embedded_pack(runtime),
        "Editable project runtime contains an embedded pack instead of loading native scene sources",
    )
    result["executable_sha256"] = digest(game)
    result["project_runtime_sha256"] = digest(runtime)
    windows_manifest = json.loads((windows / "MANIFEST.json").read_text(encoding="utf-8"))
    project_manifest = json.loads((project / "MANIFEST.json").read_text(encoding="utf-8"))
    require(
        windows_manifest.get("engine_revision") == project_manifest.get("engine_revision"),
        "Distribution archives describe different engine revisions",
    )
    require(
        windows_manifest.get("executable_sha256") == result["executable_sha256"],
        "Windows manifest executable hash is stale",
    )
    require(
        project_manifest.get("runtime_sha256") == result["project_runtime_sha256"],
        "Project manifest runtime hash is stale",
    )
    result["engine_revision"] = windows_manifest.get("engine_revision")
    result["game_pack_embedded"] = True
    result["project_runtime_pack_embedded"] = False
    result["steps"]["extracted_windows_smoke"] = smoke(game, output / "windows-smoke")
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
    result["steps"]["extracted_project_editor_import"] = run_step(command, import_directory, project, 180)
    result["steps"]["extracted_project_runtime_smoke"] = smoke(runtime, output / "project-smoke", project)
    if args.rebuild:
        require(args.engine_root is not None, "--rebuild requires --engine-root with compatible UGN Engine source")
        engine = args.engine_root.resolve(strict=True)
        require((engine / "build_engine.py").is_file(), "--engine-root does not contain UGN Engine build_engine.py")
        shell = shutil.which("powershell.exe") or shutil.which("pwsh")
        require(shell is not None, "PowerShell is required for the optional Windows native rebuild")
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
        result["steps"]["extracted_project_rebuild"] = run_step(command, output / "project-rebuild", project, 1200)
        rebuilt_game = rebuilt / "UGN-Cosmic-Deception.exe"
        require(
            rebuilt_game.is_file() and has_embedded_pack(rebuilt_game),
            "Extracted project rebuild did not produce an embedded-pack Windows game",
        )
        result["steps"]["rebuilt_game_smoke"] = smoke(rebuilt_game, output / "rebuilt-smoke")
        result["rebuilt_executable_sha256"] = digest(rebuilt_game)
        result["rebuilt_project_runtime_sha256"] = digest(runtime)
        result["rebuild_performed"] = True
    else:
        result["rebuild_performed"] = False
    result["passed"] = True


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--windows-zip", required=True, type=Path)
    parser.add_argument("--project-zip", required=True, type=Path)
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
        "scope": "Verified ZIP extraction, native Windows smoke, generic editor import, native project-template smoke and optional source rebuild on the current host",
        "generated_utc": datetime.now(timezone.utc).isoformat(),
        "harness_sha256": digest(Path(__file__)),
        "archives": [],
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
