#!/usr/bin/env python3
"""Verify native local preference saving and backup recovery using owned fixtures.

The three native runs exercise a valid profile, a corrupt primary profile, and a
missing primary profile. This is local recovery evidence, not cloud save,
account recovery, disk-failure durability or concurrent-write validation.
"""

from __future__ import annotations

import argparse
import configparser
import hashlib
import json
import os
import re
import subprocess
import time
import traceback
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

PROJECT = Path(__file__).resolve().parents[1]
ENGINE = PROJECT
EXPECTED: dict[str, dict[str, Any]] = {
    "pilot": {"name": "RecoveryPilot", "color": 4, "introduced": True},
    "settings": {
        "volume": 0.3,
        "reduced_motion": True,
        "contrast": True,
        "fps_limit": 120,
        "resolution": 0,
        "quality": 2,
        "fullscreen": False,
        "vsync": True,
    },
    "keys": {
        "left": 65,
        "right": 68,
        "up": 87,
        "down": 83,
        "use": 69,
        "report": 82,
        "kill": 81,
        "sabotage": 70,
        "map": 77,
    },
}
SEED = "\n".join(
    f"[{section}]\n" + "\n".join(f"{key}={json.dumps(value)}" for key, value in values.items()) + "\n"
    for section, values in EXPECTED.items()
)


def require(condition: object, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def digest(path: Path) -> str:
    result = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            result.update(chunk)
    return result.hexdigest()


def read_preferences(path: Path, validation: bool = True) -> dict[str, dict[str, Any]]:
    require(path.is_file(), f"Native profile is missing: {path.name}")
    parsed = configparser.ConfigParser(interpolation=None, delimiters=("=",), strict=True)
    parsed.read_string(path.read_text(encoding="utf-8-sig"))
    values: dict[str, dict[str, Any]] = {}
    for section, expected in EXPECTED.items():
        require(parsed.has_section(section), f"Profile lost the {section} section.")
        values[section] = {}
        for key, wanted in expected.items():
            require(parsed.has_option(section, key), f"Profile lost {section}/{key}.")
            actual = json.loads(parsed.get(section, key))
            values[section][key] = actual
            if isinstance(wanted, float):
                require(
                    isinstance(actual, (int, float)) and abs(actual - wanted) < 0.00001,
                    f"Profile changed {section}/{key}: {actual!r}",
                )
            else:
                require(
                    type(actual) is type(wanted) and actual == wanted, f"Profile changed {section}/{key}: {actual!r}"
                )
    if validation:
        require(parsed.has_option("validation", "roundtrip"), "Native smoke did not serialize its roundtrip sentinel.")
        require(parsed.getint("validation", "roundtrip") == 42815, "Native roundtrip sentinel is incorrect.")
    return values


def run_native(
    executable: Path, directory: Path, profile: Path, executable_sha256: str, timeout: float
) -> dict[str, Any]:
    directory.mkdir(exist_ok=False)
    log = directory / "runtime.log"
    command = [
        str(executable),
        "--headless",
        "--audio-driver",
        "Dummy",
        "--log-file",
        str(directory / "runtime.engine.log"),
        "--",
        "--cosmic-smoke",
        f"--cosmic-profile={profile}",
    ]
    options: dict[str, Any] = {}
    if os.name == "nt":
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = 0
        options = {"startupinfo": startup, "creationflags": subprocess.CREATE_NO_WINDOW}
    result: dict[str, Any] = {"step": directory.name, "command": command, "passed": False}
    began = time.monotonic()
    require(digest(executable) == executable_sha256, "Native executable changed before the profile check.")
    with log.open("wb") as output:
        process = subprocess.Popen(
            command, cwd=executable.parent, stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT, **options
        )
        try:
            result["exit_code"] = process.wait(timeout=timeout)
        except subprocess.TimeoutExpired as error:
            process.kill()
            process.wait(timeout=10)
            raise AssertionError(f"Native profile check {directory.name} exceeded {timeout:g} seconds.") from error
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=10)
    result["elapsed_seconds"] = round(time.monotonic() - began, 3)
    output_text = log.read_text(encoding="utf-8", errors="replace")
    require(result["exit_code"] == 0, f"Native profile check {directory.name} exited with {result['exit_code']}.")
    require(
        "COSMIC_SMOKE_OK" in output_text, f"Native profile check {directory.name} did not complete its smoke checks."
    )
    # Invalid ConfigFile syntax is expected to log a parser error during the
    # corrupt-primary step. The values below prove recovery rather than merely
    # accepting a zero process exit or restored defaults.
    result["diagnostic_lines"] = [
        line for line in output_text.splitlines() if re.match(r"\s*(?:ERROR|WARNING|SCRIPT ERROR):", line)
    ]
    if directory.name != "corrupt-primary":
        require(
            not result["diagnostic_lines"], f"Native profile check {directory.name} emitted unexpected diagnostics."
        )
    else:
        require(
            all("ConfigFile parse error at " + str(profile) in line for line in result["diagnostic_lines"]),
            "Corrupt-profile recovery emitted diagnostics unrelated to the owned parser fixture.",
        )
    values = read_preferences(profile)
    backup = profile.with_name(profile.name + ".bak")
    read_preferences(backup, validation=False)
    require(digest(executable) == executable_sha256, "Native executable changed during the profile check.")
    result.update({
        "passed": True,
        "profile_sha256": digest(profile),
        "backup_sha256": digest(backup),
        "verified_preferences": values,
        "runtime_log_sha256": digest(log),
    })
    (directory / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--timeout", type=float, default=45)
    args = parser.parse_args()
    executable = args.exe.resolve()
    output = args.output_dir.resolve()
    require(executable.is_file(), f"Native executable is missing: {executable}")
    require(output.is_relative_to(ENGINE.resolve()), "Place recovery fixtures and logs inside this project workspace.")
    require(5 <= args.timeout <= 300, "Timeout must be between 5 and 300 seconds.")
    output.mkdir(parents=True, exist_ok=True)
    profile = output / "profile.cfg"
    backup = output / "profile.cfg.bak"
    require(
        not profile.exists() and not backup.exists(),
        "Refusing to replace existing profile fixtures. Choose a new output directory.",
    )
    require(not (output / "result.json").exists(), "Choose a new output directory to preserve previous results.")
    executable_sha256 = digest(executable)
    result: dict[str, Any] = {
        "schema_version": 1,
        "test": "Actual native local profile persistence and backup recovery",
        "executable_sha256": executable_sha256,
        "fixture_directory": str(output),
        "passed": False,
        "steps": [],
        "limitations": [
            "Only this harness's local profile.cfg fixture is corrupted or removed; the player's normal profile is never accessed.",
            "This establishes local preference roundtrips and backup recovery, not cloud save/account recovery, concurrent writes or power-loss durability.",
        ],
    }
    try:
        with profile.open("x", encoding="utf-8", newline="\n") as fixture:
            fixture.write(SEED)
        result["seed_sha256"] = digest(profile)
        result["steps"].append(
            run_native(executable, output / "valid-primary", profile, executable_sha256, args.timeout)
        )
        # The exact regular file created above is the only corruption target.
        require(
            profile.parent == output and profile.is_file() and not profile.is_symlink(),
            "Owned profile fixture changed unexpectedly.",
        )
        profile.write_text("[invalid profile section\nbroken={\n", encoding="utf-8")
        result["corrupt_primary_sha256"] = digest(profile)
        result["steps"].append(
            run_native(executable, output / "corrupt-primary", profile, executable_sha256, args.timeout)
        )
        require(
            profile.parent == output and profile.is_file() and not profile.is_symlink(),
            "Owned profile fixture changed unexpectedly.",
        )
        profile.unlink()
        require(not profile.exists() and backup.is_file(), "Missing-primary recovery fixture was not staged correctly.")
        result["steps"].append(
            run_native(executable, output / "missing-primary", profile, executable_sha256, args.timeout)
        )
        result["passed"] = len(result["steps"]) == 3 and all(step["passed"] for step in result["steps"])
    except Exception as error:
        result["error"] = str(error)
        result["traceback"] = traceback.format_exc()
    result["generated_utc"] = datetime.now(timezone.utc).isoformat()
    (output / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2))
    return 0 if result["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
