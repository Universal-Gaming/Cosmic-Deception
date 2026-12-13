#!/usr/bin/env python3
"""Capture staged UI/game states using the actual native UGN viewport.

This verifies rendered startup, asset loading and capture integrity. It does
not press physical controls, establish art acceptance, or prove multiplayer
rendering. Screenshots are unchanged bytes saved by the game executable.
"""

from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
import re
import struct
import subprocess
import time
import traceback
import zlib
from ctypes import wintypes
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

PROJECT = Path(__file__).resolve().parents[1]
ENGINE = PROJECT
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
ANSI = re.compile(r"\x1b\[[0-9;]*m")
DIAGNOSTIC = re.compile(r"(?m)^\s*(?:ERROR|WARNING|SCRIPT ERROR|USER ERROR):")
LIMITATIONS = [
    "Captures stage actual native runtime states through explicit capture flags.",
    "No physical mouse/keyboard, audio playback quality, internet multiplayer, clean Windows installation, or visual polish acceptance is established.",
    "PNG bytes come directly from the native viewport and are not edited by this harness.",
]


def require(condition: object, message: str) -> None:
    if not condition:
        raise AssertionError(message)


class OwnedCaptureWindows:
    """Hide only native Engine windows belonging to the exact spawned process.

    Some GPU drivers consume STARTF_USESHOWWINDOW for a temporary OpenGL helper.
    Recheck ownership immediately before each lifecycle mutation. This helper
    never changes focus, sends input, or operates on another process's windows.
    """

    def __init__(self, pid: int) -> None:
        self.pid = pid
        self.user32 = ctypes.WinDLL("user32", use_last_error=True)
        self.callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        self.user32.EnumWindows.argtypes = [self.callback_type, wintypes.LPARAM]
        self.user32.EnumWindows.restype = wintypes.BOOL
        self.user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
        self.user32.GetWindowThreadProcessId.restype = wintypes.DWORD
        self.user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
        self.user32.GetClassNameW.restype = ctypes.c_int
        self.user32.IsWindowVisible.argtypes = [wintypes.HWND]
        self.user32.IsWindowVisible.restype = wintypes.BOOL
        self.user32.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
        self.user32.ShowWindow.restype = wintypes.BOOL
        self.seen: set[int] = set()
        self.hide_calls = 0

    def hide(self) -> None:
        @self.callback_type
        def visit(hwnd: int, unused: int) -> bool:
            identity = wintypes.DWORD()
            self.user32.GetWindowThreadProcessId(hwnd, ctypes.byref(identity))
            if identity.value != self.pid:
                return True
            class_name = ctypes.create_unicode_buffer(256)
            self.user32.GetClassNameW(hwnd, class_name, len(class_name))
            if class_name.value != "Engine":
                return True
            self.seen.add(int(hwnd))
            if self.user32.IsWindowVisible(hwnd):
                # A handle can disappear or be reused between enumeration and
                # mutation. Revalidate the exact owner immediately before hide.
                self.user32.GetWindowThreadProcessId(hwnd, ctypes.byref(identity))
                if identity.value == self.pid:
                    self.user32.ShowWindow(hwnd, 0)  # SW_HIDE, owned Engine HWND only.
                    self.hide_calls += 1
            return True

        if not self.user32.EnumWindows(visit, 0):
            raise ctypes.WinError(ctypes.get_last_error())

    def metadata(self) -> dict[str, Any]:
        return {"pid": self.pid, "class": "Engine", "owned_windows_seen": len(self.seen), "hide_calls": self.hide_calls}


def digest(path: Path) -> str:
    result = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            result.update(chunk)
    return result.hexdigest()


def inspect_png(path: Path) -> dict[str, Any]:
    require(path.is_file(), "The native renderer did not create its screenshot.")
    data = path.read_bytes()
    require(len(data) >= 8192 and data.startswith(PNG_SIGNATURE), "Screenshot is not a sufficiently populated PNG.")
    offset = 8
    dimensions = None
    compressed = bytearray()
    ended = False
    while offset < len(data):
        require(offset + 12 <= len(data), "PNG chunk header is truncated.")
        length = struct.unpack_from(">I", data, offset)[0]
        require(
            length <= 64 * 1024 * 1024 and offset + 12 + length <= len(data), "PNG chunk is truncated or oversized."
        )
        kind = data[offset + 4 : offset + 8]
        content = data[offset + 8 : offset + 8 + length]
        expected_crc = struct.unpack_from(">I", data, offset + 8 + length)[0]
        require(zlib.crc32(kind + content) & 0xFFFFFFFF == expected_crc, "PNG checksum is invalid.")
        if kind == b"IHDR":
            require(dimensions is None and length == 13, "Invalid PNG header.")
            width, height, bits, channels, compression, filtering, interlace = struct.unpack(">IIBBBBB", content)
            require(640 <= width <= 4096 and 400 <= height <= 4096, "Unexpected native screenshot size.")
            require(
                bits == 8 and channels in (2, 6) and not (compression or filtering or interlace),
                "Unsupported screenshot format.",
            )
            dimensions = (width, height, 3 if channels == 2 else 4)
        elif kind == b"IDAT":
            compressed.extend(content)
        elif kind == b"IEND":
            require(length == 0, "Invalid PNG end chunk.")
            ended = True
        offset += length + 12
        if ended:
            break
    require(ended and offset == len(data) and dimensions is not None, "PNG is incomplete or contains trailing data.")
    assert dimensions is not None
    width, height, channels = dimensions
    expected_length = (width * channels + 1) * height
    decompressor = zlib.decompressobj()
    pixels = decompressor.decompress(compressed, expected_length + 1)
    require(
        decompressor.eof and not decompressor.unconsumed_tail and not decompressor.unused_data,
        "PNG image stream is invalid.",
    )
    require(len(pixels) == expected_length, "PNG image data has an unexpected length.")
    # This checks that there is image information, not aesthetic quality. It
    # examines PNG's decompressed scanline bytes without changing any image.
    require(len(set(pixels)) >= 32, "Native screenshot has insufficient variation.")
    return {"width": width, "height": height, "channels": channels, "bytes": len(data), "sha256": digest(path)}


def capture(
    executable: Path, output: Path, page: str, map_id: int, timeout: float, executable_sha256: str
) -> dict[str, Any]:
    output.mkdir(parents=True, exist_ok=False)
    screenshot = output / "final.png"
    stdout_path = output / "runtime.stdout.log"
    stderr_path = output / "runtime.stderr.log"
    engine_log = output / "runtime.engine.log"
    profile = output / "profile.cfg"
    # Isolated deterministic preferences. The player's actual profile is never
    # loaded or replaced. A separate profile belongs to every staged capture.
    profile.write_text(
        '[pilot]\nname="Capture Pilot"\nintroduced=true\ncolor=0\n\n'
        "[settings]\nvolume=0.0\nvsync=false\nfullscreen=false\nresolution=0\nfps_limit=60\n",
        encoding="utf-8",
    )
    command = [
        str(executable),
        "--log-file",
        str(engine_log),
        "--audio-driver",
        "Dummy",
        "--rendering-method",
        "gl_compatibility",
        "--rendering-driver",
        "opengl3",
        "--windowed",
        "--resolution",
        "1280x800",
        "--",
        f"--cosmic-profile={profile}",
        f"--cosmic-capture={screenshot}",
        f"--cosmic-capture-page={page}",
        f"--cosmic-map={map_id}",
    ]
    options: dict[str, Any] = {}
    environment = os.environ.copy()
    # The Windows backend resolves these paths from the environment. Keep
    # native shader caches and incidental user data in the owned fixture.
    environment_overrides = {
        "APPDATA": str(output / "appdata"),
        "LOCALAPPDATA": str(output / "localappdata"),
    }
    for key, path in environment_overrides.items():
        Path(path).mkdir()
        environment[key] = path
    if os.name == "nt":
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = 0
        options = {"startupinfo": startup, "creationflags": subprocess.CREATE_NO_WINDOW}
    result: dict[str, Any] = {
        "schema_version": 1,
        "subject": output.name,
        "requested_page": page,
        "map": map_id,
        "command": command,
        "executable_sha256": executable_sha256,
        "evidence": "Actual native UGN game renderer",
        "staged_capture": True,
        "environment_overrides": environment_overrides,
        "limitations": LIMITATIONS,
        "passed": False,
    }
    began = time.monotonic()
    process: subprocess.Popen[bytes] | None = None
    try:
        require(digest(executable) == executable_sha256, "Executable changed before capture.")
        with stdout_path.open("wb") as stdout, stderr_path.open("wb") as stderr:
            process = subprocess.Popen(
                command,
                cwd=executable.parent,
                stdin=subprocess.DEVNULL,
                stdout=stdout,
                stderr=stderr,
                env=environment,
                **options,
            )
            window_guard = OwnedCaptureWindows(process.pid) if os.name == "nt" else None
            try:
                deadline = time.monotonic() + timeout
                while process.poll() is None:
                    if window_guard:
                        window_guard.hide()
                    require(time.monotonic() < deadline, f"Native capture exceeded {timeout:g} seconds.")
                    time.sleep(0.025)
                result["exit_code"] = process.returncode
            finally:
                if window_guard:
                    result["owned_window_hiding"] = window_guard.metadata()
            if window_guard:
                require(window_guard.seen, "The spawned process never created an identifiable native Engine window.")
        logs = stdout_path.read_text(encoding="utf-8", errors="replace") + stderr_path.read_text(
            encoding="utf-8", errors="replace"
        )
        require(result["exit_code"] == 0, f"Native game exited with code {result['exit_code']}.")
        require("COSMIC_CAPTURE_OK " + str(screenshot) in logs, "Native capture completion marker is missing.")
        require(
            not DIAGNOSTIC.search(ANSI.sub("", logs)), "Native capture emitted an error or warning; inspect its logs."
        )
        png = inspect_png(screenshot)
        require(digest(executable) == executable_sha256, "Executable changed during capture.")
        result.update({"passed": True, "screenshot_sha256": png.pop("sha256"), "screenshot": png})
    except Exception as error:
        result["error"] = str(error)
        result["traceback"] = traceback.format_exc()
    finally:
        if process is not None and process.poll() is None:
            process.kill()
            process.wait(timeout=10)
        result["elapsed_seconds"] = round(time.monotonic() - began, 3)
        result["generated_utc"] = datetime.now(timezone.utc).isoformat()
        (output / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--output", type=Path, default=PROJECT / "Build/visual-tests")
    parser.add_argument(
        "--pages",
        nargs="+",
        choices=("main", "practice", "settings", "game", "task"),
        default=["main", "practice", "settings", "game", "task"],
    )
    parser.add_argument("--maps", nargs="+", type=int, choices=range(4), default=[0, 1, 2, 3])
    parser.add_argument("--timeout", type=float, default=45)
    args = parser.parse_args()
    executable = args.executable.resolve()
    require(executable.is_file(), f"Executable does not exist: {executable}")
    require(5 <= args.timeout <= 300, "Timeout must be between 5 and 300 seconds.")
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    executable_sha256 = digest(executable)
    results = []
    for page in dict.fromkeys(args.pages):
        maps = list(dict.fromkeys(args.maps)) if page == "game" else [args.maps[0]]
        for map_id in maps:
            subject = f"game-map-{map_id}" if page == "game" else page
            result = capture(executable, output / subject, page, map_id, args.timeout, executable_sha256)
            results.append(result)
            print(f"{'PASS' if result['passed'] else 'FAIL'} {subject}", flush=True)
    summary = {
        "schema_version": 1,
        "test": "Native viewport startup and staged screen capture integrity",
        "passed": bool(results) and all(result["passed"] for result in results),
        "executable_sha256": executable_sha256,
        "captures": [
            {
                key: value
                for key, value in result.items()
                if key in {"subject", "passed", "error", "screenshot_sha256", "elapsed_seconds"}
            }
            for result in results
        ],
        "limitations": LIMITATIONS,
        "generated_utc": datetime.now(timezone.utc).isoformat(),
    }
    (output / "capture-summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(summary, indent=2))
    return 0 if summary["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
