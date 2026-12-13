#pragma once

#include "core/variant/array.h"
#include "core/variant/dictionary.h"
#include "scene/ui/control.h"

// Mouse-driven console interactions. Completion remains a server-owned proof
// sequence; this control never changes authoritative task state itself.
class CosmicTasks : public Control {
	ORBLIT_CLASS(CosmicTasks, Control);

	Dictionary puzzle;
	Array sequence;
	String title, feedback;
	int station = -1, kind = 0, index = 0;
	bool reduced_motion = false, dragging = false, pending = false;
	int drag_value = -1, selected = -1, switches = 0, fuel = 0;
	int red_probe = -1, blue_probe = -1;
	uint32_t cleaned = 0;
	float clock = 0, stage_clock = 0, pending_clock = 0, feedback_clock = 0;
	float scalar = .15f, angle = 0, previous_angle = 0, turned = 0, held = 0;
	float sliders[3] = { .15f, .45f, .75f };
	Vector2 pointer, previous_pointer, crosshair, orb, thrust;
	int test_emissions = 0, test_value = -1;
	bool checking_input = false;
	void test_capture(int p_value);
	void advance(float p_delta);
	void reset_stage(bool p_new_task);
	int expected() const;
	void submit(int p_value);
	void notice(const String &p_text);
	void text(Vector2 p_at, const String &p_text, int p_size = 18, Color p_color = Color(.82, .89, 1));
	void box(Rect2 p_rect, Color p_color, Color p_border = Color(.19, .29, .45), int p_radius = 10);
	void button(Rect2 p_rect, const String &p_text, bool p_active = false);
	void draw_console();
	void draw_mechanic();
	void press(Vector2 p_at);
	void drag(Vector2 p_at);
	void release(Vector2 p_at);
	void scrub(Vector2 p_from, Vector2 p_to);
	Vector2 satellite_target() const;
	Vector2 gravity_target() const;
	Vector2 module_center(int p_value) const;
	void update_dial(Vector2 p_at, bool p_accumulate);

protected:
	static void register_members();
	void _notification(int p_what);
	void gui_input(const Ref<InputEvent> &p_event) override;

public:
	void set_puzzle(Dictionary p_puzzle, String p_title, bool p_reduced_motion);
	// Invoke on a fresh diagnostic instance; exercises mouse events and timers.
	Dictionary run_input_checks();
	CosmicTasks();
};
