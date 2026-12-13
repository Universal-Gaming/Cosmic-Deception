"""Validate one native Windows GUI client against a real dedicated server.

Input uses keyboard Win32 PostMessage on a window owned by the exact GUI
subprocess PID. Three Python TCP peers observe authoritative results. This does
not verify four native clients, WAN operation, human playtesting or visual polish.
"""

from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import math
import os
import socket
import subprocess
import time
import traceback
from ctypes import wintypes
from pathlib import Path

from test_network import Harness, member


class NativeHarness(Harness):
    def __init__(self, process: subprocess.Popen[bytes], port: int, deadline: float) -> None:
        super().__init__(process, port)
        self.deadline = deadline
        self.gui: subprocess.Popen[bytes] | None = None
        self.expect_gui_exit = False
        self.owned_window: OwnedWindow | None = None

    def pump(self, duration: float = 0.05) -> None:
        until = time.monotonic() + duration
        while time.monotonic() < until:
            if time.monotonic() > self.deadline:
                raise AssertionError("The native client test exceeded its 90-second execution limit.")
            if self.gui and self.gui.poll() is not None and not self.expect_gui_exit:
                raise AssertionError(f"Native GUI client exited unexpectedly: {self.gui.returncode}")
            if self.owned_window and self.owned_window.hwnd and not self.expect_gui_exit:
                self.owned_window.hide()
            super().pump(min(0.05, max(0, until - time.monotonic())))


class OwnedWindow:
    def __init__(self, pid: int, harness: NativeHarness) -> None:
        self.pid = pid
        self.harness = harness
        self.user32 = ctypes.WinDLL("user32", use_last_error=True)
        self.callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        self.user32.EnumWindows.argtypes = [self.callback_type, wintypes.LPARAM]
        self.user32.EnumWindows.restype = wintypes.BOOL
        self.user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
        self.user32.GetWindowThreadProcessId.restype = wintypes.DWORD
        self.user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
        self.user32.GetClientRect.restype = wintypes.BOOL
        self.user32.IsWindow.argtypes = [wintypes.HWND]
        self.user32.IsWindow.restype = wintypes.BOOL
        self.user32.IsWindowVisible.argtypes = [wintypes.HWND]
        self.user32.IsWindowVisible.restype = wintypes.BOOL
        self.user32.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
        self.user32.ShowWindow.restype = wintypes.BOOL
        self.user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
        self.user32.GetWindowTextW.restype = ctypes.c_int
        self.user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
        self.user32.GetClassNameW.restype = ctypes.c_int
        self.user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
        self.user32.PostMessageW.restype = wintypes.BOOL
        self.hwnd = 0
        self.events: list[dict[str, object]] = []
        self.candidates: list[dict[str, object]] = []

    def find(self) -> bool:
        candidates: list[tuple[bool, int, int]] = []
        self.candidates = []

        @self.callback_type
        def visit(hwnd: int, unused: int) -> bool:
            identity = wintypes.DWORD()
            self.user32.GetWindowThreadProcessId(hwnd, ctypes.byref(identity))
            if identity.value == self.pid:
                rect = wintypes.RECT()
                if self.user32.GetClientRect(hwnd, ctypes.byref(rect)):
                    area = (rect.right - rect.left) * (rect.bottom - rect.top)
                    if area > 100000:
                        title = ctypes.create_unicode_buffer(512)
                        class_name = ctypes.create_unicode_buffer(256)
                        self.user32.GetWindowTextW(hwnd, title, len(title))
                        self.user32.GetClassNameW(hwnd, class_name, len(class_name))
                        self.candidates.append({
                            "hwnd": hex(int(hwnd)),
                            "title": title.value,
                            "class": class_name.value,
                            "visible": bool(self.user32.IsWindowVisible(hwnd)),
                            "area": area,
                        })
                        if class_name.value == "Engine":
                            candidates.append(("Cosmic Deception" in title.value, area, int(hwnd)))
            return True

        self.user32.EnumWindows(visit, 0)
        if candidates:
            self.hwnd = max(candidates)[2]
            self.hide()
        return bool(self.hwnd)

    def hide(self) -> None:
        self.assert_owner()
        if self.user32.IsWindowVisible(self.hwnd):
            # The OpenGL helper can consume STARTF_USESHOWWINDOW. This lifecycle
            # operation is restricted to the owned Engine window, like all input.
            self.assert_owner()
            self.user32.ShowWindow(self.hwnd, 0)

    def dimensions(self) -> tuple[int, int]:
        self.assert_owner()
        rect = wintypes.RECT()
        if not self.user32.GetClientRect(self.hwnd, ctypes.byref(rect)):
            raise ctypes.WinError(ctypes.get_last_error())
        return rect.right - rect.left, rect.bottom - rect.top

    def assert_owner(self) -> None:
        identity = wintypes.DWORD()
        if not self.user32.IsWindow(self.hwnd):
            raise AssertionError("The owned native GUI window no longer exists.")
        self.user32.GetWindowThreadProcessId(self.hwnd, ctypes.byref(identity))
        if identity.value != self.pid:
            raise AssertionError("Window PID changed; refusing to send input.")

    def post(self, message: int, wparam: int = 0, lparam: int = 0) -> None:
        self.assert_owner()
        if not self.user32.PostMessageW(self.hwnd, message, wparam, lparam):
            raise ctypes.WinError(ctypes.get_last_error())

    def click(self, x: int, y: int, label: str) -> None:
        width, height = self.dimensions()
        px, py = round(x * width / 1440), round(y * height / 900)
        packed = (px & 0xFFFF) | ((py & 0xFFFF) << 16)
        self.post(0x0200, 0, packed)  # WM_MOUSEMOVE
        # The engine drains discrete button messages before mouse motion in the
        # same frame. Let hover/motion reach the GUI before posting button down.
        self.harness.pump(0.1)
        self.post(0x0201, 1, packed)  # WM_LBUTTONDOWN
        self.harness.pump(0.08)
        self.post(0x0202, 0, packed)  # WM_LBUTTONUP
        self.events.append({"action": "click", "label": label, "logical": [x, y], "client": [px, py], "pid": self.pid})
        self.harness.pump(0.2)

    def hold_d(self, duration: float) -> None:
        # Repeat=1, physical Set-1 D scan code=0x20; key-up sets transition bits.
        self.post(0x0100, 0x44, 1 | (0x20 << 16))
        try:
            self.harness.pump(duration)
        finally:
            self.post(0x0101, 0x44, 1 | (0x20 << 16) | (1 << 30) | (1 << 31))
        self.events.append({"action": "key", "key": "D", "duration": duration, "pid": self.pid})
        self.harness.pump(0.25)

    def press_key(self, virtual_key: int, scan_code: int) -> None:
        self.post(0x0100, virtual_key, 1 | (scan_code << 16))
        self.harness.pump(0.06)
        self.post(0x0101, virtual_key, 1 | (scan_code << 16) | (1 << 30) | (1 << 31))
        self.harness.pump(0.06)

    def activate(self, tabs: int, label: str) -> None:
        for _ in range(tabs):
            self.press_key(0x09, 0x0F)  # TAB through native Control focus order.
        self.press_key(0x0D, 0x1C)  # ENTER triggers the actual focused button.
        self.events.append({"action": "keyboard_activate", "tabs": tabs, "label": label, "pid": self.pid})
        self.harness.pump(0.15)

    def metadata(self) -> dict[str, object]:
        width, height = self.dimensions()
        title = ctypes.create_unicode_buffer(512)
        self.user32.GetWindowTextW(self.hwnd, title, len(title))
        return {
            "pid": self.pid,
            "hwnd": hex(self.hwnd),
            "title": title.value,
            "client_size": [width, height],
            "visible": bool(self.user32.IsWindowVisible(self.hwnd)),
        }


def stop(process: subprocess.Popen[bytes] | None) -> None:
    if process and process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--output-dir", required=True, type=Path)
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("This test requires Windows Win32 window messages.")
    executable = args.exe.resolve(strict=True)
    output = args.output_dir.resolve()
    output.mkdir(parents=True, exist_ok=True)
    fixture = output / f"fixture-{time.time_ns()}"
    fixture.mkdir()
    profile = fixture / "profile.cfg"
    profile.write_text(
        '[pilot]\nname="NativePilot"\ncolor=4\nintroduced=true\n\n[settings]\nresolution=1\nfullscreen=false\nvsync=false\nvolume=0.0\nfps_limit=60\n',
        encoding="utf-8",
    )
    environment = os.environ.copy()
    for variable, name in (("APPDATA", "Roaming"), ("LOCALAPPDATA", "Local")):
        location = fixture / "AppData" / name
        location.mkdir(parents=True)
        environment[variable] = str(location)
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    server_command = [
        str(executable),
        "--headless",
        "--audio-driver",
        "Dummy",
        "--log-file",
        str(fixture / "server-engine.log"),
        "--",
        "--cosmic-server",
        f"--port={port}",
        "--bind=127.0.0.1",
    ]
    client_command = [
        str(executable),
        "--windowed",
        "--resolution",
        "1440x900",
        "--rendering-method",
        "gl_compatibility",
        "--rendering-driver",
        "opengl3",
        "--audio-driver",
        "Dummy",
        "--log-file",
        str(fixture / "client-engine.log"),
        "--",
        "--cosmic-connect=127.0.0.1",
        f"--port={port}",
        f"--cosmic-profile={profile}",
    ]
    result: dict[str, object] = {
        "passed": False,
        "scope": "One actual native GUI client plus three independent Python TCP players on a native dedicated server; no four-native-client, WAN or human visual acceptance",
        "input": "Keyboard TAB/ENTER and physical-scan-code D via Win32 PostMessage only to the spawned GUI PID; no global focus, cursor movement, SendInput, or other application input",
        "mouse_limit": "Hidden-window mouse hover depends on the OS cursor. Mouse clicks were not validated; this run exercises actual native buttons through keyboard focus/accept.",
        "executable_sha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
        "harness_sha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        "fixture": str(fixture),
        "server_command": server_command,
        "client_command": client_command,
    }
    server: subprocess.Popen[bytes] | None = None
    gui: subprocess.Popen[bytes] | None = None
    harness: NativeHarness | None = None
    ui: OwnedWindow | None = None
    began = time.monotonic()
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    try:
        with (
            (fixture / "server-console.log").open("wb") as server_log,
            (fixture / "client-console.log").open("wb") as client_log,
        ):
            server = subprocess.Popen(
                server_command,
                cwd=executable.parent,
                env=environment,
                stdout=server_log,
                stderr=subprocess.STDOUT,
                stdin=subprocess.DEVNULL,
                creationflags=subprocess.CREATE_NO_WINDOW,
            )
            ready = time.monotonic() + 20
            while True:
                if server.poll() is not None:
                    raise AssertionError(f"Native server exited at startup: {server.returncode}")
                try:
                    with socket.create_connection(("127.0.0.1", port), timeout=0.2):
                        break
                except OSError:
                    if time.monotonic() >= ready:
                        raise AssertionError("Native server listener did not become ready.") from None
                    time.sleep(0.05)
            harness = NativeHarness(server, port, began + 90)
            observer = harness.connect("Observer")
            gui = subprocess.Popen(
                client_command,
                cwd=executable.parent,
                env=environment,
                stdout=client_log,
                stderr=subprocess.STDOUT,
                stdin=subprocess.DEVNULL,
                startupinfo=startup,
                creationflags=subprocess.CREATE_NO_WINDOW,
            )
            harness.gui = gui
            ui = OwnedWindow(gui.pid, harness)
            harness.owned_window = ui
            harness.wait(ui.find, "native GUI window", timeout=15)
            # The native renderer/bootstrap precedes the game's own splash timer.
            harness.pump(9)
            harness.check(ui.find(), "The native GUI window disappeared after startup.")
            result["window"] = ui.metadata()
            result["owned_window_candidates"] = ui.candidates
            harness.check(
                not ui.metadata()["visible"],
                "Native GUI did not honor hidden startup; test stops without manipulating other windows.",
            )
            probe = harness.connect("HandshakeProbe")
            result["startup_session_probe"] = {
                "observer_id": observer.id,
                "probe_id": probe.id,
                "native_handshake_observed": probe.id > observer.id + 1,
            }
            probe.close()
            ui.press_key(0x1B, 0x01)  # ESC canonicalizes the native page to Main.
            ui.events.append({"action": "key", "key": "ESC", "purpose": "reset Main menu focus", "pid": gui.pid})
            ui.activate(1, "Main: Play Online")
            ui.activate(5, "Online: Create Public Room")
            harness.wait(lambda: bool(observer.state.get("rooms")), "native-created public room", timeout=10)
            room = observer.state["rooms"][0]
            observer.send(op="join", code=room["code"])
            harness.wait(lambda: observer.state.get("code") == room["code"], "observer joins native-created room")
            native = next((p for p in observer.state.get("players", []) if p.get("name") == "NativePilot"), {})
            harness.check(bool(native), "Fixture pilot was not present in the native-created room.")
            native_id = native["id"]
            result["native_player_id"] = native_id
            harness.check(
                observer.state["host"] == native_id and native.get("color") == 4,
                "Native host identity or configured suit was not synchronized.",
            )
            companions = [observer, harness.connect("PeerTwo"), harness.connect("PeerThree")]
            for client in companions[1:]:
                client.send(op="join", code=room["code"])
            harness.wait(
                lambda: all(len(client.state.get("players", [])) == 4 for client in companions),
                "four-player native-client lobby",
            )
            ui.activate(1, "Lobby: Toggle Ready")
            harness.wait(lambda: member(observer, native_id).get("ready") is True, "native ready click reaches server")
            for client in companions:
                client.send(op="action", type="ready")
            harness.wait(lambda: all(p.get("ready") for p in observer.state["players"]), "four ready players")
            ui.activate(1, "Lobby: Start Match")
            harness.wait(
                lambda: all(client.state.get("phase") == 1 for client in companions), "native start click begins match"
            )
            before = dict(member(observer, native_id))
            move_began = time.monotonic()
            ui.hold_d(0.25)
            harness.pump(0.2)
            after = dict(member(observer, native_id))
            moved = math.hypot(after["x"] - before["x"], after["y"] - before["y"])
            harness.check(
                after["x"] > before["x"] + 3,
                "Native physical-key message did not produce authoritative rightward movement.",
            )
            harness.check(
                abs(after["y"] - before["y"]) < 2
                and moved <= observer.state["settings"]["speed"] * (time.monotonic() - move_began + 0.2),
                "Native movement did not obey direction/speed bounds.",
            )
            result["authoritative_movement"] = {
                "before": [before["x"], before["y"]],
                "after": [after["x"], after["y"]],
                "distance": moved,
            }
            ui.activate(3, "Match: Emergency Meeting")
            harness.wait(
                lambda: all(client.state.get("phase") == 2 for client in companions),
                "native meeting click begins discussion",
            )
            harness.wait(
                lambda: all(client.state.get("phase") == 3 for client in companions),
                "discussion timer enters voting",
                timeout=20,
            )
            harness.pump(0.2)
            ui.activate(5, "Meeting: Skip Vote")
            harness.wait(lambda: member(observer, native_id).get("voted") is True, "native skip vote reaches server")
            for client in companions:
                client.send(op="action", type="vote", target=-1)
            harness.wait(
                lambda: all(client.state.get("phase") == 1 for client in companions), "skip voting resumes play"
            )
            position_before_leave = dict(member(observer, native_id))
            native_infiltrator = not any(client.state.get("role") == 1 for client in companions)
            ui.activate(7 if native_infiltrator else 5, "Match: Leave Room")
            harness.wait(
                lambda: (
                    observer.state.get("host") != native_id
                    and sum(bool(p.get("connected")) for p in observer.state.get("players", [])) == 3
                ),
                "native leave and host migration",
            )
            reserved = dict(member(observer, native_id))
            harness.check(
                not reserved or reserved.get("connected") is False,
                "The native client remained connected to its previous room.",
            )
            ui.hold_d(0.25)
            position_after_leave = member(observer, native_id)
            harness.check(
                not position_after_leave
                or (
                    position_after_leave["x"] == position_before_leave["x"]
                    and position_after_leave["y"] == position_before_leave["y"]
                ),
                "Native main-menu input continued controlling the departed match.",
            )
            result["leave"] = {
                "connected_players": 3,
                "new_host": observer.state["host"],
                "reserved_disconnected_roster_slot": bool(reserved),
                "reservation_policy": "Active match disconnect slots remain reserved for the documented 30-second reconnect grace.",
            }
            # A clean response to the Main menu's Exit button proves the actual
            # GUI returned there, rather than merely leaving the backend room.
            harness.expect_gui_exit = True
            ui.activate(11, "Main: Exit Game")
            harness.wait(lambda: gui.poll() is not None, "native Main menu exit", timeout=8)
            harness.check(gui.returncode == 0, "Native Main menu Exit did not terminate cleanly.")
            result["native_exit_code"] = gui.returncode
            diagnostics = [
                line
                for line in (fixture / "client-engine.log").read_text(encoding="utf-8", errors="replace").splitlines()
                if "ERROR:" in line
            ]
            result["client_error_diagnostics"] = diagnostics
            harness.check(not diagnostics, "The native GUI emitted engine ERROR diagnostics; inspect its retained log.")
            result["passed"] = True
    except Exception:
        result["failure"] = traceback.format_exc()
    finally:
        if harness:
            result["checks"] = harness.checks
            for client in harness.clients:
                client.close()
        if ui:
            result["window_events"] = ui.events
        stop(gui)
        stop(server)
    result["elapsed_seconds"] = round(time.monotonic() - began, 3)
    (output / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2))
    return 0 if result["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
