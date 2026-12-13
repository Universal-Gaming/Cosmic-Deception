"""Prepare an isolated, pinned UGN Engine dependency without changing engine releases.

Clone only into the explicit destination, or verify an existing compatible tree.
An existing checkout is never reset, checked out, fetched, staged, or committed.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import subprocess
import sys
from pathlib import Path, PurePosixPath
from typing import Any

HERE = Path(__file__).resolve().parent
HEX40 = re.compile(r"^[0-9a-f]{40}$")


def require(condition: object, message: str) -> None:
    if not condition:
        raise ValueError(message)


def git(destination: Path | None, *arguments: str) -> bytes:
    command = ["git", "--no-optional-locks"] + (["-C", str(destination)] if destination else []) + list(arguments)
    completed = subprocess.run(command, capture_output=True, check=False)
    if completed.returncode:
        detail = completed.stderr.decode("utf-8", errors="replace").strip()
        raise ValueError(f"Git operation failed ({arguments[0]}): {detail}")
    return completed.stdout


def safe_path(destination: Path, name: str) -> Path:
    relative = PurePosixPath(name)
    require(
        not relative.is_absolute() and ".." not in relative.parts and ":" not in name, f"Unsafe dependency path: {name}"
    )
    path = destination.joinpath(*relative.parts)
    require(path.resolve().is_relative_to(destination), f"Dependency path escapes destination: {name}")
    return path


def changed_paths(destination: Path) -> set[str]:
    entries = git(destination, "status", "--porcelain=v1", "-z", "--untracked-files=all").split(b"\0")
    result: set[str] = set()
    for entry in entries:
        if not entry:
            continue
        require(
            len(entry) >= 4 and not ({chr(entry[0]), chr(entry[1])} & {"R", "C"}),
            "Refusing a dependency checkout with renamed or copied entries",
        )
        result.add(entry[3:].decode("utf-8"))
    return result


def blob_id(content: bytes) -> str:
    header = b"blob " + str(len(content)).encode("ascii") + b"\0"
    return hashlib.sha1(header + content).hexdigest()


def tree_id(entries: dict[str, tuple[str, str]]) -> str:
    tree: dict[str, Any] = {}
    for path, item in entries.items():
        parts = PurePosixPath(path).parts
        parent = tree
        for part in parts[:-1]:
            parent = parent.setdefault(part, {})
        parent[parts[-1]] = item

    def digest(nodes: dict[str, Any]) -> str:
        payload = bytearray()
        for name in sorted(
            nodes, key=lambda value: value.encode("utf-8") + (b"/" if isinstance(nodes[value], dict) else b"")
        ):
            item = nodes[name]
            mode, object_id = ("40000", digest(item)) if isinstance(item, dict) else item
            payload.extend(mode.encode("ascii") + b" " + name.encode("utf-8") + b"\0" + bytes.fromhex(object_id))
        header = b"tree " + str(len(payload)).encode("ascii") + b"\0"
        return hashlib.sha1(header + payload).hexdigest()

    return digest(tree)


def materialized_tree(destination: Path, prefix: str, patched_files: dict[str, Any]) -> str:
    entries: dict[str, tuple[str, str]] = {}
    for entry in git(destination, "ls-tree", "-rz", "HEAD", "--", prefix).split(b"\0"):
        if not entry:
            continue
        details, name = entry.split(b"\t", 1)
        mode, _, object_id = details.decode("ascii").split(" ")
        full = name.decode("utf-8")
        relative = full.removeprefix(prefix + "/")
        entries[relative] = (mode, object_id)
    require(bool(entries), f"Dependency tree is missing: {prefix}")
    for name, expected in patched_files.items():
        if name.startswith(prefix + "/"):
            content = safe_path(destination, name).read_bytes()
            entries[name.removeprefix(prefix + "/")] = (expected["mode"], blob_id(content))
    return tree_id(entries)


def compatible(destination: Path, metadata: dict[str, Any]) -> tuple[bool, str]:
    files = metadata["patched_files"]
    for name, expected in files.items():
        path = safe_path(destination, name)
        if not path.is_file() or path.is_symlink():
            return False, f"Patched source is missing: {name}"
        if hashlib.sha256(path.read_bytes()).hexdigest() != expected["sha256"]:
            return False, f"Patched source differs: {name}"
    for name, expected in metadata["build_file_sha256"].items():
        path = safe_path(destination, name)
        if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            return False, f"Build input differs: {name}"
    protected = tuple(prefix + "/" for prefix in metadata["target_trees"])
    extra = {
        name
        for name in changed_paths(destination)
        if name not in files and (name.startswith(protected) or name in metadata["build_file_sha256"])
    }
    if extra:
        return False, "Unrelated modified dependency sources: " + ", ".join(sorted(extra))
    for prefix, expected in metadata["target_trees"].items():
        if materialized_tree(destination, prefix, files) != expected:
            return False, f"Dependency tree differs from the validated sources: {prefix}"
    return True, "Patched sources and dependency trees match the compatibility manifest"


def validate_patch(patch: Path, metadata: dict[str, Any]) -> None:
    require(patch.is_file() and not patch.is_symlink(), f"Missing regular engine patch: {patch}")
    content = patch.read_bytes()
    require(hashlib.sha256(content).hexdigest() == metadata["patch"]["sha256"], "Engine patch checksum mismatch")
    headers = re.findall(r"(?m)^diff --git a/([^\n]+) b/([^\n]+)$", content.decode("utf-8"))
    require(headers and all(source == target for source, target in headers), "Unexpected renamed patch entries")
    require({source for source, _ in headers} == set(metadata["patched_files"]), "Engine patch file set differs")
    require(b"new file mode 120000" not in content, "Engine patch cannot create symbolic links")


def prepare(destination: Path, patch: Path, metadata: dict[str, Any], verify_only: bool) -> dict[str, Any]:
    require(metadata.get("schema_version") == 1, "Unsupported engine compatibility manifest")
    base = metadata["base_revision"]
    require(HEX40.fullmatch(base), "Engine base must be an exact commit SHA")
    require(destination != Path(destination.anchor), "The dependency destination cannot be a filesystem root")
    require(not destination.is_symlink(), "The dependency destination cannot be a symbolic link")
    if destination.exists():
        require(destination.is_dir(), "The dependency destination is not a directory")
    exists = destination.exists() and any(destination.iterdir())
    created = False
    if not exists:
        require(not verify_only, "The engine dependency does not exist; verification does not clone")
        validate_patch(patch, metadata)
        require(destination.parent.is_dir(), "Create the dependency parent directory explicitly before cloning")
        git(
            None,
            "clone",
            "--filter=blob:none",
            "--no-checkout",
            "--no-tags",
            "--",
            metadata["repository_url"],
            str(destination),
        )
        git(destination, "fetch", "--no-tags", "--depth", "1", "origin", base)
        git(destination, "checkout", "--detach", base)
        created = True
    require(
        Path(git(destination, "rev-parse", "--show-toplevel").decode().strip()).resolve() == destination,
        "Destination must be the exact dependency checkout root",
    )
    matched, message = compatible(destination, metadata)
    if matched:
        return {
            "passed": True,
            "already_compatible": True,
            "cloned": created,
            "destination": str(destination),
            "message": message,
            "base_revision": base,
            "patch_sha256": metadata["patch"]["sha256"],
            "target_trees": metadata["target_trees"],
        }
    require(not verify_only, message)
    require(
        not changed_paths(destination),
        "Refusing to patch a dirty dependency checkout; select a fresh dependency directory",
    )
    head = git(destination, "rev-parse", "HEAD").decode().strip()
    require(head == base, f"Dependency HEAD is {head}; a fresh checkout at {base} is required")
    validate_patch(patch, metadata)
    git(destination, "apply", "--check", "--whitespace=error-all", str(patch))
    git(destination, "apply", "--whitespace=error-all", str(patch))
    matched, message = compatible(destination, metadata)
    require(matched, "Engine patch verification failed: " + message)
    return {
        "passed": True,
        "already_compatible": False,
        "cloned": created,
        "destination": str(destination),
        "message": message,
        "base_revision": base,
        "patch_sha256": metadata["patch"]["sha256"],
        "target_trees": metadata["target_trees"],
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--destination", required=True, type=Path)
    parser.add_argument("--manifest", type=Path, default=HERE / "engine-compatibility.json")
    parser.add_argument("--patch", type=Path, default=HERE / "ugn-engine-cosmic.patch")
    parser.add_argument("--verify-only", action="store_true")
    args = parser.parse_args()
    try:
        metadata = json.loads(args.manifest.read_text(encoding="utf-8"))
        require(not args.destination.is_symlink(), "The dependency destination cannot be a symbolic link")
        result = prepare(args.destination.resolve(), args.patch.resolve(), metadata, args.verify_only)
        print(json.dumps(result, indent=2))
        return 0
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        print(json.dumps({"passed": False, "error": str(error)}, indent=2), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
