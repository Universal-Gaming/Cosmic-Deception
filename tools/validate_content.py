#!/usr/bin/env python3
"""Validate native map geometry, task content and generated asset provenance."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import re
import sys
import wave
import xml.etree.ElementTree as ET
from datetime import datetime, timezone
from pathlib import Path

PROJECT = Path(__file__).resolve().parents[1]
MAPS = ("nebula-vanguard", "lunar-outpost-7", "blackstar-station", "crimson-colony")
NUMBER = r"[-+]?(?:\d*\.\d+|\d+\.?\d*)(?:[eE][-+]?\d+)?"
RESOURCE_IGNORED_DIRECTORIES = {
    ".git",
    ".orblit",
    ".godot",
    "build",
    "runtime",
    "_engine",
    "__pycache__",
    ".venv",
    ".pytest_cache",
}


def require(condition: object, message: str) -> None:
    if not condition:
        raise ValueError(message)


def load_json(path: Path) -> object:
    require(path.is_file(), f"Missing content file: {path}")
    return json.loads(path.read_text(encoding="utf-8-sig"))


def finite_numbers(value: object, count: int, label: str) -> list[float]:
    require(isinstance(value, list) and len(value) == count, f"{label}: expected {count} numeric values")
    require(
        all(isinstance(v, (float, int)) and not isinstance(v, bool) and math.isfinite(v) for v in value),
        f"{label}: coordinates must be finite numbers",
    )
    return [float(v) for v in value]


def contains(rect: list[float], point: list[float], margin: float = 0) -> bool:
    x, y, width, height = rect
    return x + margin <= point[0] <= x + width - margin and y + margin <= point[1] <= y + height - margin


def overlaps(a: list[float], b: list[float]) -> bool:
    return min(a[0] + a[2], b[0] + b[2]) > max(a[0], b[0]) and min(a[1] + a[3], b[1] + b[3]) > max(a[1], b[1])


def scene_nodes(path: Path) -> list[tuple[str, str]]:
    source = path.read_text(encoding="utf-8")
    require(source.startswith("[orb_scene "), f"{path.name}: expected a native UGN scene")
    return [(m.group(1), m.group(2)) for m in re.finditer(r"(?ms)^\[node ([^\n]+)\]\r?\n(.*?)(?=^\[node |\Z)", source)]


def tuple_property(block: str, name: str, constructor: str, count: int) -> list[float] | None:
    found = re.search(rf"(?m)^{re.escape(name)}\s*=\s*{constructor}\(([^)]+)\)", block)
    if not found:
        return None
    values = [float(value.strip()) for value in found.group(1).split(",")]
    require(len(values) == count and all(math.isfinite(value) for value in values), f"Invalid native {name}")
    return values


def native_map(path: Path) -> dict[str, object]:
    """Read the same axis-aligned polygon bounds and translations as the runtime."""
    nodes = scene_nodes(path)
    indexed: dict[str, tuple[str, str, str]] = {}
    for header, block in nodes:
        name = re.search(r'name="([^"/]+)"', header)
        parent = re.search(r'parent="([^"]+)"', header)
        require(name is not None, f"{path.name}: native node has no name")
        if parent is None:
            key, parent_path = ".", ""
        else:
            parent_path = parent.group(1)
            key = name.group(1) if parent_path == "." else f"{parent_path}/{name.group(1)}"
        require(key not in indexed, f"{path.name}: duplicate native node path {key}")
        require('type="Cosmic' not in header, f"{path.name}: maps must serialize standard native classes")
        indexed[key] = (header, block, parent_path)

    def position(key: str) -> list[float]:
        result = [0.0, 0.0]
        visited: set[str] = set()
        while key:
            require(key in indexed and key not in visited, f"{path.name}: invalid native parent path {key}")
            visited.add(key)
            _, block, parent_path = indexed[key]
            require(
                re.search(r"(?m)^(?:transform|top_level)\s*=", block) is None,
                f"{path.name}: authored gameplay nodes cannot use transform/top_level overrides",
            )
            for field in ("rotation", "rotation_degrees", "skew"):
                found = re.search(rf"(?m)^{field}\s*=\s*(.*?)\s*$", block)
                require(
                    found is None or (math.isfinite(float(found.group(1))) and abs(float(found.group(1))) < 1e-7),
                    f"{path.name}: gameplay geometry must remain unrotated/unskewed",
                )
            scale = tuple_property(block, "scale", "Vector2", 2)
            require(
                scale is None or scale == [1.0, 1.0], f"{path.name}: gameplay node/parent scale must be Vector2(1, 1)"
            )
            translation = tuple_property(block, "position", "Vector2", 2) or [0.0, 0.0]
            result = [result[0] + translation[0], result[1] + translation[1]]
            key = parent_path
        return result

    floors: list[dict[str, object]] = []
    stations: dict[int, dict[str, object]] = {}
    spawns: dict[int, list[float]] = {}
    emergency: list[float] | None = None
    for key, (header, block, _) in indexed.items():
        walkable = re.search(r"(?m)^metadata/walkable\s*=\s*true\s*$", block)
        station = re.search(r"(?m)^metadata/station_id\s*=\s*(-?\d+)\s*$", block)
        spawn = re.search(r"(?m)^metadata/spawn_id\s*=\s*(-?\d+)\s*$", block)
        is_emergency = re.search(r"(?m)^metadata/emergency\s*=\s*true\s*$", block)
        if not (walkable or station or spawn or is_emergency):
            continue
        point = position(key)
        if walkable:
            polygon = re.search(r"(?m)^polygon\s*=\s*PackedVector2Array\(([^)]*)\)", block)
            if polygon:
                values = [float(value.strip()) for value in polygon.group(1).split(",") if value.strip()]
                require(
                    len(values) in (8, 10) and all(math.isfinite(value) for value in values),
                    f"{path.name}: walkable polygon must have four rectangular corners",
                )
                points = list(zip(values[::2], values[1::2]))
                if len(points) == 5:
                    require(points[-1] == points[0], f"{path.name}: fifth polygon point must close the rectangle")
                    points.pop()
                xs, ys = sorted({p[0] for p in points}), sorted({p[1] for p in points})
                require(
                    len(xs) == len(ys) == 2 and set(points) == {(x, y) for x in xs for y in ys},
                    f"{path.name}: walkables must be axis-aligned rectangles",
                )
                for a, b in zip(points, points[1:] + points[:1]):
                    require(
                        a[0] == b[0] or a[1] == b[1], f"{path.name}: walkable polygon edges cannot cross diagonally"
                    )
                offset = tuple_property(block, "offset", "Vector2", 2)
                require(
                    offset is None or offset == [0.0, 0.0], f"{path.name}: walkable polygon offset must remain zero"
                )
                rect = [xs[0], ys[0], xs[1] - xs[0], ys[1] - ys[0]]
            else:
                rect = tuple_property(block, "metadata/rect", "Rect2", 4)
                require(rect is not None, f"{path.name}: native walkable has no polygon or rectangle metadata")
            floors.append({
                "path": key,
                "name": key.rsplit("/", 1)[-1],
                "rect": [rect[0] + point[0], rect[1] + point[1], rect[2], rect[3]],
            })
        if station:
            kind = re.search(r"(?m)^metadata/task_kind\s*=\s*(-?\d+)\s*$", block)
            require(kind is not None, f"{path.name}: station has no task kind")
            identifier = int(station.group(1))
            require(identifier not in stations, f"{path.name}: duplicate native station ID")
            label = re.search(r'(?m)^metadata/task_name\s*=\s*"([^"]*)"', block)
            stations[identifier] = {
                "kind": int(kind.group(1)),
                "position": point,
                "name": label.group(1) if label else None,
            }
        if spawn:
            identifier = int(spawn.group(1))
            require(identifier not in spawns, f"{path.name}: duplicate native spawn ID")
            spawns[identifier] = point
        if is_emergency:
            require(emergency is None, f"{path.name}: multiple emergency meeting markers")
            emergency = point
    require(floors and stations and spawns, f"{path.name}: incomplete native gameplay metadata")
    return {"floors": floors, "stations": stations, "spawns": spawns, "emergency": emergency}


def sync_mirrors(project: Path) -> list[str]:
    """Update geometry mirrors without rewriting authored native scenes or assets."""
    changed = []
    pending: list[tuple[Path, dict[str, object]]] = []
    for slug in MAPS:
        path = project / "maps" / f"{slug}.json"
        data = load_json(path)
        require(isinstance(data, dict), f"{slug}: expected a map JSON object")
        native = native_map(project / "maps" / f"{slug}.oscn")
        original = json.dumps(data, sort_keys=True)
        rects = [floor["rect"] for floor in native["floors"]]
        if sorted(data.get("walkables", [])) != sorted(rects):
            data["walkables"] = rects
        for floor in native["floors"]:
            match = re.fullmatch(r"(Room|Corridor)(\d+)", floor["name"])
            if match:
                entries = data.get("rooms" if match.group(1) == "Room" else "corridors", [])
                for entry in entries:
                    if entry.get("id") == int(match.group(2)):
                        entry["rect"] = floor["rect"]
        old_stations = {entry["id"]: entry for entry in data.get("stations", [])}
        data["stations"] = []
        for identifier, station in sorted(native["stations"].items()):
            entry = old_stations.get(identifier, {"id": identifier, "room": -1})
            entry.update({"kind": station["kind"], "position": station["position"]})
            if station["name"]:
                entry["name"] = station["name"]
            data["stations"].append(entry)
        data["spawns"] = [point for _, point in sorted(native["spawns"].items())]
        if native["emergency"] is not None:
            data["emergency"] = native["emergency"]
        if json.dumps(data, sort_keys=True) != original:
            # Preserve integers in generated metadata when coordinates are integral.
            def normalize(value: object) -> object:
                if isinstance(value, float) and value.is_integer():
                    return int(value)
                if isinstance(value, list):
                    return [normalize(item) for item in value]
                if isinstance(value, dict):
                    return {key: normalize(item) for key, item in value.items()}
                return value

            pending.append((path, normalize(data)))
    # Validate every scene's syntax before changing any mirror.
    for path, data in pending:
        path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8", newline="\n")
        changed.append(path.name)
    return changed


def validate_map(project: Path, slug: str) -> dict[str, object]:
    data = load_json(project / "maps" / f"{slug}.json")
    require(isinstance(data, dict) and data.get("schema_version") == 1, f"{slug}: unsupported map schema")
    bounds = finite_numbers(data.get("bounds"), 4, f"{slug} bounds")
    require(bounds[2] > 0 and bounds[3] > 0, f"{slug}: invalid map bounds")
    walkables = data.get("walkables")
    require(isinstance(walkables, list) and len(walkables) >= 10, f"{slug}: too few walkable rooms/corridors")
    rects = [finite_numbers(rect, 4, f"{slug} walkable {index}") for index, rect in enumerate(walkables)]
    for index, rect in enumerate(rects):
        require(rect[2] >= 32 and rect[3] >= 32, f"{slug}: walkable {index} is narrower than player clearance")
        require(
            contains(bounds, rect[:2]) and contains(bounds, [rect[0] + rect[2], rect[1] + rect[3]]),
            f"{slug}: walkable {index} lies outside map bounds",
        )
    visited = {0}
    pending = [0]
    while pending:
        current = pending.pop()
        for index, rect in enumerate(rects):
            if index not in visited and overlaps(rects[current], rect):
                visited.add(index)
                pending.append(index)
    require(len(visited) == len(rects), f"{slug}: room/corridor geometry is disconnected")
    spawn = finite_numbers(data.get("spawn"), 2, f"{slug} spawn")
    require(any(contains(rect, spawn, 16) for rect in rects), f"{slug}: spawn lies outside walkable space")
    spawns = data.get("spawns")
    require(isinstance(spawns, list) and len(spawns) >= 15, f"{slug}: requires 15 safe spawn positions")
    for index, position in enumerate(spawns):
        point = finite_numbers(position, 2, f"{slug} spawn {index}")
        require(any(contains(rect, point, 16) for rect in rects), f"{slug}: spawn {index} is obstructed")
    stations = data.get("stations")
    require(isinstance(stations, list) and len(stations) >= 20, f"{slug}: requires at least 20 task stations")
    ids: set[int] = set()
    kinds: set[int] = set()
    for station in stations:
        require(isinstance(station, dict), f"{slug}: invalid station")
        identifier, kind = station.get("id"), station.get("kind")
        require(isinstance(identifier, int) and identifier not in ids, f"{slug}: duplicate/invalid station ID")
        require(isinstance(kind, int) and 0 <= kind < 20, f"{slug}: invalid task kind")
        ids.add(identifier)
        kinds.add(kind)
        point = finite_numbers(station.get("position"), 2, f"{slug} station {identifier}")
        require(any(contains(rect, point, 16) for rect in rects), f"{slug}: station {identifier} is unreachable")
        require(isinstance(station.get("name"), str) and station["name"].strip(), f"{slug}: unnamed station")
    require(kinds == set(range(20)), f"{slug}: missing task kinds {sorted(set(range(20)) - kinds)}")

    native = native_map(project / "maps" / f"{slug}.oscn")
    native_rects = [floor["rect"] for floor in native["floors"]]
    native_stations = native["stations"]
    require(sorted(native_rects) == sorted(rects), f"{slug}: native geometry and JSON mirror differ; update the mirror")
    require(set(native_stations) == ids, f"{slug}: native scene station IDs differ from JSON mirror")
    for station in stations:
        require(
            native_stations[station["id"]]["kind"] == station["kind"]
            and native_stations[station["id"]]["position"] == station["position"],
            f"{slug}: native station {station['id']} differs from JSON mirror",
        )
    require(
        [point for _, point in sorted(native["spawns"].items())] == spawns,
        f"{slug}: native spawn positions differ from JSON mirror",
    )
    require(native["emergency"] == data.get("emergency"), f"{slug}: native emergency marker differs from JSON mirror")
    return {"map": slug, "walkable_rectangles": len(rects), "stations": len(ids), "spawn_positions": len(spawns)}


def resource_references(project: Path) -> int:
    project = project.resolve()
    count = 0

    def walk_error(error: OSError) -> None:
        raise error

    for directory, children, filenames in os.walk(project, topdown=True, followlinks=False, onerror=walk_error):
        current = Path(directory)
        children[:] = [
            name
            for name in children
            if name.casefold() not in RESOURCE_IGNORED_DIRECTORIES and not (current / name / ".oignore").is_file()
        ]
        for filename in filenames:
            path = current / filename
            if path.suffix.casefold() not in {".oscn", ".ores", ".ograph"}:
                continue
            require(path.resolve().is_relative_to(project), f"Native resource source escapes project: {path}")
            for relative in re.findall(r'"res://([^"\r\n]+)"', path.read_text(encoding="utf-8")):
                resource = (project / relative).resolve()
                require(resource.is_relative_to(project), f"Resource reference escapes project: {path}: {relative}")
                require(resource.is_file(), f"Missing native resource: {path}: {relative}")
                count += 1
    return count


def validate_assets(project: Path) -> dict[str, int]:
    manifest = load_json(project / "assets/manifest.json")
    require(isinstance(manifest, dict) and manifest.get("schema_version") == 1, "Unsupported asset manifest schema")
    assets = manifest.get("assets")
    require(isinstance(assets, list) and assets, "Asset manifest is empty")
    paths: set[str] = set()
    svg_count = wav_count = 0
    for entry in assets:
        require(isinstance(entry, dict), "Asset manifest entry must be an object")
        relative = entry.get("path")
        require(isinstance(relative, str) and relative not in paths, "Asset path is invalid or duplicated")
        paths.add(relative)
        path = (project / relative).resolve()
        if not path.is_file() and not relative.startswith("assets/"):
            path = (project / "assets" / relative).resolve()
        require(path.is_relative_to(project / "assets") and path.is_file(), f"Missing/unsafe asset: {relative}")
        require(not path.is_symlink(), f"Asset may not be a symlink: {relative}")
        require(
            hashlib.sha256(path.read_bytes()).hexdigest() == entry.get("sha256"), f"Asset hash mismatch: {relative}"
        )
        if "bytes" in entry:
            require(path.stat().st_size == entry["bytes"], f"Asset size mismatch: {relative}")
        require(entry.get("license") and entry.get("method"), f"Asset lacks provenance/license: {relative}")
        if path.suffix.lower() == ".svg":
            root = ET.parse(path).getroot()
            require(root.tag.rsplit("}", 1)[-1] == "svg", f"Invalid SVG root: {relative}")
            require(root.get("viewBox") or (root.get("width") and root.get("height")), f"SVG has no size: {relative}")
            svg_count += 1
        elif path.suffix.lower() == ".wav":
            with wave.open(str(path), "rb") as audio:
                require(audio.getnchannels() in (1, 2), f"Unsupported channel count: {relative}")
                require(audio.getsampwidth() == 2 and audio.getframerate() >= 22050, f"Invalid PCM format: {relative}")
                require(audio.getnframes() > 0, f"Empty audio asset: {relative}")
            wav_count += 1
    require(svg_count >= 4 and wav_count >= 2, "Missing original artwork or audio assets")
    return {"assets": len(assets), "svg": svg_count, "wav": wav_count}


def validate(project: Path) -> dict[str, object]:
    project = project.resolve()
    tasks = load_json(project / "content/tasks.json")
    if isinstance(tasks, dict):
        tasks = tasks.get("tasks")
    require(isinstance(tasks, list) and len(tasks) >= 20, "Requires at least 20 task definitions")
    require((project / "ASSET_LICENSES.md").is_file(), "Missing asset licensing and generation methods")
    maps = [validate_map(project, slug) for slug in MAPS]
    return {
        "schema_version": 1,
        "test": "native content, geometry, references and generated asset integrity",
        "passed": True,
        "maps": maps,
        "task_definitions": len(tasks),
        "resource_references": resource_references(project),
        **validate_assets(project),
        "limitations": [
            "Content integrity does not establish visual polish, map balance, or twenty distinct minigame mechanics."
        ],
        "generated_utc": datetime.now(timezone.utc).isoformat(),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project", type=Path, default=PROJECT)
    parser.add_argument("--output", type=Path)
    parser.add_argument(
        "--sync-json",
        action="store_true",
        help="Derive JSON geometry mirrors from authored native scenes before validation",
    )
    args = parser.parse_args()
    try:
        changed = sync_mirrors(args.project.resolve()) if args.sync_json else []
        result = validate(args.project)
        if args.sync_json:
            result["synchronized_mirrors"] = changed
    except (OSError, ValueError, TypeError, KeyError, ET.ParseError, wave.Error) as error:
        result = {"schema_version": 1, "passed": False, "error": str(error)}
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(json.dumps(result, indent=2))
    return 0 if result["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
