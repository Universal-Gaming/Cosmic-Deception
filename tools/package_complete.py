#!/usr/bin/env python3
"""Package the verified Windows game and editable project as one preview ZIP.

The word Complete belongs to the requested archive basename. This tool never
marks the unfinished game as a production-complete release.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import zipfile
from datetime import datetime, timezone
from pathlib import Path, PurePosixPath
from tempfile import TemporaryDirectory
from typing import Any

import package_game
import test_distribution

PROJECT = Path(__file__).resolve().parents[1]
CREATOR = "ugn-cosmic-complete-packager-v1"
ARCHIVE_NAME = "Cosmic-Deception-Complete-Windows-x64.zip"
ROOT_NAME = "CosmicDeception"
REPORTS = (
    "smoke.json",
    "network-tests.json",
    "task-input-tests.json",
    "native-client-verified/result.json",
    "profile-verified/result.json",
    "visual-hidden/capture-summary.json",
)
SCREENSHOTS = {
    "main": "main.png",
    "practice": "practice.png",
    "settings": "settings.png",
    "game-map-0": "nebula-vanguard.png",
    "game-map-1": "lunar-outpost-7.png",
    "game-map-2": "blackstar-station.png",
    "game-map-3": "crimson-colony.png",
    "task": "task.png",
}
OMIT_DIRECTORIES = {
    ".git",
    ".orblit",
    ".godot",
    ".venv",
    "__pycache__",
    ".pytest_cache",
    "node_modules",
    "build",
    "reports",
    "_engine",
    ".cache",
    ".mypy_cache",
    ".ruff_cache",
}
OMIT_SUFFIXES = {".obj", ".o", ".lib", ".exp", ".pdb", ".pyc", ".log", ".import", ".uid", ".zip", ".tmp"}


def require(condition: object, message: str) -> None:
    if not condition:
        raise ValueError(message)


def digest(path: Path) -> str:
    return test_distribution.digest(path)


def read_json(path: Path) -> dict[str, Any]:
    data = json.loads(path.read_text(encoding="utf-8-sig"))
    require(isinstance(data, dict), f"JSON object required: {path}")
    return data


def write_json(path: Path, data: object) -> None:
    test_distribution.write_json(path, data)


def manifest_for(stage: Path, metadata: dict[str, object]) -> dict[str, object]:
    document = package_game.manifest(stage, metadata)
    # Nested project/provenance manifests are ordinary payloads. Only this
    # stage's own manifest is self-referential and excluded from its file list.
    document["files"] = [
        {"path": path.relative_to(stage).as_posix(), "size_bytes": path.stat().st_size, "sha256": digest(path)}
        for path in sorted(stage.rglob("*"))
        if path.is_file() and path != stage / "MANIFEST.json"
    ]
    return document


def copy_tree(source: Path, destination: Path) -> None:
    for path in sorted(source.rglob("*")):
        require(not path.is_symlink(), f"Symlinks are not package payloads: {path}")
        if path.is_file():
            package_game.copy_file(path, destination / path.relative_to(source))


def critical(path: str) -> bool:
    return path.startswith(("native/", "assets/", "maps/", "content/")) or path in {
        "project.orblit",
        "main.oscn",
        "export_presets.cfg",
    }


def overlay_source(source: Path, editable: Path) -> dict[str, object]:
    """Add dedicated-repository tooling while retaining the tested game inputs."""
    source = source.resolve(strict=True)
    require((source / "project.orblit").is_file(), "--source-project must be the native game project root")
    expected = {
        path.relative_to(editable).as_posix(): digest(path)
        for path in editable.rglob("*")
        if path.is_file()
        and critical(path.relative_to(editable).as_posix())
        and path.suffix.casefold() not in OMIT_SUFFIXES
    }
    selected: list[tuple[Path, str]] = []
    sensitive_directories = {".aws", ".ssh", ".codex", ".agents"}
    for directory, folders, filenames in os.walk(source, topdown=True, followlinks=False):
        base = Path(directory)
        # Prune before descent: a prepared SDK may be much larger than the
        # authored project, and should never enter the release source overlay.
        folders[:] = sorted(name for name in folders if name.casefold() not in OMIT_DIRECTORIES | sensitive_directories)
        for name in folders:
            require(
                not (base / name).is_symlink(),
                f"Source overlay contains a symlink: {(base / name).relative_to(source)}",
            )
        for filename in sorted(filenames):
            path = base / filename
            relative = path.relative_to(source)
            require(not path.is_symlink(), f"Source overlay contains a symlink: {relative}")
            if not path.is_file() or path.suffix.casefold() in OMIT_SUFFIXES:
                continue
            if relative.parts[0] in sensitive_directories or relative.name.startswith(".env"):
                continue
            if path.suffix.casefold() in {".exe", ".dll", ".pfx", ".p12", ".key", ".pem"}:
                continue
            name = relative.as_posix()
            if critical(name):
                require(
                    name in expected and digest(path) == expected[name],
                    f"Untested game input in source overlay: {name}",
                )
            selected.append((path, name))
    supplied = {name for _, name in selected}
    require(
        set(expected) <= supplied, "Source overlay is missing tested native code, maps, assets or project configuration"
    )
    for path, name in selected:
        package_game.copy_file(path, editable / name)
    return {
        "path": str(source),
        "files_overlaid": len(selected),
        "tested_game_inputs_unchanged": True,
        "tested_game_input_sha256": expected,
    }


def verify_complete(archive: Path) -> dict[str, Any]:
    members = test_distribution.safe_members(archive, ROOT_NAME)
    with zipfile.ZipFile(archive) as zipped:
        require(zipped.testzip() is None, "Combined ZIP CRC verification failed")
        names = {member.filename for member in members}
        manifest_name = f"{ROOT_NAME}/MANIFEST.json"
        require(manifest_name in names, "Combined ZIP manifest is missing")
        document = json.loads(zipped.read(manifest_name))
        require(document.get("creator") == CREATOR, "Unknown combined package creator")
        require(
            document.get("status") == "preview" and document.get("production_accepted") is False,
            "An unfinished game must remain a preview",
        )
        expected = {manifest_name}
        entries = document.get("files")
        require(isinstance(entries, list) and entries, "Combined payload manifest is empty")
        for entry in entries:
            relative = entry["path"]
            require(
                isinstance(relative, str) and relative and "\\" not in relative,
                "Invalid combined payload manifest path",
            )
            require(
                not PurePosixPath(relative).is_absolute()
                and all(part not in {"", ".", ".."} for part in relative.split("/")),
                "Unsafe combined payload manifest path",
            )
            name = f"{ROOT_NAME}/{relative}"
            require(name not in expected, f"Duplicate combined payload: {name}")
            expected.add(name)
            info = zipped.getinfo(name)
            require(info.file_size == entry["size_bytes"], f"Combined payload size mismatch: {relative}")
            hashed = hashlib.sha256()
            with zipped.open(name) as source:
                for chunk in iter(lambda: source.read(1024 * 1024), b""):
                    hashed.update(chunk)
            require(hashed.hexdigest() == entry["sha256"], f"Combined payload checksum mismatch: {relative}")
        require(names == expected, "Combined ZIP contains unmanifested payloads")
        required = {
            "Game/CosmicDeception.exe",
            "EditableProject/project.orblit",
            "EditableProject/runtime/cosmic_debug.exe",
            "EditableProject/native/cosmic_game/cosmic_runtime.cpp",
            "README.md",
            "LIMITATIONS.md",
            "LICENSE.md",
            "BUILD-INFO.json",
            "Reports/release-build-info.json",
        } | {f"Screenshots/{name}" for name in SCREENSHOTS.values()}
        require({f"{ROOT_NAME}/{name}" for name in required} <= names, "Combined archive is missing required content")
        executables = {name for name in names if name.casefold().endswith(".exe")}
        require(
            executables
            == {f"{ROOT_NAME}/Game/CosmicDeception.exe", f"{ROOT_NAME}/EditableProject/runtime/cosmic_debug.exe"},
            "Combined archive must contain the game and project template, without an editor",
        )
        game_hash = document["executable_sha256"]
        for report in REPORTS:
            data = json.loads(zipped.read(f"{ROOT_NAME}/Reports/{report}").decode("utf-8-sig"))
            require(
                data.get("passed") is True and data.get("executable_sha256") == game_hash,
                f"Passing report does not describe this game binary: {report}",
            )
    return {
        "archive": archive.name,
        "sha256": digest(archive),
        "size_bytes": archive.stat().st_size,
        "files": len(members),
        "crc": "passed",
        "manifest": "passed",
        "status": "preview",
        "production_accepted": False,
        "editor_included": False,
    }


def make_archive(stage: Path, archive: Path) -> dict[str, Any]:
    temporary = archive.with_name(archive.name + ".tmp")
    try:
        with zipfile.ZipFile(temporary, "w", zipfile.ZIP_DEFLATED, compresslevel=6, allowZip64=True) as zipped:
            for path in sorted(stage.rglob("*")):
                if path.is_file():
                    zipped.write(path, f"{ROOT_NAME}/{path.relative_to(stage).as_posix()}")
        result = verify_complete(temporary)
        temporary.replace(archive)
    finally:
        temporary.unlink(missing_ok=True)
    result["archive"] = archive.name
    archive.with_suffix(".zip.sha256").write_text(
        f"{result['sha256']}  {archive.name}\n", encoding="utf-8", newline="\n"
    )
    return result


def package(args: argparse.Namespace) -> dict[str, Any]:
    windows_zip, project_zip = args.windows_zip.resolve(strict=True), args.project_zip.resolve(strict=True)
    distribution = args.distribution_evidence.resolve(strict=True)
    verified = read_json(distribution)
    require(
        verified.get("passed") is True and verified.get("rebuild_performed") is True,
        "Both input archives must have passed extraction and an actual native project rebuild",
    )
    require(
        verified.get("windows_zip_sha256") == digest(windows_zip)
        and verified.get("project_zip_sha256") == digest(project_zip),
        "Distribution evidence describes different input archives",
    )
    require(
        not args.source_revision or re.fullmatch(r"[0-9a-f]{40}", args.source_revision),
        "Source revision must be a full commit SHA",
    )
    require(
        not args.repository_url
        or re.fullmatch(r"https://github\.com/[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+/?", args.repository_url),
        "Repository URL must be a canonical GitHub repository URL without credentials",
    )
    output = args.output_dir.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix=".cosmic-complete-", dir=output) as scratch:
        temporary = Path(scratch)
        windows, windows_checked = test_distribution.extract_verified(
            windows_zip,
            temporary / "windows-input",
            "UGN-Cosmic-Deception",
            {"UGN-Cosmic-Deception.exe", "Reports/smoke.json"},
        )
        project, project_checked = test_distribution.extract_verified(
            project_zip, temporary / "project-input", "CosmicDeception", {"project.orblit", "runtime/cosmic_debug.exe"}
        )
        stage = temporary / ROOT_NAME
        stage.mkdir()
        game, editable = stage / "Game", stage / "EditableProject"
        copy_tree(project, editable)
        for path in sorted(windows.rglob("*")):
            if not path.is_file():
                continue
            relative = path.relative_to(windows)
            if relative.parts[0] in {"Reports", "docs", "licenses"} or relative.name in {
                "README.md",
                "MANIFEST.json",
                "LICENSE.md",
                "ASSET_LICENSES.md",
            }:
                continue
            name = "CosmicDeception.exe" if relative.as_posix() == "UGN-Cosmic-Deception.exe" else relative.as_posix()
            package_game.copy_file(path, game / name)
        for directory in ("Reports", "docs", "licenses"):
            copy_tree(windows / directory, stage / directory)
        for name in ("LICENSE.md", "ASSET_LICENSES.md"):
            package_game.copy_file(windows / name, stage / name)
        input_reports = stage / "Reports/InputArchives"
        package_game.copy_file(windows / "MANIFEST.json", input_reports / "Windows-MANIFEST.json")
        package_game.copy_file(project / "MANIFEST.json", input_reports / "Project-MANIFEST.json")
        package_game.copy_file(distribution, input_reports / "distribution-verification.json")
        sibling_verification = windows_zip.parent / "package-verification.json"
        if sibling_verification.is_file():
            package_game.copy_file(sibling_verification, input_reports / "package-verification.json")
        source_overlay = overlay_source(args.source_project, editable) if args.source_project else None
        # The release tools are editable sources too. They were not part of the
        # earlier dual-ZIP build, so refresh the editable-project manifest.
        for name in ("package_complete.py", "test_complete.py"):
            path = Path(__file__).with_name(name)
            require(path.is_file(), f"Release tool is missing: {name}")
            package_game.copy_file(path, editable / "tools" / name)
        game_hash = digest(game / "CosmicDeception.exe")
        runtime_hash = digest(editable / "runtime/cosmic_debug.exe")
        project_manifest = read_json(project / "MANIFEST.json")
        windows_manifest = read_json(windows / "MANIFEST.json")
        require(
            game_hash == windows_manifest.get("executable_sha256") == project_manifest.get("executable_sha256"),
            "Input archives describe different game executables",
        )
        require(
            runtime_hash == project_manifest.get("runtime_sha256"),
            "Editable runtime template does not match tested build",
        )
        package_game.pe_imports(game / "CosmicDeception.exe")
        screenshot_report = read_json(stage / "Reports/visual-hidden/capture-summary.json")
        require(
            screenshot_report.get("passed") is True and screenshot_report.get("executable_sha256") == game_hash,
            "Screenshots do not describe this game binary",
        )
        captures = {entry["subject"]: entry for entry in screenshot_report["captures"]}
        for subject, filename in SCREENSHOTS.items():
            path = stage / "Reports/visual-hidden" / subject / "final.png"
            require(
                subject in captures
                and captures[subject].get("passed") is True
                and digest(path) == captures[subject].get("screenshot_sha256"),
                f"Screenshot proof mismatch: {subject}",
            )
            package_game.copy_file(path, stage / "Screenshots" / filename)
        build_info = read_json(stage / "Reports/build-info.json")
        require(
            build_info.get("executable_sha256") == game_hash, "Build information does not describe the delivered game"
        )
        package_game.copy_file(stage / "Reports/build-info.json", stage / "BUILD-INFO.json")
        metadata = {
            "package": "Cosmic Deception complete Windows x64 preview",
            "status": "preview",
            "production_accepted": False,
            "engine_revision": build_info["engine_revision"],
            "executable_sha256": game_hash,
            "runtime_sha256": runtime_hash,
            "editor_included": False,
            "source_repository": args.repository_url or None,
            "source_revision": args.source_revision or None,
        }
        write_json(
            editable / "MANIFEST.json", manifest_for(editable, {**metadata, "package": "editable native UGN project"})
        )
        release_info = {
            "schema_version": 1,
            **metadata,
            "generated_utc": datetime.now(timezone.utc).isoformat(),
            "delivered_executable": "Game/CosmicDeception.exe",
            "verified_original_name": "UGN-Cosmic-Deception.exe",
            "binary_renamed_without_modification": True,
            "input_archives": [windows_checked, project_checked],
            "source_overlay": source_overlay,
            "test_scope": "Actual retained test reports; no completion, clean-machine or WAN certification is implied.",
        }
        write_json(stage / "Reports/release-build-info.json", release_info)
        limits = (stage / "docs/VALIDATION.md").read_text(encoding="utf-8-sig")
        (stage / "LIMITATIONS.md").write_text(
            "# Cosmic Deception preview limitations\n\nThe game remains unfinished. This is a preview release, not production acceptance. "
            "The requested archive basename includes Complete to describe its combined game-and-project layout.\n\n"
            + limits,
            encoding="utf-8",
            newline="\n",
        )
        (stage / "README.md").write_text(
            "# Cosmic Deception — Windows x64 preview\n\n"
            "This combined preview contains the playable native UGN Engine game, editable project, original assets, "
            "screenshots and actual validation reports. The full production game remains unfinished; read LIMITATIONS.md.\n\n"
            "## Play\n\nExtract the whole ZIP, then run Game/CosmicDeception.exe. Windows x64 and an OpenGL 3.3-capable graphics driver "
            "are required. The game runtime and resources are embedded; development tools are not needed to launch it. "
            "Choose Offline Practice to play locally. Online play currently requires a separately running dedicated server.\n\n"
            "For loopback testing run `Game/CosmicDeception.exe --headless -- --cosmic-server --port=27870 --bind=127.0.0.1`, "
            "then connect clients to that endpoint. No public regional account/friends service is deployed.\n\n"
            "## Edit and rebuild\n\nOpen EditableProject/project.orblit in a compatible existing UGN Engine editor. See "
            "EditableProject/README.md and docs/STAFF_EDITING.md for the exact compatible engine revision and rebuild procedure. "
            "The project includes a game-owned raw runtime template; no engine editor is bundled.\n\n"
            "## Evidence\n\nScreenshots/ contains eight unchanged captures from the native game. BUILD-INFO.json and Reports/ "
            "record executable/source hashes and actual model, multiplayer, task-input, native-client, profile-recovery, "
            "rendering, map save/reload and source-rebuild results. Review the actual report scopes and check counts; "
            "they do not imply a complete production feature set.\n\n"
            "MANIFEST.json hashes every payload. The archive SHA-256 sidecar covers the entire ZIP. Engine and dependency "
            "notices remain in LICENSE.md, ASSET_LICENSES.md and licenses/. Existing UGN Engine editor and Preview 5 releases "
            "are not replaced by this game preview.\n",
            encoding="utf-8",
            newline="\n",
        )
        document = manifest_for(stage, metadata)
        document["creator"] = CREATOR
        write_json(stage / "MANIFEST.json", document)
        archive = output / ARCHIVE_NAME
        checked = make_archive(stage, archive)
    result = {
        "schema_version": 1,
        "passed": True,
        **checked,
        "executable_sha256": game_hash,
        "source_repository": args.repository_url or None,
        "source_revision": args.source_revision or None,
    }
    write_json(output / "complete-package-verification.json", result)
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--windows-zip", type=Path, default=PROJECT / "Build/distribution/UGN-Cosmic-Deception-Windows.zip"
    )
    parser.add_argument(
        "--project-zip", type=Path, default=PROJECT / "Build/distribution/UGN-Cosmic-Deception-Project.zip"
    )
    parser.add_argument(
        "--distribution-evidence", type=Path, default=PROJECT / "Build/distribution/distribution-verification.json"
    )
    parser.add_argument("--output-dir", type=Path, default=PROJECT / "Build/complete")
    parser.add_argument("--source-project", type=Path)
    parser.add_argument("--repository-url", default="")
    parser.add_argument("--source-revision", default="")
    args = parser.parse_args()
    try:
        print(json.dumps(package(args), indent=2))
    except (
        OSError,
        ValueError,
        KeyError,
        TypeError,
        AssertionError,
        zipfile.BadZipFile,
        subprocess.SubprocessError,
    ) as error:
        print(f"Combined packaging failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
