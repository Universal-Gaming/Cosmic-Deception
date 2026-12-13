"""Exercise an actual native dedicated server with independent loopback TCP clients.

This verifies the wire protocol and authoritative simulation, not game rendering,
internet deployment, packet loss, clean Windows installations, or TLS security.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import select
import socket
import subprocess
import time
import traceback
from collections.abc import Callable
from pathlib import Path
from typing import Any


class Client:
    def __init__(self, port: int) -> None:
        self.socket = socket.create_connection(("127.0.0.1", port), timeout=2)
        self.socket.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.socket.setblocking(False)
        self.buffer = bytearray()
        self.id = 0
        self.token = ""
        self.state: dict[str, Any] = {}
        self.errors: list[str] = []
        self.closed = False
        self.frames = 0
        self.pongs = 0

    def raw(self, frame: bytes) -> None:
        self.socket.settimeout(2)
        try:
            self.socket.sendall(frame)
        finally:
            self.socket.setblocking(False)

    def send(self, **packet: Any) -> None:
        self.raw(json.dumps(packet, ensure_ascii=True, allow_nan=False).encode() + b"\n")

    def receive(self) -> None:
        try:
            data = self.socket.recv(65536)
        except BlockingIOError:
            return
        except (ConnectionError, OSError):
            self.closed = True
            return
        if not data:
            self.closed = True
            return
        self.buffer.extend(data)
        if len(self.buffer) > 1024 * 1024:
            raise AssertionError("Server emitted an unbounded frame stream.")
        while b"\n" in self.buffer:
            frame, _, remainder = self.buffer.partition(b"\n")
            self.buffer = bytearray(remainder)
            packet = json.loads(frame)
            if not isinstance(packet, dict):
                raise AssertionError("Server emitted a non-object packet.")
            self.frames += 1
            if packet.get("op") == "welcome":
                self.id = packet["id"]
                self.token = packet["token"]
            elif packet.get("op") in {"state", "rooms"}:
                self.state = packet
            elif packet.get("op") == "error":
                self.errors.append(str(packet.get("message", "")))
            elif packet.get("op") == "pong":
                self.pongs += 1

    def close(self) -> None:
        self.closed = True
        self.socket.close()


class Harness:
    def __init__(self, process: subprocess.Popen[bytes], port: int) -> None:
        self.process = process
        self.port = port
        self.clients: list[Client] = []
        self.checks = 0
        self.last_ping = time.monotonic()

    def check(self, condition: Any, message: str) -> None:
        self.checks += 1
        if not condition:
            raise AssertionError(message)

    def pump(self, duration: float = 0.05) -> None:
        deadline = time.monotonic() + duration
        while time.monotonic() < deadline:
            if self.process.poll() is not None:
                raise AssertionError(f"Dedicated server exited unexpectedly: {self.process.returncode}")
            available = [client for client in self.clients if not client.closed]
            readable, _, _ = select.select(
                [client.socket for client in available], [], [], min(0.05, max(0, deadline - time.monotonic()))
            )
            for client in available:
                if client.socket in readable:
                    client.receive()
            if time.monotonic() - self.last_ping > 3:
                for client in available:
                    if not client.closed:
                        client.send(op="ping")
                self.last_ping = time.monotonic()

    def wait(self, predicate: Callable[[], Any], explanation: str, timeout: float = 6) -> None:
        deadline = time.monotonic() + timeout
        while not predicate():
            if time.monotonic() >= deadline:
                raise AssertionError(f"Timed out: {explanation}")
            self.pump()
        self.checks += 1

    def connect(self, name: str, token: str = "", fragmented: bool = False, color: int = 0) -> Client:
        client = Client(self.port)
        self.clients.append(client)
        frame = json.dumps({"op": "hello", "name": name, "token": token, "color": color}).encode() + b"\n"
        if fragmented:
            midpoint = len(frame) // 2
            client.raw(frame[:midpoint])
            self.pump(0.12)
            self.check(client.id == 0 and not client.closed, "An incomplete valid frame was processed or disconnected.")
            client.raw(frame[midpoint:])
        else:
            client.raw(frame)
        self.wait(lambda: client.id > 0, "hello acknowledgement")
        self.check(bool(client.token) and len(client.token) >= 24, "Server did not generate an opaque session token.")
        return client

    def error(self, client: Client, **packet: Any) -> None:
        before = len(client.errors)
        client.send(**packet)
        self.wait(lambda: len(client.errors) > before, f"rejection of {packet.get('op')}/{packet.get('type', '')}")
        self.check(bool(client.errors[-1]), "A rejected operation had no understandable error.")

    def drive(self, client: Client, x: float, y: float, timeout: float = 8) -> None:
        deadline = time.monotonic() + timeout
        while True:
            own = member(client, client.id)
            dx, dy = x - own["x"], y - own["y"]
            length = math.hypot(dx, dy)
            if length < 12:
                break
            if time.monotonic() >= deadline:
                raise AssertionError("A valid movement target was not reachable before the deadline.")
            client.send(op="action", type="move", dx=dx / length, dy=dy / length)
            self.pump(0.06)
        client.send(op="action", type="move", dx=0, dy=0)
        self.pump(0.15)


def member(client: Client, identity: int) -> dict[str, Any]:
    return next((p for p in client.state.get("players", []) if p["id"] == identity), {})


def in_room(client: Client, code: str, count: int | None = None) -> bool:
    return client.state.get("code") == code and (count is None or len(client.state.get("players", [])) == count)


def raw_rejection(harness: Harness, payload: bytes, description: str) -> None:
    bad = Client(harness.port)
    harness.clients.append(bad)
    bad.raw(payload)
    harness.wait(lambda: bad.closed or bool(bad.errors), description)
    bad.close()


def adversarial_protocol(harness: Harness, owner: Client) -> None:
    """Keep bad sessions separate, so each rejected frame can be assessed independently."""
    failures: list[str] = []

    def attempt(label: str, operation: Callable[[], None]) -> None:
        try:
            operation()
        except AssertionError as error:
            failures.append(f"{label}: {error}")

    def rejected_hello(field: str, value: Any) -> None:
        bad = Client(harness.port)
        harness.clients.append(bad)
        try:
            packet = {"op": "hello", "name": "Adversary", "token": ""}
            packet[field] = value
            bad.send(**packet)
            harness.pump(0.4)
            harness.check(
                bad.id == 0 and (bad.closed or bad.errors), f"Invalid {field} was accepted during authentication."
            )
        finally:
            bad.close()

    for field in ("name", "token"):
        for value in (42, True, [], {}):
            attempt(
                f"hello.{field}={type(value).__name__}", lambda field=field, value=value: rejected_hello(field, value)
            )
    for value in (-1, 15, 0.5, "purple", True, [], {}, 1e300):
        attempt(f"hello.color={value!r}", lambda value=value: rejected_hello("color", value))

    def invalid_utf8() -> None:
        bad = Client(harness.port)
        harness.clients.append(bad)
        try:
            bad.raw(b'{"op":"hello","name":"Bad\xffName"}\n')
            harness.pump(0.4)
            harness.check(
                bad.id == 0 and (bad.closed or bad.errors), "Invalid UTF-8 was converted into an authenticated name."
            )
        finally:
            bad.close()

    attempt("invalid UTF-8", invalid_utf8)

    def malformed_type(packet: dict[str, Any], own_room: bool = False) -> None:
        client = harness.connect("TypeAdversary")
        try:
            if own_room:
                client.send(op="create", public=False, map=0)
                harness.wait(lambda: bool(client.state.get("code")), "adversarial private room")
            before = len(client.errors)
            client.send(**packet)
            harness.pump(0.4)
            harness.check(
                client.closed or len(client.errors) > before, f"Invalid field types were silently accepted: {packet!r}"
            )
        finally:
            client.close()

    for value in (42, [], {}):
        attempt(f"op={type(value).__name__}", lambda value=value: malformed_type({"op": value}))
        attempt(f"code={type(value).__name__}", lambda value=value: malformed_type({"op": "join", "code": value}))
        attempt(f"chat={type(value).__name__}", lambda value=value: malformed_type({"op": "chat", "text": value}, True))
        attempt(
            f"action.type={type(value).__name__}",
            lambda value=value: malformed_type({"op": "action", "type": value}, True),
        )
    attempt("create.public array", lambda: malformed_type({"op": "create", "public": [], "map": 0}))
    attempt("create.map array", lambda: malformed_type({"op": "create", "public": False, "map": []}))
    attempt("settings.speed string", lambda: malformed_type({"op": "settings", "speed": "fast"}, True))
    attempt("settings.max_players array", lambda: malformed_type({"op": "settings", "max_players": []}, True))

    def huge_numbers() -> None:
        client = harness.connect("NumericAdversary")
        try:
            client.send(op="create", public=False, map=1e300)
            harness.wait(lambda: bool(client.state.get("code")) or bool(client.errors), "huge map validation")
            # Either explicit rejection or mathematically correct clamping is safe.
            if client.errors:
                client.send(op="create", public=False, map=0)
                harness.wait(lambda: bool(client.state.get("code")), "numeric test room")
            else:
                harness.check(client.state["map"] == 3, "Huge positive map value was narrowed before being clamped.")
            errors_before_settings = len(client.errors)
            client.send(
                op="settings", map=-1e300, max_players=1e300, infiltrators=1e300, tasks=1e300, mode=1e300, speed=1e300
            )
            harness.pump(0.4)
            settings = client.state.get("settings", {})
            harness.check(
                len(client.errors) > errors_before_settings
                or (
                    client.state["map"] == 0
                    and settings.get("max_players") == 15
                    and settings.get("infiltrators") == 3
                    and settings.get("tasks") == 20
                    and settings.get("mode") == 1
                    and settings.get("speed") == 260
                ),
                "Huge finite settings were narrowed before being clamped.",
            )
            harness.error(client, op="action", type="move", dx=1e300, dy=0)
            harness.error(client, op="action", type="vote", target=1e300)
        finally:
            client.close()

    attempt("gigantic finite numbers", huge_numbers)

    def guessed_session() -> None:
        attacker = harness.connect("Pilot1", token="A" * 32)
        try:
            harness.wait(lambda: bool(attacker.state), "invalid token guest response")
            harness.check(attacker.id != owner.id, "A guessed token hijacked an existing identity.")
            harness.check(
                attacker.state.get("op") == "rooms" and not attacker.state.get("code"),
                "A guessed token inherited another session's room.",
            )
        finally:
            attacker.close()

    attempt("guessed session token", guessed_session)

    def chat_flood() -> None:
        client = harness.connect("FloodAdversary")
        try:
            client.send(op="create", public=False, map=0)
            harness.wait(lambda: bool(client.state.get("code")), "anti-spam test room")
            client.raw(b'{"op":"chat","text":"flood"}\n' * 80)
            harness.wait(lambda: client.closed, "chat flood rate-limit disconnection", timeout=3)
        finally:
            client.close()

    attempt("chat anti-spam", chat_flood)
    harness.check(not failures, "Adversarial validation failures:\n" + "\n".join(failures))


def run_scenario(executable: Path, project: Path | None, output: Path, count: int) -> dict[str, Any]:
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    engine_log = output.with_name(f"{output.stem}-{count}p-engine.log")
    console_log = output.with_name(f"{output.stem}-{count}p-console.log")
    command = [str(executable), "--headless", "--audio-driver", "Dummy", "--log-file", str(engine_log)]
    if project:
        command += ["--path", str(project)]
    command += ["--", "--cosmic-server", f"--port={port}", "--bind=127.0.0.1"]
    result: dict[str, Any] = {
        "players": count,
        "passed": False,
        "checks": 0,
        "command": command,
        "engine_log": str(engine_log),
        "console_log": str(console_log),
    }
    began = time.monotonic()
    flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    with console_log.open("wb") as console:
        process = subprocess.Popen(
            command,
            cwd=executable.parent,
            stdout=console,
            stderr=subprocess.STDOUT,
            stdin=subprocess.DEVNULL,
            creationflags=flags,
        )
        harness = Harness(process, port)
        try:
            ready = time.monotonic() + 20
            while True:
                if process.poll() is not None:
                    raise AssertionError(
                        f"Dedicated server startup failed with exit {process.returncode}; inspect its logs."
                    )
                try:
                    with socket.create_connection(("127.0.0.1", port), timeout=0.2):
                        break
                except OSError:
                    if time.monotonic() >= ready:
                        raise AssertionError(
                            "Dedicated server did not open its TCP listener within 20 seconds."
                        ) from None
                    time.sleep(0.05)
            players = [harness.connect(f"Pilot{i + 1}", fragmented=i == 0, color=(i + 3) % 15) for i in range(count)]
            host = players[0]
            browser = harness.connect("Browser")
            overflow = harness.connect("Overflow")
            harness.check(
                len({client.id for client in players + [browser, overflow]}) == count + 2,
                "Independent clients received duplicate identities.",
            )
            host.send(op="create", public=False, map=0)
            harness.wait(lambda: bool(host.state.get("code")), "private room creation")
            code = host.state["code"]
            harness.check(
                len(code) == 6 and code.isalnum() and code == code.upper(), "Invitation code format is invalid."
            )
            browser.send(op="list")
            harness.wait(lambda: browser.state.get("op") == "rooms", "private lobby browse response")
            harness.check(
                code not in [room["code"] for room in browser.state["rooms"]],
                "Private room leaked into public browsing.",
            )
            harness.error(browser, op="join", code="INVALID")
            for client in players[1:]:
                client.send(op="join", code=code.lower())
            harness.wait(
                lambda: all(in_room(client, code, count) for client in players), "all clients join by invitation"
            )
            for index, client in enumerate(players):
                harness.check(
                    member(host, client.id).get("color") == (index + 3) % 15,
                    "Hello suit color was not synchronized to other players.",
                )
            cosmetic_client = players[-1]
            changed_color = (count + 8) % 15
            cosmetic_client.send(op="cosmetic", color=changed_color)
            harness.wait(
                lambda: all(member(client, cosmetic_client.id).get("color") == changed_color for client in players),
                "lobby cosmetic synchronization",
            )
            for invalid_color in (-1, 15, 0.5, "purple", [], {}, None, 1e300):
                harness.error(cosmetic_client, op="cosmetic", color=invalid_color)
            # A forged ID must not grant host authority.
            harness.error(players[1], op="settings", id=host.id, speed=250)
            harness.error(players[1], op="action", type="start", id=host.id)
            harness.error(host, op="action", type="start")
            host.send(op="settings", max_players=count, discussion=0, voting=5, kill_cooldown=10, tasks=1, public=True)
            harness.wait(
                lambda: host.state.get("settings", {}).get("max_players") == count, "host settings synchronization"
            )
            browser.send(op="list")
            harness.wait(
                lambda: code in [room["code"] for room in browser.state.get("rooms", [])], "public room browsing"
            )
            harness.error(overflow, op="join", code=code)
            # A second live room must be isolated, while quick join finds open public rooms.
            browser.send(op="create", public=True, map=1)
            harness.wait(lambda: bool(browser.state.get("code")), "second room creation")
            second_code = browser.state["code"]
            harness.check(second_code != code, "Two rooms received the same invitation code.")
            overflow.send(op="quick")
            harness.wait(lambda: in_room(overflow, second_code, 2), "quick join of available public room")
            overflow.send(op="chat", text="second-room-only")
            harness.wait(
                lambda: any(c.get("text") == "second-room-only" for c in browser.state.get("chat", [])),
                "secondary room chat",
            )
            harness.pump(0.2)
            harness.check(
                not any(c.get("text") == "second-room-only" for c in host.state.get("chat", [])),
                "Chat crossed room boundaries.",
            )
            if count == 4:
                adversarial_protocol(harness, host)
            for client in players:
                client.send(op="action", type="ready")
            harness.wait(lambda: all(p.get("ready") for p in host.state.get("players", [])), "all ready states")
            host.send(op="action", type="start")
            harness.wait(lambda: all(client.state.get("phase") == 1 for client in players), "authoritative match start")
            roles = {client.id: client.state["role"] for client in players}
            harness.check(
                sum(value == 1 for value in roles.values()) == 1, "Match did not assign exactly one infiltrator."
            )
            for client in players:
                harness.check(client.state["role"] in (0, 1), "Client did not receive its private role.")
                for view in client.state["players"]:
                    if view["id"] != client.id:
                        harness.check(
                            "role" not in view or view["role"] == -1, "A client received another player's hidden role."
                        )
                    harness.check(
                        not {"tasks", "done", "puzzle", "cooldown"}.intersection(view),
                        "A shared player view exposed private gameplay state.",
                    )
                harness.check("puzzle" not in client.state, "An unopened task challenge was disclosed.")
                if client.state["role"] == 1:
                    harness.check(not client.state["tasks"], "An infiltrator received secret crew task assignments.")
            harness.error(host, op="chat", text="living-chat-during-play")
            harness.error(cosmetic_client, op="cosmetic", color=(changed_color + 1) % 15)
            harness.error(host, op="action", type="move", dx="not-a-number", dy=0)
            harness.error(host, op="action", type="move", dx=100000, dy=0)
            harness.error(host, op="action", type="vote", target=-1)
            harness.error(host, op="action", type="task_step", target=0)
            harness.error(host, op="action", type="task_begin", target=-999)
            # Identity is bound to the socket, even when an extra client ID is supplied.
            actor, untouched = players[0], players[1]
            initial = dict(member(host, actor.id))
            untouched_initial = dict(member(host, untouched.id))
            moved_at = time.monotonic()
            actor.send(op="action", type="move", id=untouched.id, dx=1, dy=0)
            harness.pump(0.45)
            actor.send(op="action", type="move", dx=0, dy=0)
            harness.pump(0.2)
            final = member(host, actor.id)
            other_final = member(host, untouched.id)
            travelled = math.hypot(final["x"] - initial["x"], final["y"] - initial["y"])
            harness.check(travelled > 1, "Valid movement did not reach authoritative state.")
            harness.check(
                travelled <= host.state["settings"]["speed"] * (time.monotonic() - moved_at + 0.3),
                "Client movement exceeded the server speed bound.",
            )
            harness.check(
                math.hypot(other_final["x"] - untouched_initial["x"], other_final["y"] - untouched_initial["y"]) < 1,
                "A forged identity moved another player.",
            )
            harness.check(
                in_room(browser, second_code, 2) and browser.state["phase"] == 0,
                "The first room's match state affected the second room.",
            )
            if count == 4:
                # Nebula Vanguard has a continuous horizontal central corridor.
                # Beyond the authoritative 750-unit sight range, coordinates and
                # live/dead state must be removed from another living recipient.
                return_x, return_y = final["x"], final["y"]
                actor.send(op="action", type="move", dx=1, dy=0)
                harness.wait(
                    lambda: member(actor, actor.id).get("x", 0) > untouched_initial["x"] + 810,
                    "movement beyond sight range",
                    timeout=7,
                )
                actor.send(op="action", type="move", dx=0, dy=0)
                harness.pump(0.2)
                hidden = member(untouched, actor.id)
                harness.check(
                    hidden.get("visible") is False and not {"x", "y", "alive"}.intersection(hidden),
                    "An out-of-sight living player leaked coordinates or death status.",
                )
                harness.check(
                    member(actor, actor.id).get("visible") is True
                    and {"x", "y", "alive"}.issubset(member(actor, actor.id)),
                    "Self state was incorrectly removed by visibility filtering.",
                )
                harness.drive(actor, return_x, return_y)
                harness.wait(lambda: member(untouched, actor.id).get("visible") is True, "nearby visibility restored")
            # Reconnect uses the opaque token; no role, position or tasks may reset.
            reconnect_index = count - 1
            old = players[reconnect_index]
            old_id, old_token, old_role = old.id, old.token, old.state["role"]
            old_color = member(old, old_id)["color"]
            old_tasks = old.state["tasks"]
            old_position = dict(member(host, old_id))
            old.close()
            harness.wait(lambda: member(host, old_id).get("connected") is False, "disconnect synchronization")
            replacement = harness.connect("Reconnected", token=old_token, color=(old_color + 1) % 15)
            players[reconnect_index] = replacement
            harness.wait(
                lambda: replacement.state.get("phase") == 1 and member(host, old_id).get("connected") is True,
                "session state restoration",
            )
            harness.check(
                replacement.id == old_id
                and replacement.state["role"] == old_role
                and replacement.state["tasks"] == old_tasks,
                "Reconnect changed identity, role or assignments.",
            )
            harness.check(
                member(replacement, old_id).get("color") == old_color,
                "Reconnect overwrote the session's saved suit color.",
            )
            restored_position = member(replacement, old_id)
            harness.check(
                restored_position["x"] == old_position["x"] and restored_position["y"] == old_position["y"],
                "Reconnect reset the player position.",
            )
            if count == 4:
                # Actual eliminations and ghost communication, using server-assigned roles.
                killer = next(client for client in players if client.state["role"] == 1)
                victim = next(client for client in players if client.state["role"] == 0 and client.id != actor.id)
                victim_position = member(victim, victim.id)
                harness.drive(killer, victim_position["x"], victim_position["y"])
                harness.wait(lambda: killer.state.get("cooldown", 999) <= 0, "elimination cooldown", timeout=14)
                killer.send(op="action", type="kill", target=victim.id)
                harness.wait(lambda: victim.state.get("alive") is False, "server-validated elimination")
                victim.send(op="chat", text="ghost-only-evidence")
                harness.wait(
                    lambda: any(c.get("text") == "ghost-only-evidence" for c in victim.state.get("chat", [])),
                    "ghost chat delivery",
                )
                harness.pump(0.2)
                for client in players:
                    if client.id != victim.id:
                        harness.check(
                            not any(c.get("text") == "ghost-only-evidence" for c in client.state.get("chat", [])),
                            "Ghost chat leaked to a living player.",
                        )
                        ghost_view = member(client, victim.id)
                        harness.check(
                            not ghost_view or ("x" not in ghost_view and "y" not in ghost_view),
                            "A living recipient received a ghost's position.",
                        )
                reporter = next(client for client in players if client.id not in {killer.id, victim.id, actor.id})
                reporter.send(op="action", type="report", target=victim.id)
                harness.wait(
                    lambda: all(client.state.get("phase") == 3 for client in players), "reported incident enters voting"
                )
                harness.error(victim, op="action", type="vote", target=killer.id)
                voters = [client for client in players if client.id != victim.id]
                for client in voters:
                    client.send(op="action", type="vote", target=-1 if client.id == killer.id else killer.id)
                harness.wait(
                    lambda: all(client.state.get("phase") == 4 for client in players),
                    "vote resolution and crew victory",
                )
                harness.check(
                    host.state["winner"] == "Crew", "Ejecting the only infiltrator did not end the match correctly."
                )
                host.send(op="action", type="rematch")
                harness.wait(
                    lambda: all(client.state.get("phase") == 0 for client in players), "rematch returns to lobby"
                )
            else:
                caller = next(client for client in players if client.id != actor.id and client.state["role"] == 0)
                caller.send(op="action", type="meeting")
                harness.wait(
                    lambda: all(client.state.get("phase") == 3 for client in players), "emergency meeting enters voting"
                )
                caller.send(op="chat", text="meeting-evidence")
                harness.wait(
                    lambda: all(
                        any(c.get("text") == "meeting-evidence" for c in client.state.get("chat", []))
                        for client in players
                    ),
                    "meeting chat broadcast",
                )
                harness.error(caller, op="action", type="vote", target=host.id + 0.5)
                for client in players:
                    client.send(op="action", type="vote", target=-1)
                harness.wait(
                    lambda: all(client.state.get("phase") == 1 for client in players), "skip votes resume gameplay"
                )
                harness.check(all(p["alive"] for p in host.state["players"]), "Skip voting eliminated a player.")
            raw_rejection(harness, b"[]\n", "non-object frame rejection")
            raw_rejection(harness, b"x" * 32769, "oversized unterminated frame rejection")
            raw_rejection(harness, b'{"op":]\n', "malformed JSON rejection")
            pongs = host.pongs
            host.send(op="ping")
            harness.wait(lambda: host.pongs > pongs, "server health after malformed clients")
            result["passed"] = True
            result["features"] = [
                "fragmented JSON framing",
                "unique sessions",
                "private codes",
                "public browsing",
                "quick join",
                "capacity",
                "host authorization",
                "ready/start",
                "recipient role/task secrecy",
                "movement validation",
                "room isolation",
                "cosmetic validation/synchronization",
                "reconnect identity/cosmetics",
                "chat restrictions",
                "meetings/votes",
                "malformed and oversized frames",
            ]
            if count == 4:
                result["features"] += [
                    "strict field types",
                    "gigantic finite number bounds",
                    "UTF-8 validation",
                    "guessed token isolation",
                    "chat anti-spam",
                    "authoritative range visibility",
                    "elimination cooldown",
                    "ghost chat/position isolation",
                    "reporting",
                    "victory",
                    "rematch",
                ]
        except Exception:
            result["failure"] = traceback.format_exc()
        finally:
            result["checks"] = harness.checks
            for client in harness.clients:
                client.close()
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)
    result["elapsed_seconds"] = round(time.monotonic() - began, 3)
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--project", type=Path)
    args = parser.parse_args()
    executable = args.exe.resolve(strict=True)
    output = args.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    project = args.project.resolve(strict=True) if args.project else None
    result = {
        "passed": False,
        "scope": "Real native dedicated servers and independent Python TCP clients over localhost; rendering, WAN, packet loss, clean-machine and TLS tests are not included",
        "executable_sha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
        "harness_sha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        "scenarios": [],
    }
    for count in (4, 10, 15):
        scenario = run_scenario(executable, project, output, count)
        result["scenarios"].append(scenario)
        output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
        print(
            json.dumps({
                "players": count,
                "passed": scenario["passed"],
                "checks": scenario["checks"],
                "failure": scenario.get("failure", ""),
            })
        )
    result["passed"] = all(scenario["passed"] for scenario in result["scenarios"])
    output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return 0 if result["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
