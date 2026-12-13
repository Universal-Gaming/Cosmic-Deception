#!/usr/bin/env python3
"""Create original deterministic Cosmic Deception native maps, vectors and PCM audio.

The editable .oscn scene is the runtime source of truth. JSON mirrors make the
same geometry available to dedicated-server validation and content diagnostics.
No third-party game assets, geographic data or generative-service keys are used.
"""

from __future__ import annotations

import argparse
import hashlib
import html
import json
import math
import random
import struct
import wave
from io import BytesIO
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ENGINE = ROOT.parents[1]
OUTPUTS: dict[str, bytes] = {}
RATE = 22050
COLORS = ["#26cfff", "#9d7bff", "#5bf2cb", "#ff9567"]
TASKS = [
    ("Power Routing", "route", "Connect source and destination nodes in the indicated order."),
    ("Spectral Alignment", "align", "Align the three spectral channels with their target marks."),
    ("Reactor Stabilization", "balance", "Balance the three reactor outputs to the target values."),
    ("Sample Analysis", "sequence", "Repeat the sample's measured pulse sequence."),
    ("Data Reconstruction", "order", "Drag each requested memory address into the reconstruction slot."),
    ("Cargo Sorting", "sort", "Send each marked container to the matching storage bay."),
    ("Coolant Repair", "valve", "Turn the coolant valve clockwise through the requested quarter turns."),
    ("Oxygen Restoration", "filter", "Remove contaminant cells and retain the clean filters."),
    ("Navigation Calibration", "angle", "Calibrate the heading to the displayed bearing."),
    ("Satellite Tracking", "track", "Track the relay's numbered coordinates."),
    ("Ventilation Service", "clean", "Clear every blocked fan channel."),
    ("Machinery Reboot", "switch", "Set the breaker pattern to the diagnostic reference."),
    ("Communications Decode", "code", "Enter the rotating relay authentication code."),
    ("Battery Equalization", "charge", "Equalize charge levels without exceeding capacity."),
    ("Gravity Calibration", "gravity", "Set the gravitational vector to the target axis."),
    ("Crystal Resonance", "resonance", "Tune the crystal's frequency to the displayed target."),
    ("Fuel Transfer", "transfer", "Transfer the exact specified quantity of fuel."),
    ("Hydroponic Care", "growth", "Activate irrigation for the highlighted plant beds."),
    ("Pressure Seal", "pressure", "Close the pressure seals in their numbered order."),
    ("Drone Diagnostics", "diagnostic", "Identify and reset the failed diagnostic modules."),
]


def emit(path: str, data: str | bytes) -> None:
    OUTPUTS[path] = data.encode("utf-8") if isinstance(data, str) else data


def document(path: str, value: object) -> None:
    emit(path, json.dumps(value, indent=2, ensure_ascii=False) + "\n")


def v(values: list[float] | tuple[float, ...]) -> str:
    return ", ".join(f"{n:g}" for n in values)


def color(value: str, alpha: float = 1) -> str:
    return "Color(" + v(tuple(int(value[i : i + 2], 16) / 255 for i in (1, 3, 5)) + (alpha,)) + ")"


def svg(width: int, height: int, body: str, definitions: str = "") -> str:
    return (
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" '
        f'viewBox="0 0 {width} {height}"><defs>{definitions}</defs>{body}</svg>\n'
    )


def make_maps() -> list[dict]:
    layouts = [
        (
            "Nebula Vanguard",
            "nebula-vanguard",
            "deep-space exploration vessel",
            [
                ("Navigation", 80, 150, 320, 390),
                ("Observation", 490, 120, 320, 420),
                ("Medical", 920, 150, 360, 390),
                ("Security", 1390, 150, 320, 390),
                ("Communications", 1800, 150, 320, 390),
                ("Engineering", 80, 960, 320, 390),
                ("Cargo", 490, 960, 320, 420),
                ("Reactor", 920, 960, 360, 390),
                ("Life Support", 1390, 960, 320, 390),
                ("Crew Quarters", 1800, 960, 320, 390),
            ],
            [(100, 680, 2000, 140)],
            [
                (240, 480, 130, 260),
                (640, 480, 130, 260),
                (1030, 480, 140, 260),
                (1480, 480, 130, 260),
                (1890, 480, 130, 260),
                (240, 760, 130, 260),
                (640, 760, 130, 260),
                (1030, 760, 140, 260),
                (1480, 760, 130, 260),
                (1890, 760, 130, 260),
            ],
        ),
        (
            "Lunar Outpost 7",
            "lunar-outpost-7",
            "lunar research and mining colony",
            [
                ("Solar Control", 100, 120, 360, 310),
                ("Geology Lab", 700, 100, 340, 330),
                ("Communications", 1200, 100, 350, 330),
                ("Observatory", 1760, 120, 340, 310),
                ("Mining Facility", 100, 610, 360, 310),
                ("Central Habitat", 870, 610, 460, 310),
                ("Oxygen Processing", 1760, 610, 340, 310),
                ("Medical", 100, 1110, 420, 280),
                ("Hydroponics", 850, 1110, 480, 280),
                ("Ice Extraction", 1680, 1110, 420, 280),
            ],
            [
                (270, 470, 1670, 130),
                (270, 980, 1670, 130),
                (270, 350, 130, 930),
                (1870, 350, 130, 930),
                (1035, 470, 130, 720),
            ],
            [(810, 370, 130, 180), (1320, 370, 130, 180), (390, 700, 560, 130), (1250, 700, 600, 130)],
        ),
        (
            "Blackstar Station",
            "blackstar-station",
            "orbital gravity research station",
            [
                ("Gravity Nexus", 870, 580, 460, 340),
                ("Cryogenic Vault", 90, 110, 370, 330),
                ("Experimental Lab", 890, 100, 420, 310),
                ("Observation", 1740, 110, 370, 330),
                ("Engineering", 90, 610, 370, 310),
                ("Security", 1740, 610, 370, 310),
                ("Emergency Control", 90, 1110, 370, 280),
                ("Dark Matter Lab", 890, 1120, 420, 280),
                ("Communications", 1740, 1110, 370, 280),
                ("Medical Annex", 530, 830, 260, 290),
            ],
            [
                (260, 480, 1670, 130),
                (260, 980, 1670, 130),
                (260, 350, 130, 880),
                (1810, 350, 130, 880),
                (1035, 350, 130, 870),
            ],
            [(350, 700, 600, 130), (1250, 700, 600, 130), (620, 720, 130, 230)],
        ),
        (
            "Crimson Colony",
            "crimson-colony",
            "red-desert industrial settlement",
            [
                ("Refinery", 90, 100, 420, 350),
                ("Power Generation", 690, 120, 360, 330),
                ("Research", 1240, 100, 360, 350),
                ("Communications", 1770, 120, 340, 330),
                ("Mining Shafts", 90, 600, 420, 340),
                ("Colony Concourse", 880, 610, 440, 310),
                ("Greenhouse", 1700, 600, 410, 340),
                ("Habitat West", 90, 1110, 480, 280),
                ("Atmosphere Plant", 880, 1110, 440, 280),
                ("Habitat East", 1630, 1110, 480, 280),
            ],
            [
                (270, 470, 1660, 130),
                (270, 980, 1660, 130),
                (1035, 370, 130, 850),
                (270, 370, 130, 870),
                (1840, 370, 130, 870),
            ],
            [(800, 370, 130, 180), (1340, 370, 130, 180), (440, 710, 510, 130), (1250, 710, 520, 130)],
        ),
    ]
    result = []
    for index, (name, slug, environment, roomdefs, trunks, branches) in enumerate(layouts):
        rooms = [{"id": i, "name": room[0], "rect": list(room[1:])} for i, room in enumerate(roomdefs)]
        corridors = [{"id": i, "rect": list(rect)} for i, rect in enumerate(trunks + branches)]
        stations = []
        for room in rooms:
            x, y, w, h = room["rect"]
            for side in range(2):
                ident = room["id"] * 2 + side
                stations.append({
                    "id": ident,
                    "kind": ident,
                    "name": TASKS[ident][0],
                    "room": room["name"],
                    "position": [x + (85 if side == 0 else w - 85), y + h // 2 + 30],
                })
        spawns = [[1100 + (i % 5 - 2) * 28, 750 + (i // 5 - 1) * 28] for i in range(15)]
        data = {
            "schema_version": 1,
            "id": index,
            "map_name": name,
            "slug": slug,
            "environment": environment,
            "bounds": [0, 0, 2200, 1500],
            "spawn": [1100, 750],
            "rooms": rooms,
            "corridors": corridors,
            "walkables": [r["rect"] for r in rooms + corridors],
            "stations": stations,
            "spawns": spawns,
            "emergency": [1100, 750],
            "doors": [
                {"id": i, "position": [r["rect"][0] + r["rect"][2] // 2, r["rect"][1] + r["rect"][3] - 12]}
                for i, r in enumerate(rooms[:5])
            ],
            "vents": [
                {
                    "id": i,
                    "position": [r["rect"][0] + 55, r["rect"][1] + r["rect"][3] - 55],
                    "links": [(i + 1) % 4, (i + 3) % 4],
                }
                for i, r in enumerate(rooms[::3])
            ],
            "sabotages": [
                {"kind": kind, "position": stations[task]["position"]}
                for kind, task in [("reactor", 2), ("oxygen", 7), ("lights", 0), ("communications", 12)]
            ],
            "hazard": ["nebula-flux", "solar-storm", "gravity-shear", "dust-front"][index],
        }
        result.append(data)
        document(f"maps/{slug}.json", data)
        emit(f"maps/{slug}.oscn", native_map(data))
        emit(f"assets/backgrounds/{slug}.svg", loading_art(data))
    return result


def boundary_segments(rects: list[list[int]]) -> list[tuple[int, int, int, int]]:
    """Extract merged exposed edges of a rectangle union for editable collision walls."""
    xs = sorted({r[0] for r in rects} | {r[0] + r[2] for r in rects})
    ys = sorted({r[1] for r in rects} | {r[1] + r[3] for r in rects})
    cells = set()
    for ix in range(len(xs) - 1):
        for iy in range(len(ys) - 1):
            cx, cy = (xs[ix] + xs[ix + 1]) / 2, (ys[iy] + ys[iy + 1]) / 2
            if any(x <= cx <= x + w and y <= cy <= y + h for x, y, w, h in rects):
                cells.add((ix, iy))
    horizontal: dict[int, list[tuple[int, int]]] = {}
    vertical: dict[int, list[tuple[int, int]]] = {}
    for ix, iy in cells:
        for dy, yy in [(-1, ys[iy]), (1, ys[iy + 1])]:
            if (ix, iy + dy) not in cells:
                horizontal.setdefault(yy, []).append((xs[ix], xs[ix + 1]))
        for dx, xx in [(-1, xs[ix]), (1, xs[ix + 1])]:
            if (ix + dx, iy) not in cells:
                vertical.setdefault(xx, []).append((ys[iy], ys[iy + 1]))
    result = []
    for horizontal_axis, groups in [(True, horizontal), (False, vertical)]:
        for fixed, spans in sorted(groups.items()):
            merged: list[list[int]] = []
            for start, end in sorted(spans):
                if merged and merged[-1][1] == start:
                    merged[-1][1] = end
                else:
                    merged.append([start, end])
            for start, end in merged:
                result.append((start, fixed, end, fixed) if horizontal_axis else (fixed, start, fixed, end))
    return result


def native_map(data: dict) -> str:
    walls = boundary_segments(data["walkables"])
    out = [f"[orb_scene load_steps={len(walls) + 1} format=3]\n"]
    for i, (x1, y1, x2, y2) in enumerate(walls):
        out.append(
            f'[sub_resource type="RectangleShape2D" id="Wall{i}"]\nsize = Vector2({abs(x2 - x1) + 8}, {abs(y2 - y1) + 8})\n'
        )
    out.append(
        f'[node name="{data["map_name"].replace(" ", "")}" type="Entity2D"]\n'
        f'metadata/map_name = "{data["map_name"]}"\nmetadata/map_id = {data["id"]}\n'
        "metadata/bounds = Rect2(0, 0, 2200, 1500)\nmetadata/spawn = Vector2(1100, 750)\n"
        "metadata/emergency_position = Vector2(1100, 750)\n"
    )
    out.append('[node name="Walkables" type="Entity2D" parent="."]\n')
    accent = COLORS[data["id"]]
    for i, entry in enumerate(data["corridors"] + data["rooms"]):
        x, y, w, h = entry["rect"]
        is_room = "name" in entry
        node = f"{'Room' if is_room else 'Corridor'}{entry['id']:02d}"
        dark = ["#172038", "#1c2540", "#22213f", "#302132"][data["id"]]
        out.append(
            f'[node name="{node}" type="Polygon2D" parent="Walkables"]\n'
            f"position = Vector2({x}, {y})\npolygon = PackedVector2Array(0, 0, {w}, 0, {w}, {h}, 0, {h})\n"
            f"color = {color(dark)}\nmetadata/walkable = true\nmetadata/rect = Rect2(0, 0, {w}, {h})\n"
        )
        if is_room:
            out.append(f'metadata/room_name = "{entry["name"]}"\n')
            path = f"Walkables/{node}"
            out.append(
                f'[node name="Inset" type="Polygon2D" parent="{path}"]\n'
                f"polygon = PackedVector2Array(12, 12, {w - 12}, 12, {w - 12}, {h - 12}, 12, {h - 12})\n"
                f"color = {color('#24304a', 0.8)}\n"
            )
            out.append(
                f'[node name="Accent" type="Line2D" parent="{path}"]\n'
                f"points = PackedVector2Array(28, 26, {w - 28}, 26)\nwidth = 3.0\ndefault_color = {color(accent, 0.8)}\n"
            )
            out.append(
                f'[node name="RoomName" type="Label" parent="{path}"]\n'
                f"offset_left = 25.0\noffset_top = 38.0\noffset_right = {w - 20}.0\noffset_bottom = 80.0\n"
                f"theme_override_colors/font_color = {color('#b6cbe0')}\ntheme_override_font_sizes/font_size = 22\n"
                f'text = "{entry["name"].upper()}"\nmouse_filter = 2\n'
            )
            for grid in range(1, h // 60):
                gy = grid * 60
                out.append(
                    f'[node name="FloorSeam{grid}" type="Line2D" parent="{path}"]\n'
                    f"points = PackedVector2Array(16, {gy}, {w - 16}, {gy})\nwidth = 1.0\n"
                    f"default_color = {color('#7182a0', 0.12)}\n"
                )
            for prop in range(3):
                px = 50 + prop * (w - 100) // 2
                py = h - 42
                out.append(
                    f'[node name="Equipment{prop}" type="Polygon2D" parent="{path}"]\n'
                    f"position = Vector2({px}, {py})\npolygon = PackedVector2Array(-22, -12, 22, -12, 26, 12, -26, 12)\n"
                    f"color = {color('#101a30')}\n"
                )
                out.append(
                    f'[node name="Status" type="Line2D" parent="{path}/Equipment{prop}"]\n'
                    f"points = PackedVector2Array(-12, 0, 12, 0)\nwidth = 3.0\ndefault_color = {color(accent, 0.6)}\n"
                )
    out.append('[node name="Walls" type="StaticBody2D" parent="."]\ncollision_layer = 1\ncollision_mask = 0\n')
    for i, (x1, y1, x2, y2) in enumerate(walls):
        out.append(
            f'[node name="Wall{i:03d}" type="CollisionShape2D" parent="Walls"]\n'
            f'position = Vector2({(x1 + x2) / 2:g}, {(y1 + y2) / 2:g})\nshape = SubResource("Wall{i}")\n'
        )
        out.append(
            f'[node name="Edge{i:03d}" type="Line2D" parent="Walls"]\n'
            f"points = PackedVector2Array({x1}, {y1}, {x2}, {y2})\nwidth = 7.0\n"
            f"default_color = {color('#61778d')}\n"
        )
        out.append(
            f'[node name="Light{i:03d}" type="Line2D" parent="Walls"]\n'
            f"points = PackedVector2Array({x1}, {y1}, {x2}, {y2})\nwidth = 1.5\n"
            f"default_color = {color(accent, 0.45)}\n"
        )
    out.append('[node name="Stations" type="Entity2D" parent="."]\n')
    for station in data["stations"]:
        x, y = station["position"]
        name = f"Station{station['id']:02d}"
        out.append(
            f'[node name="{name}" type="Entity2D" parent="Stations"]\nposition = Vector2({x}, {y})\n'
            f"metadata/station_id = {station['id']}\nmetadata/task_kind = {station['kind']}\n"
            f'metadata/task_name = "{station["name"]}"\nmetadata/room = "{station["room"]}"\n'
        )
        out.append(
            f'[node name="Console" type="Polygon2D" parent="Stations/{name}"]\n'
            f"polygon = PackedVector2Array(-33, -23, 28, -23, 37, 6, 29, 24, -30, 24, -38, 6)\n"
            f"color = {color('#090e22')}\n"
        )
        out.append(
            f'[node name="Screen" type="Polygon2D" parent="Stations/{name}"]\n'
            f"polygon = PackedVector2Array(-23, -15, 21, -15, 26, 5, -28, 5)\n"
            f"color = {color(accent, 0.8)}\n"
        )
        out.append(
            f'[node name="Signal" type="Line2D" parent="Stations/{name}"]\n'
            f"points = PackedVector2Array(-18, -3, -9, -3, -4, -10, 3, 2, 11, -8, 19, -8)\n"
            f"width = 2.0\ndefault_color = {color('#e8fbff')}\n"
        )
        out.append(
            f'[node name="Number" type="Label" parent="Stations/{name}"]\n'
            f"offset_left = -22.0\noffset_top = 29.0\noffset_right = 30.0\noffset_bottom = 53.0\n"
            f'theme_override_font_sizes/font_size = 15\ntext = "{station["id"] + 1:02d}"\nmouse_filter = 2\n'
        )
    out.append('[node name="Spawns" type="Entity2D" parent="."]\n')
    for i, (x, y) in enumerate(data["spawns"]):
        out.append(
            f'[node name="Spawn{i:02d}" type="Marker2D" parent="Spawns"]\nposition = Vector2({x}, {y})\nmetadata/spawn_id = {i}\n'
        )
    out.append(
        '[node name="Emergency" type="Marker2D" parent="."]\nposition = Vector2(1100, 750)\nmetadata/emergency = true\n'
    )
    for group, key, kind in [
        ("Vents", "vents", "vent"),
        ("Doors", "doors", "door"),
        ("Sabotages", "sabotages", "sabotage"),
    ]:
        out.append(f'[node name="{group}" type="Entity2D" parent="."]\n')
        for i, obj in enumerate(data[key]):
            x, y = obj["position"]
            out.append(
                f'[node name="{kind.title()}{i:02d}" type="Marker2D" parent="{group}"]\n'
                f"position = Vector2({x}, {y})\nmetadata/{kind}_id = {i}\n"
            )
            if kind == "sabotage":
                out.append(f'metadata/sabotage_kind = "{obj["kind"]}"\n')
            if kind == "vent":
                out.append(f"metadata/links = PackedInt32Array({v(obj['links'])})\n")
                out.append(
                    f'[node name="Grille" type="Polygon2D" parent="{group}/{kind.title()}{i:02d}"]\n'
                    "polygon = PackedVector2Array(-21, -14, 21, -14, 25, 14, -25, 14)\ncolor = Color(0.1, 0.14, 0.24, 1)\n"
                )
    return "\n".join(out) + "\n"


def loading_art(data: dict) -> str:
    rng = random.Random(90210 + data["id"])
    accent = COLORS[data["id"]]
    defs = (
        '<linearGradient id="space" x2="1" y2="1"><stop stop-color="#050816"/>'
        '<stop offset=".55" stop-color="#15103c"/><stop offset="1" stop-color="#331568"/></linearGradient>'
        f'<radialGradient id="nebula"><stop stop-color="{accent}" stop-opacity=".34"/>'
        '<stop offset="1" stop-color="#5120a8" stop-opacity="0"/></radialGradient>'
        '<linearGradient id="hull" x2=".5" y2="1"><stop stop-color="#526580"/>'
        '<stop offset=".4" stop-color="#26344c"/><stop offset="1" stop-color="#0a1025"/></linearGradient>'
    )
    body = '<rect width="1600" height="900" fill="url(#space)"/>'
    body += '<ellipse cx="1150" cy="280" rx="850" ry="680" fill="url(#nebula)"/>'
    for _ in range(150):
        body += f'<circle cx="{rng.randrange(1600)}" cy="{rng.randrange(900)}" r="{rng.choice([1, 1, 1, 2])}" fill="#ceeaff" opacity="{rng.uniform(0.2, 0.8):.2f}"/>'
    if data["id"] == 0:
        body += '<path d="M470 450 740 270 1050 280 1300 390 1140 470 900 550 650 540Z" fill="url(#hull)" stroke="#7893af" stroke-width="3"/>'
        body += (
            '<path d="M610 400 760 300 1010 310 1110 360 870 430Z" fill="#0b142d" stroke="#42d9ff" stroke-width="2"/>'
        )
        body += '<path d="M630 505 900 515 1110 445" fill="none" stroke="#26cfff" stroke-width="6"/>'
        body += '<path d="M490 455 350 485 500 500 M540 490 420 545 560 530" fill="#9945ff" opacity=".7"/>'
    elif data["id"] == 1:
        body += '<circle cx="970" cy="660" r="470" fill="#1a2543" stroke="#52647e" stroke-width="2"/>'
        body += '<path d="M420 610 660 520 730 590 1000 480 1330 590 1400 710 440 720Z" fill="url(#hull)" stroke="#91a0be" stroke-width="3"/>'
        for x in [650, 830, 1020, 1200]:
            body += f'<path d="M{x} 585v-100h100v100" fill="#263752" stroke="#9d7bff" stroke-width="3"/>'
            body += f'<path d="M{x + 15} 505h70v40h-70Z" fill="#a3c6ed" opacity=".7"/>'
    elif data["id"] == 2:
        body += '<ellipse cx="1090" cy="330" rx="280" ry="155" fill="none" stroke="#763599" stroke-width="50" opacity=".45"/>'
        body += '<ellipse cx="1090" cy="330" rx="240" ry="90" fill="#02040c" stroke="#5bf2cb" stroke-width="9"/>'
        body += '<path d="m620 580 280-220 240 120-280 220Z" fill="url(#hull)" stroke="#849bb6" stroke-width="3"/>'
        body += '<ellipse cx="810" cy="520" rx="230" ry="100" fill="none" stroke="#344962" stroke-width="44" transform="rotate(-32 810 520)"/>'
        body += '<ellipse cx="810" cy="520" rx="230" ry="100" fill="none" stroke="#5bf2cb" stroke-width="3" transform="rotate(-32 810 520)"/>'
    else:
        body += '<circle cx="1250" cy="250" r="130" fill="#a95854" opacity=".4"/>'
        body += '<path d="M0 670 260 560 510 630 800 470 1040 570 1340 480 1600 600V900H0Z" fill="#46223b"/>'
        body += '<path d="M430 650 600 560 1230 560 1400 690 1150 740 550 740Z" fill="url(#hull)" stroke="#bc7883" stroke-width="3"/>'
        for x in [600, 800, 1000, 1200]:
            body += f'<path d="M{x} 610v-180l30-25 30 25v180" fill="#3c3449" stroke="#ff9567" stroke-width="3"/>'
            body += f'<path d="M{x + 10} 460h40v55h-40Z" fill="#ff9567" opacity=".5"/>'
    body += f'<path d="M95 740h1410" stroke="{accent}" opacity=".5"/>'
    body += f'<text x="95" y="810" fill="#e9f4ff" font-family="sans-serif" font-size="42" letter-spacing="8">{html.escape(data["map_name"].upper())}</text>'
    body += f'<text x="98" y="853" fill="{accent}" font-family="sans-serif" font-size="16" letter-spacing="4">UGN / COSMIC DECEPTION / {html.escape(data["environment"].upper())}</text>'
    return svg(1600, 900, body, defs)


def pilot_body(direction: int, frame: int, state: str = "walk") -> str:
    phase = math.sin(frame / 8 * math.tau)
    swing = phase * (7 if state == "walk" else 2)
    bob = abs(phase) * 1.5 if state == "walk" else 0
    opacity = ".43" if state == "ghost" else "1"
    body = f'<g opacity="{opacity}" transform="translate(0 {-bob:.2f})">'
    if state != "ghost":
        for side in [-1, 1]:
            body += f'<path d="M{48 + side * 8} 67l{side * 3 + swing * side:.2f} 25h{side * 10}l{-swing * side:.2f} -26Z" fill="url(#suit)" stroke="#0b1428" stroke-width="2.5"/>'
            footx = 48 + side * 13 + swing * side
            body += f'<path d="M{footx - 7:.2f} 87h14v9h-18v-5Z" fill="#1b2942" stroke="#080e1e" stroke-width="2"/>'
    else:
        body += '<path d="M31 65h34l8 28-14-5-11 9-11-9-14 5Z" fill="#a6e8ff"/>'
    body += '<path d="M27 35 37 29h22l10 6-5 39H32Z" fill="url(#suit)" stroke="#0b1428" stroke-width="3"/>'
    body += '<path d="M39 39h18v19H39Z" fill="#293a59"/><path d="m48 40 6 7-6 7-6-7Z" fill="#74ecff"/>'
    for side in [-1, 1]:
        hand = -swing * side
        if state == "interact":
            hand = -12 + frame * 1.5
        body += f'<path d="M{48 + side * 23} 36l{side * 6} 9 {side * 2:.1f} {18 + hand:.2f}h{-side * 10}l{-side * 4} -18Z" fill="url(#suit)" stroke="#0b1428" stroke-width="2.5"/>'
        body += f'<path d="M{48 + side * 29 - 5} {61 + hand:.2f}h10v8h-10Z" fill="#24354e"/>'
    body += '<path d="M31 16 39 8h18l8 8-2 17-9 7H42l-9-7Z" fill="url(#suit)" stroke="#0b1428" stroke-width="3"/>'
    if direction == 3:
        body += '<path d="M39 15h18v17H39Z" fill="#8195ad"/><path d="M43 19h10v3H43Z" fill="#79edff"/>'
        body += '<path d="M36 45h24v21H36Z" fill="#526784" stroke="#17263e" stroke-width="2"/><path d="M41 49h14v11H41Z" fill="#7edbff"/>'
    else:
        shift = -4 if direction == 1 else (4 if direction == 2 else 0)
        body += f'<path d="M{36 + shift} 18h24v10l-8 5h-8l-8-5Z" fill="url(#visor)" stroke="#05101f" stroke-width="2"/>'
        body += f'<path d="M{39 + shift} 20h17" stroke="#dcfcff" stroke-width="2" opacity=".7"/>'
    body += "</g>"
    if state == "eliminate":
        body = f'<g transform="rotate({frame * 11} 48 74) translate(0 {frame * 2})">{body}</g>'
    return body


def characters() -> None:
    defs = (
        '<linearGradient id="suit" x2="1" y2="1"><stop stop-color="#e5edf8"/>'
        '<stop offset=".5" stop-color="#a0b2cc"/><stop offset="1" stop-color="#59728e"/></linearGradient>'
        '<linearGradient id="visor" x2=".3" y2="1"><stop stop-color="#a4fbff"/>'
        '<stop offset=".5" stop-color="#29bde5"/><stop offset="1" stop-color="#286288"/></linearGradient>'
    )
    body = ""
    rows = ["down", "left", "right", "up", "interact", "eliminate", "ghost", "idle"]
    for row, name in enumerate(rows):
        for frame in range(8):
            state = "walk" if row < 4 else name
            body += f'<g transform="translate({frame * 96} {row * 112})">{pilot_body(row if row < 4 else 0, frame, state)}</g>'
    emit("assets/characters/pilot-atlas.svg", svg(768, 896, body, defs))
    emit(
        "assets/characters/pilot-portrait.svg",
        svg(384, 448, '<g transform="scale(4)">' + pilot_body(0, 0, "idle") + "</g>", defs),
    )
    document(
        "assets/characters/atlas.json",
        {
            "schema_version": 1,
            "texture": "assets/characters/pilot-atlas.svg",
            "frame_width": 96,
            "frame_height": 112,
            "columns": 8,
            "rows": 8,
            "origin": [48, 93],
            "animations": {
                name: {"row": i, "frames": 8, "fps": 10 if i < 4 else 8, "loop": name != "eliminate"}
                for i, name in enumerate(rows)
            },
            "design": "Original angular-helmet humanoid field pilot with two separate arms and legs; grayscale suit supports tinting.",
        },
    )
    for name, shape in {
        "survey-crown": '<path d="m17 37 5-16 13 9 13-18 13 18 13-9 5 16Z" fill="#8952ff" stroke="#c9c5ff" stroke-width="2"/>',
        "relay-antenna": '<path d="M48 42V16" stroke="#d4edff" stroke-width="5"/><circle cx="48" cy="13" r="6" fill="#5bf2cb"/>',
        "engineer-pack": '<path d="M30 18h36v59H30Z" fill="#294668" stroke="#8acdf0" stroke-width="3"/><path d="M37 28h22v18H37Z" fill="#26cfff"/><path d="M37 56h22" stroke="#ff9567" stroke-width="5"/>',
    }.items():
        emit(f"assets/characters/{name}.svg", svg(96, 112, shape))


def icons() -> None:
    shapes = {
        "task": '<path d="M19 16h26v34H19Z M25 24h14 M25 32h14 M25 40h8"/>',
        "report": '<path d="M32 9 58 53H6Z M32 23v14 M32 44v2"/>',
        "meeting": '<path d="M11 43h42v9H11Z M17 43a15 15 0 0 1 30 0 M32 14v7 M12 20l6 6 M52 20l-6 6"/>',
        "eliminate": '<path d="m15 12 35 35-7 7L8 19Z M10 46l7 7 M37 10l17 17 M43 12 12 43"/>',
        "sabotage": '<path d="M37 7 15 35h15l-3 22 22-30H34Z"/>',
        "vent": '<path d="M10 16h44v34H10Z M17 23h30 M17 30h30 M17 37h30 M17 44h30"/>',
        "map": '<path d="m6 15 17-6 18 6 17-6v40l-17 6-18-6-17 6Z M23 9v40 M41 15v40"/>',
        "settings": '<path d="M12 17h40 M12 32h40 M12 47h40 M22 11v12 M42 26v12 M29 41v12"/>',
        "friends": '<circle cx="24" cy="23" r="9"/><path d="M8 52v-5a16 16 0 0 1 32 0v5 M43 15a9 9 0 0 1 0 18 M47 39a13 13 0 0 1 9 13"/>',
        "profile": '<circle cx="32" cy="21" r="11"/><path d="M12 55v-6a20 20 0 0 1 40 0v6Z"/>',
        "volume": '<path d="M9 25h11l13-12v38L20 39H9Z M42 23a15 15 0 0 1 0 18 M48 13a28 28 0 0 1 0 38"/>',
        "back": '<path d="M39 12 18 32l21 20 M19 32h36"/>',
        "check": '<path d="m11 33 14 14 29-30"/>',
        "lock": '<rect x="13" y="29" width="38" height="27" rx="4"/><path d="M21 29V18a11 11 0 0 1 22 0v11 M32 39v8"/>',
        "network": '<path d="M7 23a37 37 0 0 1 50 0 M15 33a25 25 0 0 1 34 0 M24 43a12 12 0 0 1 16 0"/><circle cx="32" cy="52" r="2"/>',
    }
    for name, shape in shapes.items():
        emit(
            f"assets/icons/{name}.svg",
            svg(
                64,
                64,
                f'<g fill="none" stroke="#c9f6ff" stroke-width="3.5" stroke-linecap="round" stroke-linejoin="round">{shape}</g>',
            ),
        )


def backgrounds() -> None:
    rng = random.Random(46192)
    defs = (
        '<linearGradient id="deep" x2="1" y2="1"><stop stop-color="#050816"/>'
        '<stop offset=".45" stop-color="#15103c"/><stop offset="1" stop-color="#331568"/></linearGradient>'
        '<radialGradient id="cloud"><stop stop-color="#9945ff" stop-opacity=".34"/>'
        '<stop offset="1" stop-color="#26cfff" stop-opacity="0"/></radialGradient>'
    )
    body = '<rect width="1600" height="900" fill="url(#deep)"/><ellipse cx="1200" cy="150" rx="950" ry="650" fill="url(#cloud)"/>'
    for _ in range(190):
        body += f'<circle cx="{rng.randrange(1600)}" cy="{rng.randrange(900)}" r="{rng.choice([1, 1, 2])}" fill="#c0dfff" opacity="{rng.uniform(0.15, 0.7):.2f}"/>'
    body += '<path d="M830 0 1600 640 M1100 0 1600 420" stroke="#26cfff" opacity=".04" stroke-width="80"/>'
    emit("assets/backgrounds/cosmic-menu.svg", svg(1600, 900, body, defs))
    emit(
        "assets/icons/cosmic-deception.svg",
        svg(
            256,
            256,
            '<path d="M128 13 227 70v116l-99 57-99-57V70Z" fill="#15103c" stroke="#9a72ff" stroke-width="8"/>'
            '<path d="m128 48 63 37v75l-63 37-63-37V85Z" fill="#1f1c4c" stroke="#26cfff" stroke-width="3"/>'
            '<path d="M94 88h68l14 15v35l-48 32-48-32v-35Z" fill="#98c5e7" stroke="#090f25" stroke-width="6"/>'
            '<path d="M97 108h62v23l-31 18-31-18Z" fill="#26cfff"/><path d="M112 113h32" stroke="#e5fcff" stroke-width="4"/>',
        ),
    )


def pcm(name: str, duration: float, sample, stereo: bool = False) -> None:
    result = bytearray()
    length = int(RATE * duration)
    for i in range(length):
        value = sample(i / RATE, i)
        if not isinstance(value, tuple):
            value = (value, value) if stereo else (value,)
        for channel in value:
            result += struct.pack("<h", round(max(-0.94, min(0.94, channel)) * 32767))
    output = BytesIO()
    with wave.open(output, "wb") as writer:
        writer.setnchannels(2 if stereo else 1)
        writer.setsampwidth(2)
        writer.setframerate(RATE)
        writer.writeframes(result)
    emit(f"assets/audio/{name}.wav", output.getvalue())


def audio() -> None:
    for name, root_note in [("menu-loop", 50), ("game-loop", 38)]:
        duration = 16.0
        notes = [[0, 3, 7, 10], [5, 8, 12, 15], [3, 7, 10, 14], [-2, 2, 5, 9]]

        def music(t: float, _: int, base=root_note) -> tuple[float, float]:
            bar = int(t // 4) % 4
            local = t % 4
            pad_env = min(1, local / 0.5, (4 - local) / 0.5)
            pad = 0.0
            for n in notes[bar][:3]:
                freq = 440 * 2 ** ((base + n - 69) / 12)
                pad += (math.sin(math.tau * freq * t) + 0.15 * math.sin(math.tau * freq * 2 * t)) * 0.037 * pad_env
            step = int(t / 0.25)
            pulse_t = t % 0.25
            pitch = base + 24 + notes[bar][[0, 2, 1, 3, 2, 1, 3, 1][step % 8]]
            freq = 440 * 2 ** ((pitch - 69) / 12)
            pulse = math.sin(math.tau * freq * pulse_t) + 0.2 * math.sin(math.tau * freq * 3 * pulse_t)
            pulse *= math.exp(-pulse_t * 16) * min(1, pulse_t * 400) * 0.055
            master = min(1, t / 0.08, (duration - t) / 0.08)
            return (
                (pad + pulse * (0.8 if step % 2 else 1)) * master,
                (pad + pulse * (1 if step % 2 else 0.8)) * master,
            )

        pcm(name, duration, music, True)
    effects = {
        "click": 0.09,
        "task-success": 0.7,
        "alarm": 1.2,
        "report": 0.8,
        "eliminate": 0.45,
        "vote": 0.28,
        "victory": 1.8,
        "defeat": 1.5,
        "footstep": 0.13,
        "door": 0.4,
        "error": 0.3,
    }
    for name, duration in effects.items():
        rng = random.Random(420 + len(name))

        def effect(t: float, _: int, kind=name, seconds=duration) -> float:
            fade = min(1, t * 700, (seconds - t) * 50)
            if kind == "click":
                return math.sin(math.tau * 1100 * t) * math.exp(-t * 65) * 0.2 * fade
            if kind in {"task-success", "victory", "defeat"}:
                tones = [523.25, 659.25, 783.99] if kind != "defeat" else [392, 349.23, 293.66]
                note = min(2, int(t / (seconds / 3)))
                nt = t % (seconds / 3)
                return (
                    sum(math.sin(math.tau * f * nt) / (j + 1) for j, f in enumerate([tones[note], tones[note] * 2]))
                    * math.exp(-nt * 4)
                    * 0.18
                    * fade
                )
            if kind in {"alarm", "report"}:
                freq = 600 + 150 * math.sin(math.tau * 2.5 * t)
                return math.sin(math.tau * freq * t) * (0.12 + 0.06 * math.sin(math.tau * 5 * t)) * fade
            if kind == "footstep":
                return (rng.uniform(-1, 1) * 0.5 + math.sin(math.tau * 110 * t) * 0.5) * math.exp(-t * 36) * 0.12 * fade
            if kind == "eliminate":
                return (
                    (rng.uniform(-1, 1) * 0.4 + math.sin(math.tau * (180 - t * 140) * t) * 0.6)
                    * math.exp(-t * 11)
                    * 0.2
                    * fade
                )
            if kind == "door":
                return (
                    (rng.uniform(-1, 1) * 0.4 + math.sin(math.tau * 80 * t) * 0.6)
                    * math.sin(t / seconds * math.pi)
                    * 0.13
                    * fade
                )
            freq = 880 if kind == "vote" else 220
            return math.sin(math.tau * freq * t) * math.exp(-t * 14) * 0.18 * fade

        pcm(name, duration, effect)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Compare every generated byte without changing files.")
    args = parser.parse_args()
    maps = make_maps()
    characters()
    icons()
    backgrounds()
    audio()
    document(
        "content/tasks.json",
        {
            "schema_version": 1,
            "tasks": [
                {
                    "id": i,
                    "name": task[0],
                    "interaction": task[1],
                    "instruction": task[2],
                    "minimum_seconds": 1.5 + (i % 4) * 0.5,
                    "steps": 3 + i % 3,
                }
                for i, task in enumerate(TASKS)
            ],
        },
    )
    document(
        "content/maps.json",
        {
            "schema_version": 1,
            "maps": [
                {
                    "id": m["id"],
                    "name": m["map_name"],
                    "scene": f"maps/{m['slug']}.oscn",
                    "geometry": f"maps/{m['slug']}.json",
                    "loading_art": f"assets/backgrounds/{m['slug']}.svg",
                }
                for m in maps
            ],
        },
    )
    logo = ENGINE / "branding/ugn-engine-approved.png"
    if logo.is_file():
        emit("assets/branding/ugn-engine-approved.png", logo.read_bytes())
    else:
        existing = ROOT / "assets/branding/ugn-engine-approved.png"
        if not existing.is_file():
            raise SystemExit(
                "Approved UGN branding is missing; run inside UGN Engine or retain packaged assets/branding."
            )
        emit("assets/branding/ugn-engine-approved.png", existing.read_bytes())
    licenses = """# Cosmic Deception asset provenance

All maps, vector art, pilot animations, UI icons, illustrations and synthesized
PCM music/effects are original procedural works generated by
`tools/generate_content.py`. No stock art, external game assets, sampled music,
or generative service output is included. Asset source code and generated
original assets are offered under the repository MIT license by Universal
Gaming Network (2026). See the complete project LICENSE.md and upstream notices.

`assets/branding/ugn-engine-approved.png` is the unchanged approved UGN artwork
from the engine repository, SHA-256
`7cb0540edccd39e5dc316237d4ad0e2991249c83100b78d0dba4f798b298a43d`.
UGN branding remains the property of its owner; its inclusion does not grant
third parties trademark rights. The generator neither crops nor recolors it.

The humanoid field-pilot design has an angular helmet, separate two arms and
two legs, chest equipment and optional antenna/backpack. It is an independent
design and contains no extracted third-party artwork. Walking and action
frames are aligned on a 96 x 112 grid; atlas metadata records animation rows.

Audio uses additive sine synthesis, original note sequences, seeded noise and
short amplitude envelopes. Both 16-second stereo music loops fade at the join;
effects are 16-bit mono PCM at 22,050 Hz. No audio codecs or sample libraries
are required to regenerate them. Sources retain full editing control.

The SHA-256 manifest is `assets/manifest.json`. Run
`python tools/generate_content.py --check` to verify reproducibility.
"""
    emit("ASSET_LICENSES.md", licenses)
    manifest = []
    for path, data in sorted(OUTPUTS.items()):
        if not path.startswith("assets/"):
            continue
        branding = "/branding/" in path
        manifest.append({
            "path": path,
            "bytes": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
            "license": "UGN approved branding; trademark reserved" if branding else "MIT",
            "method": "unchanged approved engine artwork"
            if branding
            else "deterministic original procedural generation",
        })
    document(
        "assets/manifest.json",
        {
            "schema_version": 1,
            "generator": "tools/generate_content.py",
            "assets": manifest,
            "audio_sample_rate": RATE,
            "source_of_truth": "native .oscn scene metadata",
        },
    )
    differences = []
    for path, data in sorted(OUTPUTS.items()):
        dest = ROOT / path
        if args.check:
            if not dest.is_file() or dest.read_bytes() != data:
                differences.append(path)
        else:
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
    if differences:
        raise SystemExit("Generated content differs: " + ", ".join(differences))
    print(
        f"{'Verified' if args.check else 'Generated'} {len(OUTPUTS)} original content files, four native maps and twenty task definitions."
    )


if __name__ == "__main__":
    main()
