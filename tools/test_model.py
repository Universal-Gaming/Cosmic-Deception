"""Compile and execute the authoritative C++ simulation tests without engine dependencies."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import time
from pathlib import Path

PROJECT = Path(__file__).resolve().parents[1]
ROOT = PROJECT


def run(command: list[str] | str, **kwargs: object) -> subprocess.CompletedProcess[str]:
    return subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace", **kwargs)


def compiler() -> tuple[list[str], dict[str, str], str]:
    environment = os.environ.copy()
    if os.name == "nt":
        if shutil.which("cl"):
            return ["cl"], environment, "msvc"
        vswhere = (
            Path(environment.get("ProgramFiles(x86)", "C:/Program Files (x86)"))
            / "Microsoft Visual Studio/Installer/vswhere.exe"
        )
        if vswhere.is_file():
            found = run([
                str(vswhere),
                "-latest",
                "-products",
                "*",
                "-requires",
                "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                "-property",
                "installationPath",
            ])
            vcvars = Path(found.stdout.strip()) / "VC/Auxiliary/Build/vcvars64.bat"
            if found.returncode == 0 and vcvars.is_file():
                initialized = run(f'call "{vcvars}" >nul && set', shell=True)
                if initialized.returncode:
                    raise RuntimeError("Visual C++ environment initialization failed.")
                for line in initialized.stdout.splitlines():
                    key, separator, value = line.partition("=")
                    if separator and key:
                        for original in list(environment):
                            if original.lower() == key.lower():
                                del environment[original]
                        environment[key] = value
                search_path = next(value for key, value in environment.items() if key.lower() == "path")
                executable = shutil.which("cl", path=search_path)
                if not executable:
                    raise RuntimeError("Visual C++ environment did not provide cl.exe.")
                return [executable], environment, "msvc"
    for name in ("c++", "g++", "clang++"):
        found = shutil.which(name)
        if found:
            return [found], environment, "unix"
    raise RuntimeError("Install Visual Studio C++ Build Tools, GCC, or Clang to compile model tests.")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=PROJECT / "Build/model-tests")
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    sources = [PROJECT / "native/cosmic_game/cosmic_model.cpp", PROJECT / "tests/model_tests.cpp"]
    command, environment, flavor = compiler()
    executable = output / ("cosmic_model_tests.exe" if os.name == "nt" else "cosmic_model_tests")
    if flavor == "msvc":
        command += ["/nologo", "/std:c++17", "/EHsc", "/W4", "/WX", "/Od", "/MT", f"/Fe:{executable}"]
    else:
        command += ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-pedantic", "-O1", "-o", str(executable)]
    command += [str(path) for path in sources]
    began = time.monotonic()
    built = run(command, cwd=output, env=environment, timeout=120)
    (output / "compile.log").write_text(built.stdout + built.stderr, encoding="utf-8")
    if built.returncode:
        print(built.stdout + built.stderr)
        return 1
    tested = run([str(executable)], cwd=output, env=environment, timeout=120)
    (output / "test.log").write_text(tested.stdout + tested.stderr, encoding="utf-8")
    passed = tested.returncode == 0 and "COSMIC_MODEL_TESTS:PASS" in tested.stdout
    result = {
        "passed": passed,
        "scope": "Standalone authoritative match model; no native transport or renderer exercised",
        "compiler": flavor,
        "elapsed_seconds": round(time.monotonic() - began, 3),
        "source_sha256": {
            path.relative_to(PROJECT).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in [
                *sources,
                PROJECT / "native/cosmic_game/cosmic_model.h",
                PROJECT / "native/cosmic_game/cosmic_visibility.h",
            ]
        },
        "executable_sha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
        "output": tested.stdout + tested.stderr,
    }
    (output / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2))
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
