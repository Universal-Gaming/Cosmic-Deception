#pragma once
#include "cosmic_protocol.h"

#include "core/io/config_file.h"
#include "scene/resources/gradient_texture.h"
#include "scene/ui/control.h"

#include <map>
#include <vector>

class LineEdit;
class AudioStreamPlayer;
class CosmicWorld;
class CosmicTasks;
class CosmicRuntime : public Control {
	ORBLIT_CLASS(CosmicRuntime, Control);
	struct MapVisual {
		cosmic::Map model;
		std::vector<String> room_names;
		std::vector<String> task_names;
		std::vector<Rect2> rooms;
	};
	std::vector<MapVisual> maps;
	CosmicServer server;
	CosmicWire connection;
	cosmic::Match practice;
	Dictionary snapshot;
	Array room_list;
	Ref<ConfigFile> profile;
	Ref<GradientTexture2D> background, glow;
	Ref<Texture2D> logo;
	Ref<Texture2D> pilot_atlas;
	Ref<Texture2D> pilot_portrait;
	CosmicWorld *world_view = nullptr;
	CosmicTasks *task_ui = nullptr;
	AudioStreamPlayer *music = nullptr;
	AudioStreamPlayer *effects = nullptr;
	bool game_music = false;
	int sounded_phase = -1, sounded_tasks = 0, sounded_sabotage = 0;
	Control *widgets = nullptr;
	LineEdit *name_edit = nullptr, *address_edit = nullptr, *code_edit = nullptr, *chat_edit = nullptr;
	String page = "splash", error, token, connect_intent, capture_path;
	String capture_page = "main", pending_code;
	String pilot = "Pilot", address = "127.0.0.1";
	String profile_path = "user://profile.cfg";
	int port = 27870, selected_map = 0, mode = 0, color_index = 0, my_id = 1, previous_phase = -1;
	int tutorial_step = -1, capture_frames = 0, matches_saved = 0;
	int fps_limit = 60, resolution_index = 0, graphics_quality = 2;
	bool vsync = true;
	String awaiting_binding;
	std::map<String, Key> bindings;
	bool dedicated = false, offline = false, connecting = false, hello_sent = false;
	bool leaving_room = false;
	bool reduced_motion = false, contrast = false, fullscreen = false, show_map = false, smoke = false, initialized = false;
	float volume = .55f;
	double age = 0, send_clock = 0, ping_clock = 0, last_packet = 0, error_clock = 0;
	double reconnect_clock = 0;
	std::map<int, Vector2> rendered_positions;
	void initialize();
	void load_maps();
	void scan_map(Entity *p_entity, MapVisual &r_map);
	void load_profile();
	void save_profile();
	void apply_settings();
	void rebuild();
	void click(String p_action);
	void button(const String &p_text, const String &p_action, const Rect2 &p_rect, bool p_primary = false);
	LineEdit *field(const String &p_value, const String &p_placeholder, const Rect2 &p_rect, int p_max = 64);
	void connect_online(const String &p_intent);
	void start_practice(bool p_tutorial);
	void send(const Dictionary &p_packet);
	void action(const String &p_type, int p_target = -1, float p_dx = 0, float p_dy = 0);
	void task_step(int p_value);
	void task_close();
	void tick(float p_delta);
	void receive(const Dictionary &p_packet);
	void draw_screen();
	void draw_world(const Rect2 &p_rect);
	void draw_character(Vector2 p_at, Color p_color, float p_scale, bool p_alive = true, float p_stride = 0);
	void text(Vector2 p_at, const String &p_text, int p_size = 20, Color p_color = Color(.83, .88, 1));
	void panel(const Rect2 &p_rect, Color p_border = Color(.2, .28, .48), float p_alpha = .92f);
	void progress(const Rect2 &p_rect, float p_value, Color p_color);
	int nearest_station() const;
	int nearest_player() const;
	Dictionary self_view() const;
	String task_title(int p_station) const;
	void capture();
	void sound(const String &p_name);

protected:
	static void register_members();
	void _notification(int p_what);
	void input(const Ref<InputEvent> &p_event) override;
};
