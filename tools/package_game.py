#!/usr/bin/env python3
"""Create and verify the two Cosmic Deception development distribution archives."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import zipfile
from datetime import datetime, timezone
from pathlib import Path
from tempfile import TemporaryDirectory

PROJECT = Path(__file__).resolve().parents[1]
ENGINE = PROJECT / "_engine"
CREATOR = "ugn-cosmic-deception-packager-v1"
LEGAL_NAME = re.compile(r"licen[cs]e|copying|copyright|notice|authors|credits|(^|[._-])ofl", re.I)
SOURCE_DIRECTORIES = {
    "assets",
    "content",
    "docs",
    "maps",
    "native",
    "runtime",
    "tests",
    "tools",
    "publishing",
    ".github",
}
OMIT_DIRECTORIES = {".git", ".orblit", ".godot", "__pycache__", "build", "reports", ".venv", ".pytest_cache", "_engine"}
OMIT_SUFFIXES = {".obj", ".o", ".lib", ".exp", ".pdb", ".pyc", ".log", ".tmp", ".zip", ".import", ".uid", ".dll"}
SYSTEM_DLLS = {
    "advapi32.dll",
    "avrt.dll",
    "bcrypt.dll",
    "cfgmgr32.dll",
    "combase.dll",
    "comctl32.dll",
    "comdlg32.dll",
    "crypt32.dll",
    "cryptbase.dll",
    "cryptsp.dll",
    "d3d11.dll",
    "d3d12.dll",
    "d3dcompiler_47.dll",
    "dcomp.dll",
    "dbghelp.dll",
    "dhcpcsvc.dll",
    "dnsapi.dll",
    "dsound.dll",
    "dwmapi.dll",
    "dwrite.dll",
    "dxgi.dll",
    "dxva2.dll",
    "gdi32.dll",
    "hid.dll",
    "imm32.dll",
    "iphlpapi.dll",
    "kernel32.dll",
    "ksuser.dll",
    "mf.dll",
    "mfplat.dll",
    "mfuuid.dll",
    "mmdevapi.dll",
    "mpr.dll",
    "msacm32.dll",
    "msimg32.dll",
    "msvcrt.dll",
    "ncrypt.dll",
    "netapi32.dll",
    "normaliz.dll",
    "ntdll.dll",
    "ole32.dll",
    "oleacc.dll",
    "oleaut32.dll",
    "opengl32.dll",
    "powrprof.dll",
    "propsys.dll",
    "psapi.dll",
    "rpcrt4.dll",
    "secur32.dll",
    "setupapi.dll",
    "shell32.dll",
    "shlwapi.dll",
    "user32.dll",
    "userenv.dll",
    "usp10.dll",
    "uxtheme.dll",
    "version.dll",
    "winhttp.dll",
    "wininet.dll",
    "winmm.dll",
    "winspool.drv",
    "wintrust.dll",
    "ws2_32.dll",
    "wsock32.dll",
    "wtsapi32.dll",
    "xinput1_4.dll",
}


def require(condition: object, message: str) -> None:
    if not condition:
        raise ValueError(message)


def digest(path: Path) -> str:
    result = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            result.update(chunk)
    return result.hexdigest()


def write_json(path: Path, data: object) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8", newline="\n")


def read_json(path: Path) -> dict:
    require(path.is_file(), f"Missing verification evidence: {path}")
    data = json.loads(path.read_text(encoding="utf-8-sig"))
    require(isinstance(data, dict), f"Expected JSON evidence object: {path}")
    return data


def copy_file(source: Path, destination: Path) -> None:
    require(source.is_file() and not source.is_symlink(), f"Missing regular input: {source}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, destination)


def pe_imports(path: Path) -> list[str]:
    """Check AMD64 PE32+ and read its ordinary DLL imports without external tools."""
    data = path.read_bytes()
    require(len(data) >= 64 and data[:2] == b"MZ", f"Not a Windows PE executable: {path}")
    pe = struct.unpack_from("<I", data, 60)[0]
    require(pe >= 64 and pe + 26 <= len(data), f"Invalid PE header offset: {path}")
    require(data[pe : pe + 6] == b"PE\0\0\x64\x86", f"Expected Windows x64 PE: {path}")
    sections, optional_size = struct.unpack_from("<H", data, pe + 6)[0], struct.unpack_from("<H", data, pe + 20)[0]
    optional = pe + 24
    require(optional_size >= 128 and optional + optional_size <= len(data), f"Invalid PE32+ header: {path}")
    require(struct.unpack_from("<H", data, optional)[0] == 0x20B, f"Expected PE32+: {path}")
    section_table = optional + optional_size
    require(section_table + sections * 40 <= len(data), f"Invalid PE section table: {path}")
    ranges = []
    for index in range(sections):
        virtual_size, virtual_address, raw_size, raw_offset = struct.unpack_from(
            "<IIII", data, section_table + 40 * index + 8
        )
        ranges.append((virtual_address, max(virtual_size, raw_size), raw_offset, raw_size))

    def rva_offset(rva: int, size: int = 1) -> int:
        for address, length, offset, raw_size in ranges:
            if address <= rva and rva + size <= address + length:
                relative = rva - address
                require(
                    relative + size <= raw_size and offset + relative + size <= len(data), f"Invalid PE RVA: {path}"
                )
                return offset + relative
        raise ValueError(f"PE RVA outside sections: {path}: {rva}")

    import_rva, import_size = struct.unpack_from("<II", data, optional + 120)
    if not import_rva:
        return []
    require(20 <= import_size <= 1024 * 1024, f"Invalid PE import directory: {path}")
    imports = []
    for index in range(min(import_size // 20 + 1, 4096)):
        descriptor = rva_offset(import_rva + index * 20, 20)
        values = struct.unpack_from("<IIIII", data, descriptor)
        if not any(values):
            return sorted(set(imports), key=str.casefold)
        name = rva_offset(values[3])
        end = data.find(b"\0", name, min(name + 256, len(data)))
        require(end >= name, f"Invalid PE import name: {path}")
        dll = data[name:end].decode("ascii")
        require(re.fullmatch(r"[A-Za-z0-9_.-]+\.(?:dll|drv)", dll, re.I), f"Unsafe DLL import: {dll}")
        imports.append(dll)
    raise ValueError(f"Unterminated PE import table: {path}")


def collect_libraries(executable: Path, runtime: Path, supplied: list[Path]) -> dict[str, Path]:
    candidates = {path.name.casefold(): path for path in supplied}
    for directory in (executable.parent, runtime.parent):
        candidates.update({path.name.casefold(): path for path in directory.glob("*.dll")})
    required: dict[str, Path] = {}
    pending = [executable]
    visited: set[str] = set()
    while pending:
        binary = pending.pop()
        for name in pe_imports(binary):
            key = name.casefold()
            if key in visited:
                continue
            visited.add(key)
            if key in SYSTEM_DLLS or key.startswith(("api-ms-", "ext-ms-")):
                continue
            require(key in candidates, f"Non-system DLL {name} is missing; provide --dll path for redistribution")
            dependency = candidates[key].resolve()
            require(dependency.is_file(), f"Missing DLL: {dependency}")
            required[name] = dependency
            pending.append(dependency)
    return required


def copy_notices(engine: Path, destination: Path) -> int:
    count = 0
    for root, label in ((engine / "external_libs", "external_libs"), (engine / "bin/build_deps", "build_deps")):
        if not root.is_dir():
            continue
        for path in sorted(root.rglob("*")):
            if path.is_file() and (
                LEGAL_NAME.search(path.name) or "licenses" in [part.casefold() for part in path.relative_to(root).parts]
            ):
                copy_file(path, destination / label / path.relative_to(root))
                count += 1
    require(count > 0, "Third-party license notices were not found in the engine source")
    return count


def source_files(project: Path) -> list[Path]:
    project = project.resolve()
    selected = []

    def walk_error(error: OSError) -> None:
        raise error

    for directory, children, filenames in os.walk(project, topdown=True, followlinks=False, onerror=walk_error):
        current = Path(directory)
        children[:] = [
            name
            for name in children
            if name.casefold() not in OMIT_DIRECTORIES and (current != project or name in SOURCE_DIRECTORIES)
        ]
        for name in children:
            if (current / name).is_symlink():
                raise ValueError(f"Source project contains a symlink: {(current / name).relative_to(project)}")
        for filename in filenames:
            path = current / filename
            relative = path.relative_to(project)
            if not path.is_file():
                continue
            if path.is_symlink():
                raise ValueError(f"Source project contains a symlink: {relative}")
            if (
                relative.suffix.casefold() in OMIT_SUFFIXES
                or relative.name.startswith(".scons")
                or relative.name == ".env"
                or relative.name.startswith(".env.")
            ):
                continue
            if path.suffix.casefold() == ".exe" and relative.as_posix() != "runtime/cosmic_debug.exe":
                continue
            if (
                len(relative.parts) == 1
                and relative.name not in {".gitignore", ".gitattributes"}
                and relative.suffix.casefold()
                not in {
                    ".md",
                    ".orblit",
                    ".oscn",
                    ".ograph",
                    ".ores",
                    ".cfg",
                }
            ):
                continue
            selected.append(path)
    return sorted(selected)


def manifest(stage: Path, metadata: dict[str, object]) -> dict[str, object]:
    entries = [
        {"path": path.relative_to(stage).as_posix(), "size_bytes": path.stat().st_size, "sha256": digest(path)}
        for path in sorted(stage.rglob("*"))
        if path.is_file() and path.name != "MANIFEST.json"
    ]
    return {
        "schema_version": 1,
        "creator": CREATOR,
        "status": "development build; production acceptance is incomplete",
        "generated_utc": datetime.now(timezone.utc).isoformat(),
        "hash_scope": "Every payload file except the self-referential MANIFEST.json; the ZIP checksum covers everything.",
        **metadata,
        "files": entries,
    }


def verify_archive(archive: Path, root: str, required: set[str]) -> dict[str, object]:
    with zipfile.ZipFile(archive) as zipped:
        require(zipped.testzip() is None, f"ZIP CRC verification failed: {archive}")
        names = zipped.namelist()
        require(
            len(names) == len({name.casefold() for name in names}), f"ZIP has duplicate/colliding entries: {archive}"
        )
        require(
            all(not name.startswith(("/", "\\")) and ".." not in Path(name).parts for name in names), "Unsafe ZIP entry"
        )
        require({f"{root}/{path}" for path in required} <= set(names), f"Missing required ZIP payload: {archive}")
        document = json.loads(zipped.read(f"{root}/MANIFEST.json"))
        require(document.get("creator") == CREATOR, f"Unknown package creator: {archive}")
        expected = {f"{root}/MANIFEST.json"}
        for entry in document["files"]:
            name = f"{root}/{entry['path']}"
            expected.add(name)
            info = zipped.getinfo(name)
            require(info.file_size == entry["size_bytes"], f"ZIP size differs from manifest: {name}")
            hashed = hashlib.sha256()
            with zipped.open(name) as stream:
                for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                    hashed.update(chunk)
            require(hashed.hexdigest() == entry["sha256"], f"ZIP checksum differs from manifest: {name}")
        require(set(names) == expected, f"ZIP has unmanifested entries: {archive}")
    return {
        "archive": archive.name,
        "sha256": digest(archive),
        "size_bytes": archive.stat().st_size,
        "files": len(names),
        "crc": "passed",
        "manifest": "passed",
    }


def make_archive(stage: Path, root: str, output: Path, required: set[str]) -> dict[str, object]:
    temporary = output.with_name(output.name + ".tmp")
    try:
        with zipfile.ZipFile(temporary, "w", zipfile.ZIP_DEFLATED, compresslevel=6, allowZip64=True) as zipped:
            for path in sorted(stage.rglob("*")):
                if path.is_file():
                    zipped.write(path, f"{root}/{path.relative_to(stage).as_posix()}")
        checked = verify_archive(temporary, root, required)
        temporary.replace(output)
    finally:
        temporary.unlink(missing_ok=True)
    checked["archive"] = output.name
    output.with_suffix(".zip.sha256").write_text(
        f"{checked['sha256']}  {output.name}\n", encoding="utf-8", newline="\n"
    )
    return checked


def package(args: argparse.Namespace) -> dict[str, object]:
    project, engine = args.project.resolve(), args.engine_root.resolve()
    build = args.build_dir.resolve() if args.build_dir else project / "Build"
    output = args.output_dir.resolve() if args.output_dir else build / "distribution"
    executable = args.executable.resolve() if args.executable else build / "UGN-Cosmic-Deception.exe"
    runtime = project / "runtime/cosmic_debug.exe"
    smoke_path = args.smoke_evidence.resolve() if args.smoke_evidence else build / "smoke.json"
    build_info_path = args.build_info.resolve() if args.build_info else build / "build-info.json"
    smoke, info = read_json(smoke_path), read_json(build_info_path)
    require(smoke.get("passed") is True, "Exported native smoke test has not passed")
    executable_hash = digest(executable)
    require(smoke.get("executable_sha256") == executable_hash, "Smoke evidence describes a different executable")
    require(info.get("executable_sha256") == executable_hash, "Build record describes a different executable")
    require(info.get("runtime_sha256") == digest(runtime), "Native runtime differs from the build record")
    revision = info.get("engine_revision", "")
    require(
        isinstance(revision, str) and re.fullmatch(r"[0-9a-f]{40}", revision),
        "Build record lacks an exact engine revision",
    )
    require(smoke.get("engine_revision") == revision, "Smoke and build records disagree on the engine revision")
    require(executable.stat().st_size > runtime.stat().st_size, "Exported executable has no embedded game pack")
    imports = pe_imports(executable)
    libraries = collect_libraries(executable, runtime, [path.resolve() for path in args.dll])
    subprocess.run([sys.executable, str(project / "tools/validate_content.py"), "--project", str(project)], check=True)
    required_source = {
        "project.orblit",
        "main.oscn",
        "export_presets.cfg",
        "runtime/cosmic_debug.exe",
        "native/cosmic_game/config.py",
        "native/cosmic_game/SCsub",
        "native/cosmic_game/cosmic_model.h",
        "native/cosmic_game/cosmic_model.cpp",
        "tools/build_game.ps1",
        "tools/generate_content.py",
        "tools/validate_content.py",
        "tools/test_model.py",
        "README.md",
        "ASSET_LICENSES.md",
        "docs/VALIDATION.md",
    } | {f"maps/{slug}.oscn" for slug in ("nebula-vanguard", "lunar-outpost-7", "blackstar-station", "crimson-colony")}
    require(
        all((project / path).is_file() for path in required_source),
        "Editable project is missing required sources/assets/documentation",
    )
    selected = source_files(project)
    require(
        required_source <= {path.relative_to(project).as_posix() for path in selected},
        "Source filtering omitted a required project file",
    )
    evidence = [smoke_path, build_info_path] + [path.resolve() for path in args.evidence]
    evidence_directories = [path.resolve() for path in getattr(args, "evidence_dir", [])]
    require(
        len({path.name.casefold() for path in evidence_directories}) == len(evidence_directories),
        "Evidence directory basenames must be unique",
    )
    for directory in evidence_directories:
        require(directory.is_dir() and not directory.is_symlink(), f"Invalid evidence directory: {directory}")
    require(
        len({path.name.casefold() for path in evidence}) == len(evidence), "Evidence input basenames must be unique"
    )
    output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix=".cosmic-package-", dir=output) as scratch:
        stage = Path(scratch)
        windows, source = stage / "Windows", stage / "Project"
        windows.mkdir()
        source.mkdir()
        copy_file(executable, windows / "UGN-Cosmic-Deception.exe")
        for name, path in libraries.items():
            copy_file(path, windows / name)
            copy_file(path, source / "runtime" / name)
        for path in selected:
            copy_file(path, source / path.relative_to(project))
        for target in (windows, source):
            copy_file(engine / "LICENSE.md", target / "LICENSE.md")
            copy_file(project / "ASSET_LICENSES.md", target / "ASSET_LICENSES.md")
            notice_count = copy_notices(engine, target / "licenses")
            for path in evidence:
                copy_file(path, target / "Reports" / path.name)
            for pattern in ("import*.log", "export*.log", "smoke*.log", "network-tests*.log"):
                for path in sorted(build.glob(pattern)):
                    copy_file(path, target / "Reports" / path.name)
            for directory in evidence_directories:
                for path in sorted(directory.rglob("*")):
                    if path.is_file() and path.suffix.lower() in {".json", ".log", ".png"}:
                        require(not path.is_symlink(), f"Evidence contains a symlink: {path}")
                        copy_file(path, target / "Reports" / directory.name / path.relative_to(directory))
            for path in sorted((project / "docs").glob("*.md")):
                copy_file(path, target / "docs" / path.name)
        (windows / "README.md").write_text(
            "# UGN: Cosmic Deception - Windows development build\n\n"
            "Run `UGN-Cosmic-Deception.exe` on Windows x64 with an OpenGL 3.3 capable graphics driver. "
            "Keep the full extracted folder. The native UGN Engine runtime and game resources are embedded; "
            "an editor or development tools are not required to launch this executable.\n\n"
            "This is a development build. Read `docs/VALIDATION.md` for checks performed and remaining requirements. "
            "The completed smoke check does not establish production readiness, visual polish, WAN service availability, "
            "or clean-machine compatibility. `Reports/` contains actual evidence bound to this executable's SHA-256.\n\n"
            "The dedicated server uses the same executable. For local testing, run "
            "`UGN-Cosmic-Deception.exe --headless -- --cosmic-server --port=27870 --bind=127.0.0.1`. "
            "See `docs/SERVER.md` before binding a server to another interface.\n\n"
            "The separate project ZIP contains editable native scenes, original assets and C++ sources. "
            "No UGN editor is bundled. Upstream and dependency notices remain in `LICENSE.md` and `licenses/`.\n",
            encoding="utf-8",
            newline="\n",
        )
        metadata = {
            "engine_revision": revision,
            "engine_dirty_paths_at_export": info.get("engine_dirty_paths", []),
            "executable_sha256": executable_hash,
            "runtime_sha256": info["runtime_sha256"],
            "ordinary_dll_imports": imports,
            "redistributed_dlls": sorted(libraries),
            "third_party_notice_files": notice_count,
            "editor_included": False,
            "smoke_passed": True,
            "production_accepted": False,
        }
        write_json(windows / "MANIFEST.json", manifest(windows, {**metadata, "package": "Windows"}))
        write_json(source / "MANIFEST.json", manifest(source, {**metadata, "package": "editable native UGN project"}))
        archives = [
            make_archive(
                windows,
                "UGN-Cosmic-Deception",
                output / "UGN-Cosmic-Deception-Windows.zip",
                {
                    "UGN-Cosmic-Deception.exe",
                    "LICENSE.md",
                    "README.md",
                    "MANIFEST.json",
                    "Reports/smoke.json",
                    "docs/VALIDATION.md",
                },
            ),
            make_archive(
                source,
                "CosmicDeception",
                output / "UGN-Cosmic-Deception-Project.zip",
                required_source | {"LICENSE.md", "MANIFEST.json"},
            ),
        ]
    result = {
        "schema_version": 1,
        "status": "verified development archives; production acceptance incomplete",
        "engine_revision": revision,
        "archives": archives,
    }
    write_json(output / "package-verification.json", result)
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project", type=Path, default=PROJECT)
    parser.add_argument("--engine-root", type=Path, default=ENGINE)
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--output-dir", type=Path)
    parser.add_argument("--executable", type=Path)
    parser.add_argument("--smoke-evidence", type=Path)
    parser.add_argument("--build-info", type=Path)
    parser.add_argument("--dll", type=Path, action="append", default=[])
    parser.add_argument("--evidence", type=Path, action="append", default=[])
    parser.add_argument("--evidence-dir", type=Path, action="append", default=[])
    args = parser.parse_args()
    try:
        print(json.dumps(package(args), indent=2))
    except (OSError, ValueError, KeyError, struct.error, subprocess.CalledProcessError, zipfile.BadZipFile) as error:
        print(f"Packaging failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
