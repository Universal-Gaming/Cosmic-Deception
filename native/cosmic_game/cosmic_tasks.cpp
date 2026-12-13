#include "cosmic_tasks.h"

#include "core/input/input_event.h"
#include "core/object/callable_mp.h"
#include "core/object/class_registry.h"
#include "scene/resources/font.h"
#include "scene/resources/style_box_flat.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr float PI = 3.14159265359f;
constexpr float TAU = PI * 2;
const Color cyan(.15, .84, 1), violet(.64, .4, 1), mint(.35, .95, .79), gold(1, .76, .36), danger(.98, .36, .48);
const Rect2 confirm(680, 425, 165, 48);
const char *instructions[] = {
	"Drag the power bus to the numbered destination socket.",
	"Drag the active spectral channel onto its marked reference band.",
	"Allocate reactor output with + / -; keep both outputs balanced.",
	"Watch the sample pulses, then repeat the measured sequence.",
	"Drag the requested memory block into the reconstruction slot.",
	"Drag the cargo capsule into its matching numbered storage bay.",
	"Turn the coolant valve clockwise through the requested quarter turns.",
	"Remove every red contaminant. Leave the clean filter cells intact.",
	"Drag the compass needle onto the requested navigation bearing.",
	"Drag the crosshair to the relay beacon, then lock the signal.",
	"Scrub along the clogged fan channel to clear every dust particle.",
	"Set the three breaker switches to match the diagnostic reference.",
	"Decode the displayed cipher with the legend, then enter its digit.",
	"Hold CHARGE, release at the target, then verify the battery level.",
	"Hold directional thrusters to move the sphere onto the target vector.",
	"Tune the wave frequency, then hold LOCK to stabilize resonance.",
	"Pump the exact fuel quantity using 7 L / 3 L pumps and the 2 L drain.",
	"Drag the watering nozzle over the marked plant; hold until irrigated.",
	"Select the numbered pressure seal, then drag its locking bar closed.",
	"Connect both meter probes to the failed module, then reset it.",
};
float wrap(float value) {
	while (value > PI) {
		value -= TAU;
	}
	while (value < -PI) {
		value += TAU;
	}
	return value;
}
Vector2 radial(float angle, float radius) {
	return Vector2(std::cos(angle), std::sin(angle)) * radius;
}
int bits(uint32_t value) {
	int count = 0;
	while (value) {
		count += value & 1;
		value >>= 1;
	}
	return count;
}
float segment_distance(Vector2 p, Vector2 a, Vector2 b) {
	Vector2 delta = b - a;
	float t = delta.length_squared() > .001f ? std::clamp(float((p - a).dot(delta) / delta.length_squared()), 0.f, 1.f) : 0;
	return p.distance_to(a + delta * t);
}
} //namespace

CosmicTasks::CosmicTasks() {
	set_mouse_filter(MOUSE_FILTER_STOP);
	set_focus_mode(FOCUS_ALL);
	set_frame_enabled(true);
	set_custom_minimum_size(Vector2(920, 615));
}

void CosmicTasks::register_members() {
	ClassRegistry::bind_method(D_METHOD("set_puzzle", "puzzle", "title", "reduced_motion"), &CosmicTasks::set_puzzle);
	ClassRegistry::bind_method(D_METHOD("run_input_checks"), &CosmicTasks::run_input_checks);
	ADD_SIGNAL(MethodInfo("step", PropertyInfo(Variant::INT, "value")));
	ADD_SIGNAL(MethodInfo("close_requested"));
}

int CosmicTasks::expected() const {
	return index >= 0 && index < sequence.size() ? std::clamp(int(sequence[index]), 0, 5) : 0;
}

void CosmicTasks::set_puzzle(Dictionary p_puzzle, String p_title, bool p_reduced_motion) {
	int next_station = p_puzzle.get("station", -1), next_kind = std::clamp(int(p_puzzle.get("kind", 0)), 0, 19);
	Array next_sequence = p_puzzle.get("sequence", Array());
	int next_index = std::clamp(int(p_puzzle.get("index", 0)), 0, next_sequence.size());
	bool new_task = next_station != station || next_kind != kind || next_sequence != sequence;
	bool new_stage = new_task || next_index != index;
	bool replay = !new_task && next_index < index;
	puzzle = p_puzzle;
	title = p_title;
	reduced_motion = p_reduced_motion;
	station = next_station;
	kind = next_kind;
	index = next_index;
	sequence = next_sequence;
	if (new_stage) {
		reset_stage(new_task || replay);
	}
	queue_redraw();
}

void CosmicTasks::reset_stage(bool p_new_task) {
	pending = dragging = false;
	pending_clock = stage_clock = held = turned = 0;
	drag_value = selected = red_probe = blue_probe = -1;
	cleaned = 0;
	fuel = 0;
	scalar = .15f;
	if (kind == 13) {
		scalar = 0;
	}
	switches = (expected() ^ 7) & 7;
	angle = expected() * TAU / 6 - PI / 2 + PI;
	previous_angle = angle;
	crosshair = Vector2(215, 390);
	orb = Vector2(390, 310);
	thrust = Vector2();
	for (int i = 0; i < 3; i++) {
		sliders[i] = .15f + .3f * i;
	}
	feedback = "";
	feedback_clock = 0;
	if (p_new_task) {
		clock = 0;
	}
}

void CosmicTasks::notice(const String &p_text) {
	feedback = p_text;
	feedback_clock = 3;
	queue_redraw();
}

void CosmicTasks::submit(int p_value) {
	if (pending || stage_clock < .18f || index >= sequence.size()) {
		return;
	}
	if (p_value != expected()) {
		notice("Reference mismatch. Recheck the highlighted target.");
		return;
	}
	pending = true;
	pending_clock = 0;
	feedback = "Checking with mission control...";
	feedback_clock = 2;
	emit_signal(SNAME("step"), p_value);
	queue_redraw();
}

void CosmicTasks::text(Vector2 p_at, const String &p_text, int p_size, Color p_color) {
	Ref<Font> font = get_theme_default_font();
	if (font.is_valid()) {
		draw_string(font, p_at, p_text, HORIZONTAL_ALIGNMENT_LEFT, -1, p_size, p_color);
	}
}

void CosmicTasks::box(Rect2 p_rect, Color p_color, Color p_border, int p_radius) {
	Ref<StyleBoxFlat> style;
	style.instantiate();
	style->set_bg_color(p_color);
	style->set_border_color(p_border);
	style->set_border_width_all(1);
	style->set_corner_radius_all(p_radius);
	draw_style_box(style, p_rect);
}

void CosmicTasks::button(Rect2 p_rect, const String &p_text, bool p_active) {
	box(p_rect, p_active ? Color(.14, .18, .34) : Color(.055, .08, .16), p_active ? cyan : Color(.25, .32, .5));
	Ref<Font> font = get_theme_default_font();
	if (font.is_valid()) {
		draw_string(font, p_rect.position + Vector2(0, p_rect.size.y * .63f), p_text, HORIZONTAL_ALIGNMENT_CENTER, p_rect.size.x, 18, p_active ? cyan : Color(.87, .92, 1));
	}
}

Vector2 CosmicTasks::satellite_target() const {
	return Vector2(260 + (expected() % 3) * 170, 220 + (expected() / 3) * 150);
}
Vector2 CosmicTasks::gravity_target() const {
	return Vector2(390, 310) + radial(expected() * TAU / 6 - PI / 2, 100);
}
Vector2 CosmicTasks::module_center(int p_value) const {
	return Vector2(255 + (p_value % 3) * 190, 220 + (p_value / 3) * 130);
}

void CosmicTasks::draw_console() {
	box(Rect2(Vector2(), Vector2(920, 615)), Color(.025, .04, .105, .985), Color(.25, .42, .67), 18);
	draw_line(Vector2(28, 74), Vector2(890, 74), Color(.22, .33, .52), 1);
	text(Vector2(32, 43), title.to_upper(), 23, cyan);
	button(Rect2(842, 18, 49, 36), "X");
	text(Vector2(34, 105), instructions[kind], 18);
	text(Vector2(34, 133), "CALIBRATION " + itos(std::min(index + 1, sequence.size())) + " / " + itos(sequence.size()), 15, Color(.55, .64, .8));
	for (int i = 0; i < sequence.size(); i++) {
		box(Rect2(650 + i * 29, 117, 20, 6), i < index ? mint : Color(.16, .23, .36), Color(), 3);
	}
	draw_mechanic();
	draw_line(Vector2(32, 510), Vector2(888, 510), Color(.19, .29, .45), 1);
	text(Vector2(36, 548), feedback.is_empty() ? "Follow the console reference. Each stage is confirmed by the server." : feedback, 17, pending ? gold : mint);
	text(Vector2(36, 583), "Accessible input: keys 1-6 enter the reference channel. Esc closes the console.", 15, Color(.56, .65, .81));
}

void CosmicTasks::draw_mechanic() {
	int target = expected();
	float target_ratio = float(target + 1) / 7;
	Vector2 center(450, 310);
	if (kind == 0) {
		text(Vector2(100, 184), "SOURCE BUS", 16, violet);
		text(Vector2(620, 167), "DESTINATION", 16, gold);
		draw_circle(Vector2(160, 310), 35, Color(.18, .12, .35));
		draw_circle(Vector2(160, 310), 35, violet, false, 3);
		text(Vector2(134, 317), "PWR", 18);
		for (int i = 0; i < 6; i++) {
			Vector2 socket(735, 190 + i * 49);
			draw_circle(socket, 17, i == target ? Color(.12, .3, .34) : Color(.07, .1, .18));
			draw_circle(socket, 17, i == target ? cyan : Color(.3, .38, .5), false, 2);
			text(socket + Vector2(30, 6), itos(i + 1), 18);
		}
		text(Vector2(280, 270), "ROUTE TO SOCKET " + itos(target + 1), 23, cyan);
		if (dragging) {
			draw_line(Vector2(160, 310), pointer, cyan, 5, true);
		}
	} else if (kind == 1) {
		const char *names[] = { "VIOLET", "CYAN", "ULTRAVIOLET" };
		for (int channel = 0; channel < 3; channel++) {
			float y = 215 + channel * 95;
			bool active = channel == index % 3;
			text(Vector2(80, y + 6), names[channel], 16, active ? cyan : Color(.4, .5, .65));
			draw_line(Vector2(240, y), Vector2(760, y), Color(.22, .28, .4), 8);
			if (active) {
				draw_rect(Rect2(240 + target_ratio * 520 - 15, y - 22, 30, 44), Color(.2, .65, .7, .3));
			}
			draw_circle(Vector2(240 + sliders[channel] * 520, y), 15, active ? cyan : violet);
		}
		text(Vector2(260, 475), "ACTIVE CHANNEL " + itos(index % 3 + 1) + "  /  REFERENCE " + itos(target + 1), 18, gold);
	} else if (kind == 2) {
		float reference = target == 0 ? .25f : .75f;
		for (int output = 0; output < 2; output++) {
			float x = 245 + output * 260;
			float value = output == 0 ? scalar : 1 - scalar;
			box(Rect2(x, 215, 100, 210), Color(.04, .07, .12));
			draw_rect(Rect2(x + 10, 415 - value * 190, 80, value * 190), output == 0 ? cyan : violet);
			text(Vector2(x + 3, 196), output == 0 ? "OUTPUT A" : "OUTPUT B", 17);
			text(Vector2(x + 18, 455), itos(int(value * 100 + .5f)) + "%", 21);
		}
		text(Vector2(305, 174), "REFERENCE A " + itos(int(reference * 100)) + "% / B " + itos(int((1 - reference) * 100)) + "%", 18, gold);
		button(Rect2(90, 270, 90, 60), "- 5%");
		button(Rect2(740, 270, 90, 60), "+ 5%");
		button(confirm, "STABILIZE");
	} else if (kind == 3) {
		float duration = sequence.size() * .65f + .6f;
		bool preview = clock < duration;
		int active = preview ? int(clock / .65f) : -1;
		for (int i = 0; i < 6; i++) {
			Rect2 pad(190 + (i % 3) * 185, 205 + (i / 3) * 130, 150, 90);
			bool lit = active >= 0 && active < sequence.size() && int(sequence[active]) == i && std::fmod(clock, .65f) < .45f;
			button(pad, itos(i + 1), lit);
			if (lit) {
				draw_rect(pad.grow(4), Color(.1, .8, .9, .18));
			}
		}
		text(Vector2(225, 475), preview ? "OBSERVE THE PULSES" : "REPEAT THE SAMPLE FROM MEMORY", 21, preview ? gold : mint);
	} else if (kind == 4) {
		for (int slot = 0; slot < 6; slot++) {
			int value = (slot * 5 + 2) % 6;
			Rect2 block(78 + slot * 130, 215, 112, 70);
			if (dragging && drag_value == value) {
				block.position = pointer - Vector2(56, 35);
			}
			button(block, "0x0" + itos(value + 1), value == target);
		}
		box(Rect2(335, 365, 250, 90), Color(.07, .12, .22), cyan);
		text(Vector2(355, 400), "RECONSTRUCT 0x0" + itos(target + 1), 20, cyan);
		text(Vector2(390, 431), "DROP BLOCK HERE", 15);
	} else if (kind == 5) {
		for (int i = 0; i < 6; i++) {
			button(Rect2(63 + i * 135, 390, 120, 78), "BAY " + itos(i + 1), i == target);
		}
		Vector2 position = dragging ? pointer : Vector2(450, 270);
		box(Rect2(position - Vector2(53, 45), Vector2(106, 90)), Color(.22, .15, .3), gold);
		text(position + Vector2(-29, 8), "C-0" + itos(target + 1), 21, gold);
	} else if (kind == 6 || kind == 8) {
		draw_circle(center, 118, Color(.055, .09, .16));
		draw_circle(center, 118, cyan, false, 3);
		for (int i = 0; i < 6; i++) {
			Vector2 point = center + radial(i * TAU / 6 - PI / 2, 143);
			text(point + Vector2(-12, 6), kind == 8 ? itos(i * 60) : itos(i + 1), 18, i == target ? gold : Color(.57, .68, .81));
		}
		if (kind == 8) {
			draw_line(center, center + radial(target * TAU / 6 - PI / 2, 108), Color(1, .7, .2, .45), 12);
			text(Vector2(340, 490), "TARGET " + itos(target * 60) + " DEGREES", 20, gold);
		} else {
			text(Vector2(140, 190), "CLOCKWISE QUARTER TURNS: " + itos(target + 1), 21, gold);
			text(Vector2(325, 490), "TURNED " + String::num(turned / (PI / 2), 1) + " / " + itos(target + 1), 19, cyan);
		}
		draw_line(center, center + radial(angle, 96), cyan, 7, true);
		draw_circle(center, 15, violet);
	} else if (kind == 7) {
		for (int i = 0; i < 16; i++) {
			bool dirty = false;
			for (int j = 0; j < 3; j++) {
				dirty = dirty || i == (target * 3 + index * 5 + j * 7) % 16;
			}
			Rect2 cell(255 + (i % 4) * 90, 170 + (i / 4) * 76, 74, 62);
			bool removed = cleaned & (1u << i);
			box(cell, removed ? Color(.07, .22, .2) : dirty ? Color(.34, .1, .18)
															: Color(.07, .14, .21),
					dirty && !removed ? danger : Color(.2, .35, .45));
			text(cell.position + Vector2(19, 39), removed ? "OK" : dirty ? "X"
																		 : "O2",
					20, dirty && !removed ? danger : mint);
		}
		text(Vector2(300, 495), "CONTAMINANTS REMOVED " + itos(bits(cleaned)) + " / 3", 19, cyan);
	} else if (kind == 9) {
		for (int x = 180; x <= 650; x += 47) {
			draw_line(Vector2(x, 175), Vector2(x, 450), Color(.12, .2, .3), 1);
		}
		for (int y = 175; y <= 450; y += 46) {
			draw_line(Vector2(180, y), Vector2(650, y), Color(.12, .2, .3), 1);
		}
		Vector2 destination = satellite_target();
		draw_circle(destination, 22, Color(.1, .4, .4, .35));
		draw_circle(destination, 12, gold, false, 2);
		text(destination + Vector2(18, -17), "RELAY " + itos(target + 1), 16, gold);
		draw_line(crosshair - Vector2(25, 0), crosshair + Vector2(25, 0), cyan, 2);
		draw_line(crosshair - Vector2(0, 25), crosshair + Vector2(0, 25), cyan, 2);
		draw_circle(crosshair, 17, cyan, false, 2);
		button(confirm, "LOCK SIGNAL");
	} else if (kind == 10) {
		for (int channel = 0; channel < 6; channel++) {
			float y = 185 + channel * 48;
			draw_line(Vector2(170, y), Vector2(760, y), Color(.15, .23, .32), 25);
			text(Vector2(103, y + 6), itos(channel + 1), 19, channel == target ? gold : Color(.45, .55, .68));
			if (channel == target) {
				for (int i = 0; i < 24; i++) {
					if (!(cleaned & (1u << i))) {
						draw_circle(Vector2(185 + i * 24, y + (i % 3 - 1) * 4), 8, gold);
					}
				}
			}
		}
		text(Vector2(265, 492), "SCRUB CHANNEL " + itos(target + 1) + " / CLEARED " + itos(bits(cleaned)) + "/24", 19, cyan);
	} else if (kind == 11) {
		for (int i = 0; i < 3; i++) {
			bool wanted = (target >> i) & 1, active = (switches >> i) & 1;
			text(Vector2(222 + i * 195, 200), wanted ? "REF: ON" : "REF: OFF", 19, gold);
			Rect2 slot(235 + i * 195, 235, 85, 160);
			box(slot, Color(.055, .085, .15));
			box(Rect2(slot.position + Vector2(8, active ? 8 : 90), Vector2(69, 62)), active ? Color(.1, .4, .4) : Color(.2, .17, .3), active ? cyan : violet);
			text(Vector2(245 + i * 195, 430), active ? "ON" : "OFF", 19, active ? cyan : violet);
		}
		button(confirm, "REBOOT");
	} else if (kind == 12) {
		int cipher = (target + 3 + index) % 6;
		text(Vector2(265, 205), "RECEIVED CIPHER: " + String::chr('A' + cipher), 27, gold);
		for (int i = 0; i < 6; i++) {
			text(Vector2(90 + i * 135, 274), String::chr('A' + (i + 3 + index) % 6) + " = " + itos(i + 1), 20, violet);
			button(Rect2(90 + i * 135, 325, 112, 87), itos(i + 1));
		}
		text(Vector2(280, 465), "TRANSLATE, THEN ENTER THE DIGIT", 19, cyan);
	} else if (kind == 13) {
		box(Rect2(150, 190, 250, 265), Color(.045, .075, .13));
		draw_rect(Rect2(167, 438 - scalar * 230, 216, scalar * 230), scalar > target_ratio + .04f ? danger : mint);
		draw_line(Vector2(140, 438 - target_ratio * 230), Vector2(410, 438 - target_ratio * 230), gold, 3);
		text(Vector2(165, 480), "TARGET " + itos(int(target_ratio * 100)) + "%", 20, gold);
		button(Rect2(570, 225, 220, 65), "HOLD CHARGE", dragging && drag_value == 1);
		button(Rect2(570, 320, 220, 50), "DRAIN / RETRY");
		button(confirm, "VERIFY");
	} else if (kind == 14) {
		box(Rect2(150, 165, 480, 290), Color(.035, .075, .15));
		Vector2 destination = gravity_target();
		draw_line(Vector2(390, 310), destination, Color(.65, .4, 1, .6), 3);
		draw_circle(destination, 22, gold, false, 3);
		draw_circle(orb, 18, cyan);
		draw_circle(orb, 27, Color(.1, .7, 1, .15));
		button(Rect2(725, 205, 55, 55), "UP");
		button(Rect2(725, 325, 55, 55), "DN");
		button(Rect2(665, 265, 55, 55), "LT");
		button(Rect2(785, 265, 55, 55), "RT");
		button(confirm, "STABILIZE");
	} else if (kind == 15) {
		for (int wave = 0; wave < 2; wave++) {
			Vector<Vector2> points;
			float frequency = wave == 0 ? target + 1.f : 1.f + scalar * 5;
			for (int x = 0; x <= 600; x += 5) {
				float y = std::sin(float(x) / 600 * TAU * frequency + (reduced_motion ? 0 : clock * .7f)) * 54;
				points.push_back(Vector2(155 + x, 275 + y));
			}
			draw_polyline(points, wave == 0 ? Color(.2, .9, 1, .6) : violet, wave == 0 ? 5 : 2, true);
		}
		draw_line(Vector2(170, 390), Vector2(730, 390), Color(.25, .32, .45), 8);
		draw_circle(Vector2(170 + scalar * 560, 390), 16, violet);
		text(Vector2(175, 445), "REFERENCE " + itos(target + 1) + " Hz / TUNED " + String::num(1 + scalar * 5, 2) + " Hz", 20, cyan);
		button(confirm, "HOLD LOCK", dragging && drag_value == 2);
		if (held > 0) {
			draw_rect(Rect2(680, 480, held * 165, 5), mint);
		}
	} else if (kind == 16) {
		box(Rect2(140, 200, 250, 240), Color(.045, .08, .14));
		draw_rect(Rect2(155, 425 - std::min(fuel / 70.f, 1.f) * 210, 220, std::min(fuel / 70.f, 1.f) * 210), gold);
		text(Vector2(180, 290), itos(fuel) + " L", 44, cyan);
		text(Vector2(165, 480), "ORDER: " + itos((target + 1) * 10) + " L", 23, gold);
		button(Rect2(485, 205, 150, 65), "+ 7 L");
		button(Rect2(670, 205, 150, 65), "+ 3 L");
		button(Rect2(485, 310, 150, 55), "DRAIN 2 L");
		button(confirm, "TRANSFER");
	} else if (kind == 17) {
		for (int i = 0; i < 6; i++) {
			Vector2 plant(230 + (i % 3) * 205, 240 + (i / 3) * 155);
			box(Rect2(plant - Vector2(65, 15), Vector2(130, 65)), Color(.13, .1, .16), i == target ? gold : Color(.25, .31, .4));
			draw_line(plant, plant - Vector2(0, 55), mint, 6);
			draw_circle(plant - Vector2(17, 45), 18, i == target ? mint : Color(.2, .4, .35));
			draw_circle(plant + Vector2(17, -63), 18, i == target ? mint : Color(.2, .4, .35));
			text(plant + Vector2(-15, 29), itos(i + 1), 20);
			if (i == target) {
				draw_rect(Rect2(plant + Vector2(-60, 61), Vector2(120 * held, 6)), cyan);
			}
		}
		Vector2 nozzle = dragging ? pointer : Vector2(820, 174);
		draw_circle(nozzle, 20, cyan);
		draw_line(nozzle - Vector2(15, 2), nozzle + Vector2(23, 15), cyan, 8);
		text(Vector2(680, 175), "NOZZLE", 15, cyan);
	} else if (kind == 18) {
		for (int i = 0; i < 6; i++) {
			button(Rect2(75 + i * 130, 190, 112, 90), "SEAL " + itos(i + 1), selected == i);
			if (i == target) {
				text(Vector2(96 + i * 130, 313), "OPEN", 16, gold);
			}
		}
		draw_line(Vector2(170, 400), Vector2(750, 400), Color(.16, .25, .36), 22);
		box(Rect2(155 + scalar * 580, 370, 40, 60), selected == target ? mint : violet);
		text(Vector2(155, 475), "SELECT SEAL " + itos(target + 1) + " / SLIDE THE LOCKING BAR RIGHT", 20, gold);
	} else if (kind == 19) {
		for (int i = 0; i < 6; i++) {
			Vector2 p = module_center(i);
			box(Rect2(p - Vector2(67, 40), Vector2(134, 85)), i == target ? Color(.25, .08, .15) : Color(.045, .15, .17), i == target ? danger : Color(.2, .4, .4));
			text(p + Vector2(-46, -9), "MODULE " + itos(i + 1), 15, i == target ? danger : mint);
			draw_circle(p + Vector2(-22, 24), 7, danger);
			draw_circle(p + Vector2(22, 24), 7, cyan);
		}
		Vector2 red(105, 445), blue(810, 445);
		draw_circle(red, 20, danger);
		draw_circle(blue, 20, cyan);
		if (red_probe >= 0 || (dragging && drag_value == 0)) {
			draw_line(red, dragging && drag_value == 0 ? pointer : module_center(red_probe) + Vector2(-22, 24), danger, 4, true);
		}
		if (blue_probe >= 0 || (dragging && drag_value == 1)) {
			draw_line(blue, dragging && drag_value == 1 ? pointer : module_center(blue_probe) + Vector2(22, 24), cyan, 4, true);
		}
		button(Rect2(370, 445, 180, 45), "RESET MODULE");
	}
}

void CosmicTasks::update_dial(Vector2 p_at, bool p_accumulate) {
	float next = std::atan2(p_at.y - 310, p_at.x - 450);
	if (p_accumulate) {
		turned = std::max(0.f, turned + wrap(next - previous_angle));
	}
	previous_angle = angle = next;
}

void CosmicTasks::scrub(Vector2 p_from, Vector2 p_to) {
	float y = 185 + expected() * 48;
	for (int i = 0; i < 24; i++) {
		if (segment_distance(Vector2(185 + i * 24, y + (i % 3 - 1) * 4), p_from, p_to) < 24) {
			cleaned |= 1u << i;
		}
	}
	if (bits(cleaned) == 24) {
		submit(expected());
	}
}

void CosmicTasks::press(Vector2 p_at) {
	if (pending) {
		return;
	}
	int target = expected();
	if (kind == 0 && p_at.distance_to(Vector2(160, 310)) < 45) {
		dragging = true;
	} else if (kind == 1 && Rect2(220, 185 + (index % 3) * 95, 560, 60).has_point(p_at)) {
		dragging = true;
		drag(p_at);
	} else if (kind == 2) {
		if (Rect2(90, 270, 90, 60).has_point(p_at)) {
			scalar = std::max(0.f, scalar - .05f);
		} else if (Rect2(740, 270, 90, 60).has_point(p_at)) {
			scalar = std::min(1.f, scalar + .05f);
		} else if (confirm.has_point(p_at)) {
			if (std::abs(scalar - (target == 0 ? .25f : .75f)) < .026f) {
				submit(target);
			} else {
				notice("Outputs do not match the diagnostic allocation.");
			}
		}
	} else if (kind == 3) {
		if (clock < sequence.size() * .65f + .6f) {
			notice("Observe first. The sample is still playing.");
			return;
		}
		for (int i = 0; i < 6; i++) {
			if (Rect2(190 + (i % 3) * 185, 205 + (i / 3) * 130, 150, 90).has_point(p_at)) {
				submit(i);
			}
		}
	} else if (kind == 4) {
		for (int slot = 0; slot < 6; slot++) {
			if (Rect2(78 + slot * 130, 215, 112, 70).has_point(p_at)) {
				dragging = true;
				drag_value = (slot * 5 + 2) % 6;
			}
		}
	} else if (kind == 5 && Rect2(397, 225, 106, 90).has_point(p_at)) {
		dragging = true;
	} else if ((kind == 6 || kind == 8) && p_at.distance_to(Vector2(450, 310)) < 160) {
		dragging = true;
		previous_angle = std::atan2(p_at.y - 310, p_at.x - 450);
		angle = previous_angle;
	} else if (kind == 7) {
		for (int i = 0; i < 16; i++) {
			if (!Rect2(255 + (i % 4) * 90, 170 + (i / 4) * 76, 74, 62).has_point(p_at)) {
				continue;
			}
			bool dirty = false;
			for (int j = 0; j < 3; j++) {
				dirty = dirty || i == (target * 3 + index * 5 + j * 7) % 16;
			}
			if (dirty) {
				cleaned |= 1u << i;
				if (bits(cleaned) == 3) {
					submit(target);
				}
			} else {
				cleaned = 0;
				notice("Clean oxygen filters must remain in place. Try again.");
			}
		}
	} else if (kind == 9) {
		if (confirm.has_point(p_at)) {
			if (crosshair.distance_to(satellite_target()) < 18) {
				submit(target);
			} else {
				notice("Move the crosshair onto the relay before locking.");
			}
		} else if (Rect2(180, 175, 470, 275).has_point(p_at)) {
			dragging = true;
			drag(p_at);
		}
	} else if (kind == 10 && Rect2(155, 165, 630, 295).has_point(p_at)) {
		dragging = true;
		scrub(p_at, p_at);
	} else if (kind == 11) {
		for (int i = 0; i < 3; i++) {
			if (Rect2(235 + i * 195, 235, 85, 160).has_point(p_at)) {
				switches ^= 1 << i;
			}
		}
		if (confirm.has_point(p_at)) {
			if (switches == target) {
				submit(target);
			} else {
				notice("Breaker pattern does not match the reference.");
			}
		}
	} else if (kind == 12) {
		for (int i = 0; i < 6; i++) {
			if (Rect2(90 + i * 135, 325, 112, 87).has_point(p_at)) {
				submit(i);
			}
		}
	} else if (kind == 13) {
		if (Rect2(570, 225, 220, 65).has_point(p_at)) {
			dragging = true;
			drag_value = 1;
		} else if (Rect2(570, 320, 220, 50).has_point(p_at)) {
			scalar = 0;
		} else if (confirm.has_point(p_at)) {
			if (std::abs(scalar - float(target + 1) / 7) < .04f) {
				submit(target);
			} else {
				notice("Battery level must match the gold reference marker.");
			}
		}
	} else if (kind == 14) {
		if (Rect2(725, 205, 55, 55).has_point(p_at)) {
			thrust = Vector2(0, -1);
			dragging = true;
		} else if (Rect2(725, 325, 55, 55).has_point(p_at)) {
			thrust = Vector2(0, 1);
			dragging = true;
		} else if (Rect2(665, 265, 55, 55).has_point(p_at)) {
			thrust = Vector2(-1, 0);
			dragging = true;
		} else if (Rect2(785, 265, 55, 55).has_point(p_at)) {
			thrust = Vector2(1, 0);
			dragging = true;
		} else if (confirm.has_point(p_at)) {
			if (orb.distance_to(gravity_target()) < 18) {
				submit(target);
			} else {
				notice("The sphere is outside the target field. Apply thrusters.");
			}
		}
	} else if (kind == 15) {
		if (Rect2(155, 365, 590, 50).has_point(p_at)) {
			dragging = true;
			drag_value = 1;
			drag(p_at);
		} else if (confirm.has_point(p_at)) {
			dragging = true;
			drag_value = 2;
			held = 0;
		}
	} else if (kind == 16) {
		if (Rect2(485, 205, 150, 65).has_point(p_at)) {
			fuel = std::min(fuel + 7, 70);
		} else if (Rect2(670, 205, 150, 65).has_point(p_at)) {
			fuel = std::min(fuel + 3, 70);
		} else if (Rect2(485, 310, 150, 55).has_point(p_at)) {
			fuel = std::max(fuel - 2, 0);
		} else if (confirm.has_point(p_at)) {
			if (fuel == (target + 1) * 10) {
				submit(target);
			} else {
				notice("Transfer quantity must equal the order exactly.");
			}
		}
	} else if (kind == 17 && p_at.distance_to(Vector2(820, 174)) < 35) {
		dragging = true;
	} else if (kind == 18) {
		for (int i = 0; i < 6; i++) {
			if (Rect2(75 + i * 130, 190, 112, 90).has_point(p_at)) {
				selected = i;
				scalar = 0;
			}
		}
		if (selected == target && Rect2(145, 365, 630, 70).has_point(p_at)) {
			dragging = true;
			drag(p_at);
		}
	} else if (kind == 19) {
		if (p_at.distance_to(Vector2(105, 445)) < 30) {
			dragging = true;
			drag_value = 0;
		} else if (p_at.distance_to(Vector2(810, 445)) < 30) {
			dragging = true;
			drag_value = 1;
		} else if (Rect2(370, 445, 180, 45).has_point(p_at)) {
			if (red_probe == target && blue_probe == target) {
				submit(target);
			} else {
				notice("Both probes must contact the failed module's terminals.");
			}
		}
	}
}

void CosmicTasks::drag(Vector2 p_at) {
	if (!dragging || pending) {
		return;
	}
	if (kind == 1) {
		sliders[index % 3] = std::clamp((p_at.x - 240) / 520.f, 0.f, 1.f);
	}
	if (kind == 6 || kind == 8) {
		update_dial(p_at, kind == 6);
	}
	if (kind == 9) {
		crosshair = Vector2(std::clamp(p_at.x, 180.f, 650.f), std::clamp(p_at.y, 175.f, 450.f));
	}
	if (kind == 10) {
		scrub(previous_pointer, p_at);
	}
	if (kind == 15 && drag_value == 1) {
		scalar = std::clamp((p_at.x - 170) / 560.f, 0.f, 1.f);
	}
	if (kind == 18) {
		scalar = std::clamp((p_at.x - 170) / 580.f, 0.f, 1.f);
	}
}

void CosmicTasks::release(Vector2 p_at) {
	if (!dragging) {
		return;
	}
	drag(p_at);
	int target = expected();
	if (kind == 0) {
		for (int i = 0; i < 6; i++) {
			if (p_at.distance_to(Vector2(735, 190 + i * 49)) < 30) {
				submit(i);
			}
		}
	} else if (kind == 1) {
		if (std::abs(sliders[index % 3] - float(target + 1) / 7) < .035f) {
			submit(target);
		} else {
			notice("Channel is outside its reference band.");
		}
	} else if (kind == 4 && Rect2(335, 365, 250, 90).has_point(p_at)) {
		submit(drag_value);
	} else if (kind == 5) {
		for (int i = 0; i < 6; i++) {
			if (Rect2(63 + i * 135, 390, 120, 78).has_point(p_at)) {
				submit(i);
			}
		}
	} else if (kind == 6) {
		if (std::abs(turned - (target + 1) * PI / 2) < .30f) {
			submit(target);
		} else {
			turned = 0;
			notice("Valve travel did not match the required quarter turns.");
		}
	} else if (kind == 8) {
		if (std::abs(wrap(angle - (target * TAU / 6 - PI / 2))) < .15f) {
			submit(target);
		} else {
			notice("Needle is outside the target bearing.");
		}
	} else if (kind == 17 && held >= 1) {
		submit(target);
	} else if (kind == 18 && scalar > .95f && selected == target) {
		submit(target);
	} else if (kind == 19) {
		for (int i = 0; i < 6; i++) {
			Vector2 contact = module_center(i) + Vector2(drag_value == 0 ? -22 : 22, 24);
			if (p_at.distance_to(contact) < 24) {
				if (drag_value == 0) {
					red_probe = i;
				} else {
					blue_probe = i;
				}
			}
		}
	}
	dragging = false;
	drag_value = -1;
	thrust = Vector2();
}

void CosmicTasks::gui_input(const Ref<InputEvent> &p_event) {
	Ref<InputEventMouseButton> button_event = p_event;
	if (button_event.is_valid() && button_event->get_button_index() == MouseButton::LEFT) {
		pointer = button_event->get_position();
		previous_pointer = pointer;
		if (button_event->is_pressed()) {
			if (!checking_input) {
				grab_focus();
			}
			if (Rect2(842, 18, 49, 36).has_point(pointer)) {
				emit_signal(SNAME("close_requested"));
				accept_event();
				return;
			}
			press(pointer);
		} else {
			release(pointer);
		}
		accept_event();
		queue_redraw();
		return;
	}
	Ref<InputEventMouseMotion> motion = p_event;
	if (motion.is_valid()) {
		previous_pointer = pointer;
		pointer = motion->get_position();
		drag(pointer);
		if (dragging) {
			accept_event();
		}
		queue_redraw();
	}
}

void CosmicTasks::advance(float delta) {
	clock += delta;
	stage_clock += delta;
	if (feedback_clock > 0 && (feedback_clock -= delta) <= 0) {
		feedback = "";
	}
	if (pending && (pending_clock += delta) > 1.4f) {
		pending = false;
		notice("Confirmation pending. Retry the current reference if needed.");
	}
	if (dragging && !pending) {
		if (kind == 13 && drag_value == 1) {
			scalar = std::min(1.f, scalar + delta * .25f);
		}
		if (kind == 14) {
			orb += thrust * (delta * 110);
			orb.x = std::clamp(orb.x, 170.f, 610.f);
			orb.y = std::clamp(orb.y, 185.f, 435.f);
		}
		if (kind == 15 && drag_value == 2) {
			if (std::abs(1 + scalar * 5 - (expected() + 1)) < .12f) {
				held = std::min(1.f, held + delta);
				if (held >= 1) {
					submit(expected());
				}
			} else {
				held = 0;
				notice("Tune the violet wave to the cyan reference before locking.");
			}
		}
		if (kind == 17) {
			Vector2 plant(230 + (expected() % 3) * 205, 240 + (expected() / 3) * 155);
			held = pointer.distance_to(plant - Vector2(0, 30)) < 65 ? std::min(1.f, held + delta) : 0;
		}
	}
	queue_redraw();
}

void CosmicTasks::_notification(int p_what) {
	if (p_what == NOTIFICATION_FRAME) {
		advance(std::min(float(get_frame_delta()), .1f));
	} else if (p_what == NOTIFICATION_DRAW) {
		draw_console();
	}
}

void CosmicTasks::test_capture(int p_value) {
	test_emissions++;
	test_value = p_value;
}

Dictionary CosmicTasks::run_input_checks() {
	checking_input = true;
	Callable receiver = callable_mp(this, &CosmicTasks::test_capture);
	connect(SNAME("step"), receiver);
	Array cases;
	int failures = 0;
	auto mouse = [&](Vector2 at, bool pressed) {
		Ref<InputEventMouseButton> event;
		event.instantiate();
		event->set_button_index(MouseButton::LEFT);
		event->set_pressed(pressed);
		event->set_position(at);
		gui_input(event);
	};
	auto motion = [&](Vector2 at) { Ref<InputEventMouseMotion> event; event.instantiate(); event->set_position(at); gui_input(event); };
	auto click_at = [&](Vector2 at) { mouse(at, true); mouse(at, false); };
	auto drag_to = [&](Vector2 from, Vector2 to) { mouse(from, true); motion(to); mouse(to, false); };
	auto hold = [&](float seconds) { for (int tick = 0; tick < int(std::ceil(seconds / .02f)); tick++) { advance(.02f); } };
	for (int task_kind = 0; task_kind < 20; task_kind++) {
		for (int value = 0; value < 6; value++) {
			Dictionary input;
			Array proof;
			proof.push_back(value);
			input["station"] = task_kind * 10 + value;
			input["kind"] = task_kind;
			input["sequence"] = proof;
			input["index"] = 0;
			set_puzzle(input, "Native input regression", true);
			stage_clock = 1;
			clock = 10;
			test_emissions = 0;
			test_value = -1;
			if (task_kind == 0) {
				drag_to(Vector2(160, 310), Vector2(735, 190 + value * 49));
			} else if (task_kind == 1) {
				float x = 240 + float(value + 1) / 7 * 520;
				drag_to(Vector2(240, 215), Vector2(x, 215));
			} else if (task_kind == 2) {
				float reference = value == 0 ? .25f : .75f;
				for (int turn = 0; turn < int(std::round((reference - .15f) / .05f)); turn++) {
					click_at(Vector2(785, 300));
				}
				click_at(confirm.get_center());
			} else if (task_kind == 3) {
				click_at(Vector2(265 + (value % 3) * 185, 250 + (value / 3) * 130));
			} else if (task_kind == 4) {
				for (int slot = 0; slot < 6; slot++) {
					if ((slot * 5 + 2) % 6 == value) {
						drag_to(Vector2(134 + slot * 130, 250), Vector2(460, 410));
					}
				}
			} else if (task_kind == 5) {
				drag_to(Vector2(450, 270), Vector2(123 + value * 135, 430));
			} else if (task_kind == 6) {
				mouse(Vector2(560, 310), true);
				int turns = (value + 1) * 9;
				for (int step = 1; step <= turns; step++) {
					motion(Vector2(450, 310) + radial(step * PI / 18, 110));
				}
				mouse(Vector2(450, 310) + radial((value + 1) * PI / 2, 110), false);
			} else if (task_kind == 7) {
				for (int j = 0; j < 3; j++) {
					int cell = (value * 3 + j * 7) % 16;
					click_at(Vector2(292 + (cell % 4) * 90, 201 + (cell / 4) * 76));
				}
			} else if (task_kind == 8) {
				drag_to(Vector2(560, 310), Vector2(450, 310) + radial(value * TAU / 6 - PI / 2, 110));
			} else if (task_kind == 9) {
				drag_to(Vector2(215, 390), satellite_target());
				click_at(confirm.get_center());
			} else if (task_kind == 10) {
				float y = 185 + value * 48;
				mouse(Vector2(185, y), true);
				for (int i = 1; i < 24; i++) {
					motion(Vector2(185 + i * 24, y));
				}
				mouse(Vector2(737, y), false);
			} else if (task_kind == 11) {
				for (int i = 0; i < 3; i++) {
					click_at(Vector2(277 + i * 195, 315));
				}
				click_at(confirm.get_center());
			} else if (task_kind == 12) {
				click_at(Vector2(146 + value * 135, 370));
			} else if (task_kind == 13) {
				mouse(Vector2(680, 257), true);
				hold(float(value + 1) / 7 / .25f);
				mouse(Vector2(680, 257), false);
				click_at(confirm.get_center());
			} else if (task_kind == 14) {
				Vector2 destination = gravity_target();
				if (std::abs(destination.x - orb.x) > 1) {
					Vector2 pad(destination.x > orb.x ? 812 : 692, 292);
					mouse(pad, true);
					hold(std::abs(destination.x - orb.x) / 110);
					mouse(pad, false);
				}
				if (std::abs(destination.y - orb.y) > 1) {
					Vector2 pad(752, destination.y > orb.y ? 352 : 232);
					mouse(pad, true);
					hold(std::abs(destination.y - orb.y) / 110);
					mouse(pad, false);
				}
				click_at(confirm.get_center());
			} else if (task_kind == 15) {
				drag_to(Vector2(170, 390), Vector2(170 + value / 5.f * 560, 390));
				mouse(confirm.get_center(), true);
				hold(1.05f);
				mouse(confirm.get_center(), false);
			} else if (task_kind == 16) {
				for (int pump = 0; pump <= value; pump++) {
					click_at(Vector2(560, 237));
					click_at(Vector2(745, 237));
				}
				click_at(confirm.get_center());
			} else if (task_kind == 17) {
				mouse(Vector2(820, 174), true);
				Vector2 plant(230 + (value % 3) * 205, 210 + (value / 3) * 155);
				motion(plant);
				hold(1.05f);
				mouse(plant, false);
			} else if (task_kind == 18) {
				click_at(Vector2(131 + value * 130, 230));
				drag_to(Vector2(170, 400), Vector2(750, 400));
			} else if (task_kind == 19) {
				Vector2 p = module_center(value);
				drag_to(Vector2(105, 445), p + Vector2(-22, 24));
				drag_to(Vector2(810, 445), p + Vector2(22, 24));
				click_at(Vector2(460, 467));
			}
			bool passed = test_emissions == 1 && test_value == value;
			if (!passed) {
				failures++;
			}
			Dictionary result;
			result["kind"] = task_kind;
			result["reference"] = value;
			result["passed"] = passed;
			result["emissions"] = test_emissions;
			result["observed_value"] = test_value;
			cases.push_back(result);
		}
	}
	disconnect(SNAME("step"), receiver);
	checking_input = false;
	Dictionary result;
	result["passed"] = failures == 0;
	result["failures"] = failures;
	result["cases"] = cases;
	result["scope"] = "Native task controls: mouse press/motion/release, hold timers and emitted proof tokens for 20 kinds x 6 references. No transport, renderer or server completion assertion.";
	return result;
}
