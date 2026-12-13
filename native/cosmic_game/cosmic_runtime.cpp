#include "cosmic_runtime.h"

#include "cosmic_tasks.h"
#include "cosmic_world.h"

#include "core/config/engine.h"
#include "core/input/input.h"
#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/object/callable_mp.h"
#include "core/object/class_registry.h"
#include "core/os/os.h"
#include "core/string/print_string.h"
#include "scene/audio/audio_stream_player.h"
#include "scene/planar/entity_planar.h"
#include "scene/planar/polygon_planar.h"
#include "scene/resources/font.h"
#include "scene/resources/prefab.h"
#include "scene/resources/style_box_flat.h"
#include "scene/stage/stage.h"
#include "scene/stage/viewport.h"
#include "scene/stage/window.h"
#include "scene/ui/button.h"
#include "scene/ui/label.h"
#include "scene/ui/line_edit.h"
#include "systems/display/display_system.h"

#include <algorithm>
#include <cmath>

namespace {
String gs(const std::string &p_text) {
	return String::utf8(p_text.c_str());
}
std::string ss(const String &p_text) {
	return p_text.utf8().get_data();
}
const char *map_files[] = { "nebula-vanguard", "lunar-outpost-7", "blackstar-station", "crimson-colony" };
const Color cyan(.15, .84, 1), violet(.59, .36, 1), mint(.35, .95, .79), danger(.97, .35, .48);
Color player_color(int p_id) {
	const Color colors[] = { Color(.2, .82, 1), Color(.73, .44, 1), Color(1, .52, .32), Color(.4, .95, .73), Color(1, .78, .3), Color(1, .43, .69), Color(.42, .6, 1), Color(.83, .91, 1), Color(.58, .89, .3), Color(.8, .56, .36), Color(.4, .87, .83), Color(.88, .4, .95), Color(.9, .86, .6), Color(.6, .66, .81), Color(1, .36, .35) };
	return colors[(p_id % 15 + 15) % 15];
}
bool has_value(const Array &p_values, int p_value) {
	for (int i = 0; i < p_values.size(); i++) {
		if (int(p_values[i]) == p_value) {
			return true;
		}
	}
	return false;
}
} //namespace

void CosmicRuntime::register_members() {
	ClassRegistry::bind_method(D_METHOD("click", "action"), &CosmicRuntime::click);
}

void CosmicRuntime::scan_map(Entity *p_entity, MapVisual &r_map) {
	auto *node = Object::cast_to<Entity2D>(p_entity);
	if (node && bool(node->get_meta("walkable", false))) {
		Rect2 rect = node->get_meta("rect", Rect2());
		auto *polygon = Object::cast_to<Polygon2D>(node);
		if (polygon && !polygon->get_polygon().is_empty()) {
			auto points = polygon->get_polygon();
			rect = Rect2(points[0], Vector2());
			for (const auto &point : points) {
				rect.expand_to(point);
			}
		}
		// Native node transforms are authoritative, including edited layout positions.
		Vector2 world = node->get_position();
		for (Entity *parent = node->get_parent(); parent; parent = parent->get_parent()) {
			auto *parent2d = Object::cast_to<Entity2D>(parent);
			if (parent2d) {
				world += parent2d->get_position();
			}
		}
		rect.position += world;
		r_map.model.walkable.push_back({ rect.position.x, rect.position.y, rect.size.x, rect.size.y });
		r_map.rooms.push_back(rect);
		String label = node->get_meta("room_name", String(node->get_name()));
		auto *room_label = Object::cast_to<Label>(node->get_entity_or_null(EntityPath("RoomName")));
		if (room_label) {
			label = room_label->get_text();
		}
		r_map.room_names.push_back(label);
	}
	if (node && node->has_meta("station_id")) {
		Vector2 point = node->get_position();
		for (Entity *parent = node->get_parent(); parent; parent = parent->get_parent()) {
			auto *n = Object::cast_to<Entity2D>(parent);
			if (n) {
				point += n->get_position();
			}
		}
		int id = node->get_meta("station_id");
		int kind = node->get_meta("task_kind", id);
		r_map.model.stations.push_back({ id, kind, point.x, point.y });
		if (id >= 0 && id < 20) {
			r_map.task_names.resize(20);
			r_map.task_names[id] = node->get_meta("task_name", "Console " + itos(id + 1));
		}
	}
	if (node && bool(node->get_meta("emergency", false))) {
		auto p = node->get_position();
		for (Entity *parent = node->get_parent(); parent; parent = parent->get_parent()) {
			auto *n = Object::cast_to<Entity2D>(parent);
			if (n) {
				p += n->get_position();
			}
		}
		r_map.model.spawn = { p.x, p.y };
	}
	if (node && node->has_meta("spawn_id")) {
		int index = node->get_meta("spawn_id");
		if (index >= 0 && index < 15) {
			Vector2 position = node->get_position();
			for (Entity *parent = node->get_parent(); parent; parent = parent->get_parent()) {
				auto *n = Object::cast_to<Entity2D>(parent);
				if (n) {
					position += n->get_position();
				}
			}
			r_map.model.spawns.resize(std::max(r_map.model.spawns.size(), size_t(index + 1)));
			r_map.model.spawns[index] = { position.x, position.y };
		}
	}
	for (int i = 0; i < p_entity->get_child_count(); i++) {
		scan_map(p_entity->get_child(i), r_map);
	}
}

void CosmicRuntime::load_maps() {
	for (int i = 0; i < 4; i++) {
		String path = "res://maps/" + String(map_files[i]) + ".oscn";
		Ref<Prefab> scene = ResourceLoader::load(path);
		if (scene.is_null()) {
			error = "Cannot load native map: " + path;
			return;
		}
		Entity *root = scene->instantiate();
		if (!root) {
			error = "Map scene could not be instantiated: " + path;
			return;
		}
		MapVisual visual;
		visual.model.name = ss(root->get_meta("map_name", "Unknown map"));
		scan_map(root, visual);
		memdelete(root);
		if (visual.model.walkable.empty() || visual.model.stations.size() != 20) {
			error = "Invalid map geometry or task station count: " + path;
			return;
		}
		maps.push_back(std::move(visual));
	}
}

void CosmicRuntime::load_profile() {
	profile.instantiate();
	Error result = profile->load(profile_path);
	if (result != OK && (result != ERR_FILE_NOT_FOUND || FileAccess::exists(profile_path + ".bak"))) {
		profile->clear();
		if (profile->load(profile_path + ".bak") == OK) {
			error = "Preferences recovered from their last valid backup.";
		} else {
			profile->clear();
			error = "Saved preferences could not be read. Defaults restored; the original file remains on disk.";
		}
		error_clock = 12;
	}
	pilot = profile->get_value("pilot", "name", "Pilot");
	if (pilot.length() < 2 || pilot.length() > 20) {
		pilot = "Pilot";
	}
	address = profile->get_value("network", "address", "127.0.0.1");
	color_index = std::clamp(int(profile->get_value("pilot", "color", 0)), 0, 14);
	volume = std::clamp(float(profile->get_value("settings", "volume", .55)), 0.f, 1.f);
	if (!std::isfinite(volume)) {
		volume = .55f;
	}
	reduced_motion = profile->get_value("settings", "reduced_motion", false);
	contrast = profile->get_value("settings", "contrast", false);
	matches_saved = std::max(0, int(profile->get_value("stats", "matches", 0)));
	fps_limit = std::clamp(int(profile->get_value("settings", "fps_limit", 60)), 30, 240);
	resolution_index = std::clamp(int(profile->get_value("settings", "resolution", 0)), 0, 2);
	graphics_quality = std::clamp(int(profile->get_value("settings", "quality", 2)), 0, 2);
	fullscreen = profile->get_value("settings", "fullscreen", false);
	vsync = profile->get_value("settings", "vsync", true);
	const String names[] = { "left", "right", "up", "down", "use", "report", "kill", "sabotage", "map" };
	const Key defaults[] = { Key::A, Key::D, Key::W, Key::S, Key::E, Key::R, Key::Q, Key::F, Key::M };
	for (int i = 0; i < 9; i++) {
		bindings[names[i]] = Key(int(profile->get_value("keys", names[i], int(defaults[i]))));
	}
}
void CosmicRuntime::save_profile() {
	if (profile.is_null()) {
		return;
	}
	profile->set_value("pilot", "name", pilot);
	profile->set_value("pilot", "color", color_index);
	profile->set_value("network", "address", address);
	profile->set_value("settings", "volume", volume);
	profile->set_value("settings", "reduced_motion", reduced_motion);
	profile->set_value("settings", "contrast", contrast);
	profile->set_value("settings", "fps_limit", fps_limit);
	profile->set_value("settings", "resolution", resolution_index);
	profile->set_value("settings", "quality", graphics_quality);
	profile->set_value("settings", "fullscreen", fullscreen);
	profile->set_value("settings", "vsync", vsync);
	for (const auto &entry : bindings) {
		profile->set_value("keys", entry.first, int(entry.second));
	}
	String temporary = profile_path + ".tmp";
	Error saved = profile->save(temporary);
	if (saved == OK) {
		Ref<ConfigFile> valid;
		valid.instantiate();
		if (FileAccess::exists(profile_path) && valid->load(profile_path) == OK) {
			saved = DirAccess::copy_absolute(profile_path, profile_path + ".bak");
		}
		if (saved == OK) {
			saved = DirAccess::rename_absolute(temporary, profile_path);
		}
	}
	if (saved != OK) {
		error = "Could not save your profile. Check available disk space and folder permissions.";
		error_clock = 10;
	}
}

void CosmicRuntime::apply_settings() {
	Engine::get_singleton()->set_max_fps(fps_limit);
	DisplaySystem::get_singleton()->window_set_vsync_mode(vsync ? DisplaySystemEnums::VSYNC_ENABLED : DisplaySystemEnums::VSYNC_DISABLED);
	DisplaySystem::get_singleton()->window_set_mode(fullscreen ? DisplaySystemEnums::WINDOW_MODE_FULLSCREEN : DisplaySystemEnums::WINDOW_MODE_WINDOWED);
	if (!fullscreen) {
		const Vector2i resolutions[] = { Vector2i(1280, 800), Vector2i(1440, 900), Vector2i(1920, 1200) };
		DisplaySystem::get_singleton()->window_set_size(resolutions[resolution_index]);
	}
}

void CosmicRuntime::initialize() {
	initialized = true;
	set_size(Vector2(1440, 900));
	set_mouse_filter(MOUSE_FILTER_PASS);
	set_input_enabled(true);
	set_frame_enabled(true);
	String bind = "127.0.0.1", auto_connect;
	for (const String &arg : OS::get_singleton()->get_cmdline_user_args()) {
		if (arg == "--cosmic-server") {
			dedicated = true;
		}
		if (arg == "--cosmic-smoke") {
			smoke = true;
		}
		if (arg.begins_with("--port=")) {
			port = arg.trim_prefix("--port=").to_int();
		}
		if (arg.begins_with("--bind=")) {
			bind = arg.trim_prefix("--bind=");
		}
		if (arg.begins_with("--cosmic-connect=")) {
			auto_connect = arg.trim_prefix("--cosmic-connect=");
		}
		if (arg.begins_with("--cosmic-capture=")) {
			capture_path = arg.trim_prefix("--cosmic-capture=");
		}
		if (arg.begins_with("--cosmic-capture-page=")) {
			capture_page = arg.trim_prefix("--cosmic-capture-page=");
		}
		if (arg.begins_with("--cosmic-map=")) {
			selected_map = std::clamp(int(arg.trim_prefix("--cosmic-map=").to_int()), 0, 3);
		}
		if (arg.begins_with("--cosmic-profile=")) {
			profile_path = arg.trim_prefix("--cosmic-profile=");
		}
	}
	load_maps();
	if (maps.size() != 4 || port < 1 || port > 65535) {
		print_error(error.is_empty() ? String("Invalid server port.") : error);
		Stage::get_singleton()->quit(1);
		return;
	}
	if (dedicated) {
		std::vector<cosmic::Map> models;
		for (const auto &map : maps) {
			models.push_back(map.model);
		}
		Error result = server.listen(port, bind, models);
		if (result != OK) {
			print_error("COSMIC_SERVER_FAILED port unavailable or invalid bind address");
			Stage::get_singleton()->quit(1);
		} else {
			print_line("COSMIC_SERVER_READY " + bind + ":" + itos(port));
		}
		return;
	}
	load_profile();
	if (smoke) {
		auto *console = memnew(CosmicTasks);
		add_child(console);
		console->hide();
		Dictionary input_checks = console->run_input_checks();
		console->queue_destroy();
		if (!bool(input_checks.get("passed", false))) {
			print_error("COSMIC_TASK_INPUT_FAILED " + JSON::stringify(input_checks));
			Stage::get_singleton()->quit(1);
			return;
		}
		input_checks["executable_sha256"] = FileAccess::get_sha256(OS::get_singleton()->get_executable_path());
		Ref<FileAccess> task_report = FileAccess::open(profile_path.get_base_dir().path_join("task-input-tests.json"), FileAccess::WRITE);
		if (task_report.is_valid()) {
			task_report->store_string(JSON::stringify(input_checks, "\t"));
		}
		print_line("COSMIC_TASK_INPUT_OK cases=120");
		for (const auto &map : maps) {
			cosmic::Match test(42);
			test.map = map.model;
			for (int i = 1; i <= 4; i++) {
				test.add_player(i, "Smoke" + std::to_string(i));
				test.action(i, "ready");
			}
			if (!test.start(1)) {
				print_error("COSMIC_SMOKE_FAILED " + gs(test.message));
				Stage::get_singleton()->quit(1);
				return;
			}
			test.tick(.1f);
			Dictionary view = cosmic_snapshot(test, 1);
			if (Array(view["players"]).size() != 4 || int(view["phase"]) != int(cosmic::Playing)) {
				Stage::get_singleton()->quit(1);
				return;
			}
		}
		String roundtrip_dir = profile_path.get_base_dir().path_join("native-roundtrip");
		if (DirAccess::make_dir_recursive_absolute(roundtrip_dir) != OK) {
			print_error("COSMIC_SMOKE_FAILED map_roundtrip_directory");
			Stage::get_singleton()->quit(1);
			return;
		}
		for (int index = 0; index < 4; index++) {
			Ref<Prefab> authored = ResourceLoader::load("res://maps/" + String(map_files[index]) + ".oscn");
			Entity *root = authored->instantiate();
			auto *station = Object::cast_to<Entity2D>(root->get_entity_or_null(EntityPath("Stations/Station00")));
			auto *floor = Object::cast_to<Polygon2D>(root->get_entity_or_null(EntityPath("Walkables/Room00")));
			if (!station || !floor) {
				memdelete(root);
				print_error("COSMIC_SMOKE_FAILED editable_map_nodes");
				Stage::get_singleton()->quit(1);
				return;
			}
			Vector2 expected = station->get_position() + Vector2(8, 0);
			station->set_position(expected);
			auto polygon = floor->get_polygon();
			if (polygon.size() != 4) {
				memdelete(root);
				Stage::get_singleton()->quit(1);
				return;
			}
			polygon.write[1].x += 8;
			polygon.write[2].x += 8;
			floor->set_polygon(polygon);
			MapVisual intended;
			scan_map(root, intended);
			Ref<Prefab> saved;
			saved.instantiate();
			String path = roundtrip_dir.path_join(String(map_files[index]) + ".oscn");
			Error result = saved->pack(root);
			if (result == OK) {
				result = ResourceSaver::save(saved, path);
			}
			memdelete(root);
			if (result != OK) {
				print_error("COSMIC_SMOKE_FAILED native_map_save");
				Stage::get_singleton()->quit(1);
				return;
			}
			Ref<Prefab> reopened_map = ResourceLoader::load(path, "", ResourceLoader::CACHE_MODE_IGNORE);
			if (reopened_map.is_null()) {
				print_error("COSMIC_SMOKE_FAILED native_map_reopen");
				Stage::get_singleton()->quit(1);
				return;
			}
			root = reopened_map->instantiate();
			MapVisual edited;
			scan_map(root, edited);
			memdelete(root);
			bool station_found = false;
			for (const auto &point : edited.model.stations) {
				if (point.id == 0) {
					station_found = std::abs(point.x - expected.x) < .01 && std::abs(point.y - expected.y) < .01;
				}
			}
			bool geometry_same = edited.model.walkable.size() == intended.model.walkable.size();
			for (size_t rect_index = 0; geometry_same && rect_index < intended.model.walkable.size(); rect_index++) {
				const auto &a = intended.model.walkable[rect_index], &b = edited.model.walkable[rect_index];
				geometry_same = std::abs(a.x - b.x) < .01 && std::abs(a.y - b.y) < .01 && std::abs(a.w - b.w) < .01 && std::abs(a.h - b.h) < .01;
			}
			if (!station_found || !geometry_same) {
				print_error("COSMIC_SMOKE_FAILED native_map_edit_did_not_persist");
				Stage::get_singleton()->quit(1);
				return;
			}
		}
		print_line("COSMIC_MAP_ROUNDTRIP_OK maps=4 station_edit=4 polygon_edit=4 native_save_reload=4");
		profile->set_value("validation", "roundtrip", 42815);
		save_profile();
		Ref<ConfigFile> reopened;
		reopened.instantiate();
		if (reopened->load(profile_path) != OK || int(reopened->get_value("validation", "roundtrip", 0)) != 42815) {
			print_error("COSMIC_SMOKE_FAILED settings_roundtrip");
			Stage::get_singleton()->quit(1);
			return;
		}
		print_line("COSMIC_SMOKE_OK native_bootstrap=1 maps=4 stations=80 match_start=4 settings_roundtrip=1");
		Stage::get_singleton()->quit();
		return;
	}
	apply_settings();
	background.instantiate();
	Ref<Gradient> gradient;
	gradient.instantiate();
	gradient->set_color(0, Color::html("050816"));
	gradient->set_color(1, Color::html("331568"));
	gradient->add_point(.52, Color::html("15103c"));
	background->set_gradient(gradient);
	background->set_width(256);
	background->set_height(256);
	background->set_fill_from(Vector2(0, 0));
	background->set_fill_to(Vector2(1, 1));
	glow.instantiate();
	Ref<Gradient> glow_gradient;
	glow_gradient.instantiate();
	glow_gradient->set_color(0, Color(.42, .18, .8, .46));
	glow_gradient->set_color(1, Color(.05, .8, 1, 0));
	glow->set_gradient(glow_gradient);
	glow->set_fill(GradientTexture2D::FILL_RADIAL);
	glow->set_fill_from(Vector2(.5, .5));
	glow->set_fill_to(Vector2(1, .5));
	glow->set_width(256);
	glow->set_height(256);
	logo = ResourceLoader::load("res://assets/branding/ugn-engine-approved.png");
	pilot_atlas = ResourceLoader::load("res://assets/characters/pilot-atlas.svg");
	pilot_portrait = ResourceLoader::load("res://assets/characters/pilot-portrait.svg");
	world_view = memnew(CosmicWorld);
	add_child(world_view);
	world_view->initialize();
	music = memnew(AudioStreamPlayer);
	add_child(music);
	effects = memnew(AudioStreamPlayer);
	add_child(effects);
	Ref<AudioStream> stream = ResourceLoader::load("res://assets/audio/menu-loop.wav");
	if (stream.is_valid()) {
		music->set_stream(stream);
		music->set_volume_db(volume <= 0 ? -80 : 20 * std::log10(volume));
		music->play();
	}
	if (!auto_connect.is_empty()) {
		address = auto_connect;
		connect_online("list");
	}
	rebuild();
}

void CosmicRuntime::button(const String &p_text, const String &p_action, const Rect2 &p_rect, bool p_primary) {
	auto *b = memnew(Button);
	b->set_text(p_text);
	b->set_position(p_rect.position);
	b->set_size(p_rect.size);
	b->add_theme_font_size_override("font_size", 18);
	for (const String &state : { String("normal"), String("hover"), String("pressed"), String("focus") }) {
		Ref<StyleBoxFlat> style;
		style.instantiate();
		bool active = state != "normal";
		style->set_bg_color(p_primary ? Color(.22, .16, .48, 1) : Color(.045, .065, .14, .96));
		style->set_border_color(active ? cyan : (p_primary ? violet : Color(.22, .29, .45)));
		style->set_border_width_all(active ? 2 : 1);
		style->set_corner_radius_all(10);
		b->add_theme_style_override(state, style);
	}
	b->connect("pressed", callable_mp(this, &CosmicRuntime::click).bind(p_action));
	widgets->add_child(b);
}
LineEdit *CosmicRuntime::field(const String &p_value, const String &p_placeholder, const Rect2 &p_rect, int p_max) {
	auto *f = memnew(LineEdit);
	f->set_position(p_rect.position);
	f->set_size(p_rect.size);
	f->set_editable(true);
	f->set_max_length(p_max);
	f->set_placeholder(p_placeholder);
	f->set_text(p_value);
	f->add_theme_font_size_override("font_size", 20);
	widgets->add_child(f);
	return f;
}

void CosmicRuntime::rebuild() {
	if (dedicated || smoke) {
		return;
	}
	if (page == "online" || page == "host_page" || page == "join_page") {
		if (name_edit) {
			pilot = name_edit->get_text();
		}
		if (address_edit) {
			address = address_edit->get_text();
		}
		if (code_edit) {
			pending_code = code_edit->get_text();
		}
	}
	if (widgets) {
		remove_child(widgets);
		widgets->queue_destroy();
	}
	widgets = memnew(Control);
	widgets->set_mouse_filter(MOUSE_FILTER_IGNORE);
	add_child(widgets);
	task_ui = nullptr;
	name_edit = address_edit = code_edit = chat_edit = nullptr;
	if (page == "splash") {
		button("ENTER COSMIC DECEPTION", "main", Rect2(490, 680, 460, 54), true);
		return;
	}
	if (page == "main") {
		button("Play Online", "online", Rect2(92, 420, 385, 58), true);
		button("Host Game", "host_page", Rect2(92, 492, 186, 52));
		button("Join Private", "join_page", Rect2(291, 492, 186, 52));
		button("Offline Practice", "practice", Rect2(92, 558, 385, 52));
		button("Customize", "customize", Rect2(92, 624, 186, 48));
		button("Player Profile", "profile", Rect2(291, 624, 186, 48));
		button("Friends", "friends", Rect2(92, 686, 186, 46));
		button("How to Play", "help", Rect2(291, 686, 186, 46));
		button("Settings", "settings", Rect2(92, 746, 122, 44));
		button("Credits", "credits", Rect2(226, 746, 122, 44));
		button("Exit", "exit", Rect2(360, 746, 117, 44));
		return;
	}
	if (page == "online" || page == "host_page" || page == "join_page") {
		name_edit = field(pilot, "Pilot name", Rect2(90, 200, 320, 50), 20);
		address_edit = field(address, "Dedicated server IPv4 address", Rect2(430, 200, 500, 50), 120);
		button("Connect / Refresh", "connect_browse", Rect2(950, 200, 360, 50), true);
		button("Quick Join", "quick", Rect2(90, 280, 250, 50));
		button("Create Public Room", "create_public", Rect2(360, 280, 290, 50));
		button("Create Private Room", "create_private", Rect2(670, 280, 290, 50));
		code_edit = field(pending_code, "6-character invite code", Rect2(90, 362, 360, 50), 6);
		button("Join Code", "join_code", Rect2(470, 362, 220, 50), true);
		for (int i = 0; i < std::min(5, room_list.size()); i++) {
			Dictionary r = room_list[i];
			int mi = std::clamp(int(r.get("map", 0)), 0, 3);
			button(String(r.get("code", "")) + "    " + gs(maps[mi].model.name) + "    " + itos(r.get("players", 0)) + "/" + itos(r.get("max", 15)), "join:" + String(r.get("code", "")), Rect2(90, 466 + i * 58, 1220, 48));
		}
	} else if (page == "practice") {
		for (int i = 0; i < 4; i++) {
			button((selected_map == i ? "[ SELECTED ]  " : "") + gs(maps[i].model.name), "map:" + itos(i), Rect2(90 + (i % 2) * 650, 220 + (i / 2) * 115, 610, 90), selected_map == i);
		}
		button(mode == 0 ? "Mode: Classic Social Deduction" : "Mode: Hide and Seek", "practice_mode", Rect2(90, 500, 610, 56));
		button("Start with AI crew", "start_practice", Rect2(90, 590, 610, 60), true);
		button("Interactive Training", "tutorial", Rect2(740, 590, 610, 60));
	} else if (page == "customize") {
		name_edit = field(pilot, "Pilot name", Rect2(90, 225, 540, 54), 20);
		for (int i = 0; i < 15; i++) {
			button((color_index == i ? "Selected " : "Suit ") + itos(i + 1), "color:" + itos(i), Rect2(90 + (i % 5) * 112, 330 + (i / 5) * 70, 102, 54), color_index == i);
		}
		button("Save Pilot", "save_pilot", Rect2(90, 620, 540, 58), true);
	} else if (page == "settings") {
		button("Master audio: " + itos(int(volume * 100)) + "%   +", "volume_up", Rect2(90, 220, 550, 58));
		button("Master audio   -", "volume_down", Rect2(680, 220, 550, 58));
		button(String("Reduced motion: ") + (reduced_motion ? "On" : "Off"), "motion", Rect2(90, 310, 550, 58));
		button(String("High contrast indicators: ") + (contrast ? "On" : "Off"), "contrast", Rect2(680, 310, 550, 58));
		button(String("Fullscreen: ") + (fullscreen ? "On" : "Off"), "fullscreen", Rect2(90, 400, 550, 58));
		button("Resolution: " + itos(resolution_index + 1) + " / 3", "resolution", Rect2(680, 400, 550, 58));
		button("FPS limit: " + itos(fps_limit), "fps_limit", Rect2(90, 490, 350, 48));
		button(String("VSync: ") + (vsync ? "On" : "Off"), "vsync", Rect2(460, 490, 350, 48));
		button("Graphics: " + itos(graphics_quality + 1) + " / 3", "graphics", Rect2(830, 490, 400, 48));
		const String names[] = { "left", "right", "up", "down", "use", "report", "kill", "sabotage", "map" };
		for (int i = 0; i < 9; i++) {
			button(names[i].capitalize() + ": " + keycode_get_string(bindings[names[i]]), "bind:" + names[i], Rect2(90 + (i % 3) * 385, 570 + (i / 3) * 55, 365, 44));
		}
		button(awaiting_binding.is_empty() ? "Save Settings" : "Press a key for " + awaiting_binding, "save_settings", Rect2(90, 750, 550, 48), true);
	} else if (page == "match") {
		int phase = snapshot.get("phase", 0);
		previous_phase = phase;
		if (phase == cosmic::Lobby) {
			button("Toggle Ready", "ready", Rect2(90, 742, 250, 52), true);
			button("Start Match", "start", Rect2(360, 742, 250, 52));
			button("Next Map", "next_map", Rect2(630, 742, 220, 52));
			button("Game Rules", "rules", Rect2(870, 742, 220, 52));
			button("Change Suit", "lobby_suit", Rect2(1110, 742, 230, 52));
			chat_edit = field("", "Lobby chat", Rect2(860, 620, 370, 44), 160);
			button("Send", "send_chat", Rect2(1240, 620, 100, 44));
		} else if (phase == cosmic::Playing) {
			button("USE [" + keycode_get_string(bindings["use"]) + "]", "use", Rect2(590, 790, 170, 52), true);
			button("REPORT [" + keycode_get_string(bindings["report"]) + "]", "report", Rect2(780, 790, 170, 52));
			button("MEETING", "meeting", Rect2(970, 790, 170, 52));
			button("MAP [" + keycode_get_string(bindings["map"]) + "]", "map_overlay", Rect2(1160, 790, 170, 52));
			if (int(snapshot.get("role", 0)) == cosmic::Infiltrator) {
				button("ELIMINATE [" + keycode_get_string(bindings["kill"]) + "]", "kill", Rect2(90, 790, 235, 52));
				button("SABOTAGE [" + keycode_get_string(bindings["sabotage"]) + "]", "sabotage", Rect2(345, 790, 225, 52));
			}
		} else if (phase == cosmic::Discussion || phase == cosmic::Voting) {
			Array players = snapshot.get("players", Array());
			for (int i = 0; i < players.size(); i++) {
				Dictionary p = players[i];
				int id = p.get("id", 0);
				if (bool(p.get("alive", false))) {
					button("Vote " + String(p.get("name", "")), "vote:" + itos(id), Rect2(90 + (i % 5) * 255, 235 + (i / 5) * 128, 232, 76));
				}
			}
			button("Skip Vote", "vote:-1", Rect2(90, 656, 232, 52));
			chat_edit = field("", "Meeting chat", Rect2(90, 742, 950, 50), 160);
			button("Send", "send_chat", Rect2(1060, 742, 260, 50));
		} else if (phase == cosmic::Results) {
			button("Return to Lobby", "rematch", Rect2(390, 660, 300, 58), true);
			button("Main Menu", "leave", Rect2(750, 660, 300, 58));
		}
		button("Leave Room", "leave", Rect2(1170, 28, 180, 42));
		return;
	} else if (page == "sabotage_menu") {
		button("Reactor Emergency", "sabotage:1", Rect2(300, 260, 840, 75), true);
		button("Blackout", "sabotage:2", Rect2(300, 365, 840, 75));
		button("Communications Disruption", "sabotage:3", Rect2(300, 470, 840, 75));
		button("Back to Mission", "back_match", Rect2(300, 620, 840, 54));
		return;
	} else if (page == "rules") {
		const char *rules[] = { "max_players", "infiltrators", "speed", "kill_cooldown", "tasks", "discussion", "voting", "mode", "anonymous", "public" };
		const char *labels[] = { "Maximum players", "Infiltrators", "Movement speed", "Elimination cooldown", "Assigned tasks", "Discussion seconds", "Voting seconds", "Game mode", "Anonymous voting", "Public lobby" };
		for (int i = 0; i < 10; i++) {
			button(String(labels[i]) + "   + / toggle", "rule:" + String(rules[i]), Rect2(90 + (i % 2) * 650, 210 + (i / 2) * 100, 600, 64));
		}
		button("Back to Lobby", "back_match", Rect2(90, 760, 600, 54), true);
		return;
	} else if (page == "task") {
		task_ui = memnew(CosmicTasks);
		task_ui->set_position(Vector2(260, 160));
		task_ui->set_size(Vector2(920, 615));
		widgets->add_child(task_ui);
		task_ui->set_puzzle(snapshot.get("puzzle", Dictionary()), task_title(Dictionary(snapshot.get("puzzle", Dictionary())).get("station", 0)), reduced_motion);
		task_ui->connect("step", callable_mp(this, &CosmicRuntime::task_step));
		task_ui->connect("close_requested", callable_mp(this, &CosmicRuntime::task_close));
		return;
	}
	button("Back", "main", Rect2(90, 810, 230, 48));
}

void CosmicRuntime::connect_online(const String &p_intent) {
	if (name_edit) {
		pilot = name_edit->get_text().strip_edges();
	}
	if (address_edit) {
		address = address_edit->get_text().strip_edges();
	}
	if (pilot.length() < 2 || pilot.length() > 20) {
		error = "Choose a pilot name of 2 to 20 characters.";
		error_clock = 8;
		return;
	}
	if (!IPAddress(address).is_valid()) {
		error = "Enter the IPv4 or IPv6 address of a running dedicated server.";
		error_clock = 8;
		return;
	}
	connect_intent = p_intent;
	if (connection.socket.is_valid() && !connection.failed && hello_sent && !connecting) {
		Dictionary packet;
		packet["op"] = p_intent;
		if (p_intent == "create") {
			packet["map"] = selected_map;
			packet["public"] = page != "join_page";
		}
		if (p_intent.begins_with("join:")) {
			packet["op"] = "join";
			packet["code"] = p_intent.trim_prefix("join:");
		}
		send(packet);
		return;
	}
	connection = CosmicWire();
	connection.socket.instantiate();
	if (connection.socket->connect_to_host(IPAddress(address), port) != OK) {
		error = "Could not connect to the dedicated server.";
		error_clock = 8;
		return;
	}
	connection.socket->set_no_delay(true);
	connecting = true;
	hello_sent = false;
	last_packet = age;
	offline = false;
	token = profile->get_value("network", "token_" + address + "_" + itos(port), "");
	save_profile();
}
void CosmicRuntime::start_practice(bool p_tutorial) {
	connection.close();
	offline = true;
	connecting = false;
	practice = cosmic::Match(uint32_t(OS::get_singleton()->get_ticks_msec()));
	practice.map = maps[selected_map].model;
	practice.settings.mode = mode;
	practice.settings.tasks = p_tutorial ? 1 : 5;
	practice.settings.discussion = 8;
	practice.settings.voting = 20;
	practice.add_player(1, ss(pilot));
	practice.action(1, "ready");
	const char *names[] = { "Orion", "Lyra", "Vega", "Atlas", "Nova", "Echo", "Sol" };
	for (int i = 2; i <= 8; i++) {
		practice.add_player(i, names[i - 2]);
		practice.player(i)->bot = true;
	}
	practice.start(1);
	if (p_tutorial) {
		// Training is an explicitly offline sandbox; the server never accepts role edits.
		for (auto &p : practice.players) {
			p.role = p.id == 8 ? cosmic::Infiltrator : cosmic::Crew;
		}
		tutorial_step = 0;
	} else {
		tutorial_step = -1;
	}
	my_id = 1;
	snapshot = cosmic_snapshot(practice, 1);
	snapshot["map"] = selected_map;
	snapshot["code"] = "OFFLINE";
	page = "match";
	previous_phase = -1;
	rendered_positions.clear();
	rebuild();
}
void CosmicRuntime::send(const Dictionary &p_packet) {
	if (connection.socket.is_valid() && !connection.failed) {
		connection.send(p_packet);
	}
}
void CosmicRuntime::action(const String &p_type, int p_target, float p_dx, float p_dy) {
	if (offline) {
		if (!practice.action(my_id, ss(p_type), p_target, p_dx, p_dy)) {
			error = gs(practice.error);
			error_clock = 4;
		}
		return;
	}
	Dictionary d;
	d["op"] = "action";
	d["type"] = p_type;
	d["target"] = p_target;
	d["dx"] = p_dx;
	d["dy"] = p_dy;
	send(d);
}
void CosmicRuntime::task_step(int value) {
	action("task_step", value);
}
void CosmicRuntime::task_close() {
	click("close_task");
}
Dictionary CosmicRuntime::self_view() const {
	Array players = snapshot.get("players", Array());
	for (int i = 0; i < players.size(); i++) {
		Dictionary p = players[i];
		if (int(p.get("id", 0)) == my_id) {
			return p;
		}
	}
	return Dictionary();
}
int CosmicRuntime::nearest_station() const {
	Dictionary self = self_view();
	Vector2 at(self.get("x", 0), self.get("y", 0));
	float best = 100;
	int selected = -1;
	Array assigned = snapshot.get("tasks", Array()), done = snapshot.get("done", Array());
	for (const auto &s : maps[selected_map].model.stations) {
		if (int(snapshot.get("role", 0)) == cosmic::Crew && (!has_value(assigned, s.id) || has_value(done, s.id))) {
			continue;
		}
		float distance = at.distance_to(Vector2(s.x, s.y));
		if (distance < best) {
			best = distance;
			selected = s.id;
		}
	}
	return selected;
}
int CosmicRuntime::nearest_player() const {
	Dictionary self = self_view();
	Vector2 at(self.get("x", 0), self.get("y", 0));
	float best = 80;
	int selected = -1;
	Array players = snapshot.get("players", Array());
	for (int i = 0; i < players.size(); i++) {
		Dictionary p = players[i];
		if (int(p.get("id", 0)) == my_id || !bool(p.get("alive", false))) {
			continue;
		}
		float d = at.distance_to(Vector2(p.get("x", 0), p.get("y", 0)));
		if (d < best) {
			best = d;
			selected = p.get("id", 0);
		}
	}
	return selected;
}
String CosmicRuntime::task_title(int p_station) const {
	if (p_station >= 0 && p_station < int(maps[selected_map].task_names.size()) && !maps[selected_map].task_names[p_station].is_empty()) {
		return maps[selected_map].task_names[p_station];
	}
	return "Station " + itos(p_station + 1);
}

void CosmicRuntime::click(String a) {
	error = String();
	sound("click");
	if (a == "exit") {
		save_profile();
		Stage::get_singleton()->quit();
		return;
	}
	if (a == "start_practice" || a == "tutorial") {
		start_practice(a == "tutorial");
		return;
	}
	if (a == "practice_mode") {
		mode = 1 - mode;
		rebuild();
		return;
	}
	if (a.begins_with("map:")) {
		selected_map = std::clamp(int(a.trim_prefix("map:").to_int()), 0, 3);
		rebuild();
		return;
	}
	if (a.begins_with("color:")) {
		if (name_edit) {
			pilot = name_edit->get_text();
		}
		color_index = std::clamp(int(a.trim_prefix("color:").to_int()), 0, 14);
		rebuild();
		return;
	}
	if (a == "save_pilot") {
		if (name_edit) {
			pilot = name_edit->get_text().strip_edges();
		}
		if (pilot.length() < 2 || pilot.length() > 20) {
			error = "Use a name of 2 to 20 characters.";
			error_clock = 6;
			return;
		}
		save_profile();
		page = "main";
		rebuild();
		return;
	}
	if (a == "volume_up" || a == "volume_down") {
		volume = std::clamp(volume + (a == "volume_up" ? .1f : -.1f), 0.f, 1.f);
		if (music) {
			music->set_volume_db(volume <= 0 ? -80 : 20 * std::log10(volume));
		}
		rebuild();
		return;
	}
	if (a == "motion") {
		reduced_motion = !reduced_motion;
		rebuild();
		return;
	}
	if (a == "contrast") {
		contrast = !contrast;
		rebuild();
		return;
	}
	if (a == "fullscreen") {
		fullscreen = !fullscreen;
		apply_settings();
		rebuild();
		return;
	}
	if (a == "resolution") {
		resolution_index = (resolution_index + 1) % 3;
		apply_settings();
		rebuild();
		return;
	}
	if (a == "fps_limit") {
		fps_limit = fps_limit >= 240 ? 30 : fps_limit == 30 ? 60
				: fps_limit == 60							? 120
															: 240;
		apply_settings();
		rebuild();
		return;
	}
	if (a == "vsync") {
		vsync = !vsync;
		apply_settings();
		rebuild();
		return;
	}
	if (a == "graphics") {
		graphics_quality = (graphics_quality + 1) % 3;
		rebuild();
		return;
	}
	if (a.begins_with("bind:")) {
		awaiting_binding = a.trim_prefix("bind:");
		rebuild();
		return;
	}
	if (a == "save_settings") {
		save_profile();
		page = "main";
		rebuild();
		return;
	}
	if (a == "connect_browse") {
		connect_online("list");
		return;
	}
	if (a == "quick") {
		connect_online("quick");
		return;
	}
	if (a == "create_public" || a == "create_private") {
		page = a == "create_private" ? "join_page" : "host_page";
		connect_online("create");
		return;
	}
	if (a == "join_code") {
		if (code_edit) {
			connect_online("join:" + code_edit->get_text().strip_edges().to_upper());
		}
		return;
	}
	if (a.begins_with("join:")) {
		connect_online(a);
		return;
	}
	if (a == "back_match") {
		page = "match";
		rebuild();
		return;
	}
	if (a == "lobby_suit") {
		color_index = (color_index + 1) % 15;
		Dictionary d;
		d["op"] = "cosmetic";
		d["color"] = color_index;
		send(d);
		save_profile();
		return;
	}
	if (a == "leave") {
		if (!offline) {
			leaving_room = true;
			Dictionary d;
			d["op"] = "leave";
			send(d);
		}
		offline = false;
		tutorial_step = -1;
		snapshot.clear();
		page = "main";
		rebuild();
		return;
	}
	if (a == "ready" || a == "start" || a == "meeting" || a == "report" || a == "rematch") {
		action(a);
		return;
	}
	if (a == "use") {
		if (int(snapshot.get("sabotage", 0)) != 0) {
			action("repair");
		} else {
			int station = nearest_station();
			if (station < 0) {
				error = "Move beside an unfinished task console.";
				error_clock = 4;
			} else {
				action("task_begin", station);
			}
		}
		return;
	}
	if (a == "kill") {
		action("kill", nearest_player());
		return;
	}
	if (a == "sabotage") {
		action("move", -1, 0, 0);
		page = "sabotage_menu";
		rebuild();
		return;
	}
	if (a.begins_with("sabotage:")) {
		action("sabotage", a.trim_prefix("sabotage:").to_int());
		page = "match";
		rebuild();
		return;
	}
	if (a == "vent") {
		int current = nearest_station();
		for (const auto &s : maps[selected_map].model.stations) {
			if (s.kind >= 18 && s.id != current) {
				action("vent", s.id);
				break;
			}
		}
		return;
	}
	if (a == "map_overlay") {
		show_map = !show_map;
		return;
	}
	if (a == "close_task") {
		action("task_cancel");
		page = "match";
		rebuild();
		return;
	}
	if (a.begins_with("step:")) {
		action("task_step", a.trim_prefix("step:").to_int());
		return;
	}
	if (a.begins_with("vote:")) {
		action("vote", a.trim_prefix("vote:").to_int());
		return;
	}
	if (a == "next_map") {
		if (offline) {
			error = "Choose a map before beginning practice.";
			error_clock = 5;
		} else {
			Dictionary d;
			d["op"] = "settings";
			d["map"] = (selected_map + 1) % 4;
			send(d);
		}
		return;
	}
	if (a.begins_with("rule:")) {
		String key = a.trim_prefix("rule:");
		Dictionary settings = snapshot.get("settings", Dictionary()), d;
		d["op"] = "settings";
		int current = settings.get(key, 0);
		int next = current + 1;
		if (key == "max_players") {
			next = current >= 15 ? 4 : current + 1;
		}
		if (key == "infiltrators") {
			next = current >= 3 ? 1 : current + 1;
		}
		if (key == "tasks") {
			next = current >= 20 ? 1 : current + 1;
		}
		if (key == "speed") {
			next = current >= 260 ? 90 : current + 10;
		}
		if (key == "kill_cooldown") {
			next = current >= 60 ? 10 : current + 5;
		}
		if (key == "discussion") {
			next = current >= 120 ? 0 : current + 5;
		}
		if (key == "voting") {
			next = current >= 180 ? 5 : current + 5;
		}
		if (key == "mode") {
			next = 1 - current;
		}
		if (key == "anonymous") {
			d[key] = !bool(settings.get(key, true));
		} else if (key == "public") {
			d[key] = !bool(snapshot.get("public", true));
		} else {
			d[key] = next;
		}
		send(d);
		return;
	}
	if (a == "send_chat") {
		if (chat_edit && !chat_edit->get_text().is_empty()) {
			if (offline) {
				error = "AI crew do not participate in text chat.";
				error_clock = 4;
			} else {
				Dictionary d;
				d["op"] = "chat";
				d["text"] = chat_edit->get_text();
				send(d);
				chat_edit->set_text("");
			}
		}
		return;
	}
	if (a == "main" && page == "splash" && !bool(profile->get_value("pilot", "introduced", false))) {
		page = "customize";
		profile->set_value("pilot", "introduced", true);
		rebuild();
		return;
	}
	page = a;
	rebuild();
}

void CosmicRuntime::receive(const Dictionary &d) {
	last_packet = age;
	String op = d.get("op", "");
	if (op == "welcome") {
		my_id = d.get("id", 0);
		token = d.get("token", "");
		connecting = false;
		if (bool(d.get("resumed", false))) {
			connect_intent = String();
		}
		profile->set_value("network", "token_" + address + "_" + itos(port), token);
		save_profile();
		if (!connect_intent.is_empty()) {
			Dictionary request;
			request["op"] = connect_intent;
			if (connect_intent == "create") {
				request["map"] = selected_map;
				request["public"] = page != "join_page";
			}
			if (connect_intent.begins_with("join:")) {
				request["op"] = "join";
				request["code"] = connect_intent.trim_prefix("join:");
			}
			send(request);
			connect_intent = String();
		}
	} else if (op == "error") {
		error = d.get("message", "Server rejected this action.");
		error_clock = 7;
	} else if (op == "rooms") {
		if (leaving_room) {
			leaving_room = false;
			snapshot.clear();
			page = "main";
			rebuild();
		}
		Array updated = d.get("rooms", Array());
		if (JSON::stringify(updated) != JSON::stringify(room_list)) {
			room_list = updated;
			if (page == "online" || page == "host_page" || page == "join_page") {
				rebuild();
			}
		}
	} else if (op == "state") {
		if (leaving_room) {
			return;
		}
		snapshot = d;
		selected_map = std::clamp(int(d.get("map", 0)), 0, 3);
		int phase = d.get("phase", 0);
		if (page != "task" && page != "rules" && page != "match" && page != "sabotage_menu") {
			page = "match";
			previous_phase = -1;
		}
		if (snapshot.has("puzzle") && page == "match") {
			page = "task";
			rebuild();
		} else if (!snapshot.has("puzzle") && page == "task") {
			page = "match";
			rebuild();
		}
		if (phase != previous_phase) {
			if (page != "rules") {
				page = "match";
				rebuild();
			}
			previous_phase = phase;
		}
	}
}

void CosmicRuntime::tick(float dt) {
	age += dt;
	if (dedicated) {
		server.tick(dt);
		return;
	}
	if (smoke) {
		return;
	}
	if (error_clock > 0) {
		error_clock -= dt;
		if (error_clock <= 0) {
			error = String();
		}
	}
	if (page == "splash" && age > 3.5) {
		click("main");
	}
	if (!capture_path.is_empty() && ++capture_frames == 100) {
		if (capture_page == "game" || capture_page == "task") {
			start_practice(false);
			if (capture_page == "task") {
				for (auto &p : practice.players) {
					p.bot = false;
					p.role = p.id == 8 ? cosmic::Infiltrator : cosmic::Crew;
				}
				auto *self = practice.player(my_id);
				self->tasks = { 0 };
				self->done.clear();
				const auto &station = practice.map.stations[0];
				self->x = station.x;
				self->y = station.y;
				practice.action(my_id, "task_begin", station.id);
			}
		} else {
			page = capture_page;
			rebuild();
		}
	}
	if (!capture_path.is_empty() && capture_frames == 120) {
		capture();
		return;
	}
	if (offline) {
		practice.tick(dt);
		snapshot = cosmic_snapshot(practice, my_id);
		snapshot["map"] = selected_map;
		snapshot["code"] = "OFFLINE";
		int phase = snapshot.get("phase", 0);
		if (snapshot.has("puzzle") && page == "match") {
			page = "task";
			rebuild();
		}
		if (!snapshot.has("puzzle") && page == "task") {
			page = "match";
			rebuild();
		}
		if (phase != previous_phase) {
			page = "match";
			rebuild();
			previous_phase = phase;
			if (phase == cosmic::Results) {
				matches_saved++;
				profile->set_value("stats", "matches", matches_saved);
				profile->set_value("stats", "xp", int(profile->get_value("stats", "xp", 0)) + 100);
				save_profile();
			}
		}
	} else if (connection.socket.is_valid() && !connection.failed) {
		connection.socket->poll();
		if (!hello_sent && connection.socket->get_status() == StreamPeerSocket::STATUS_CONNECTED) {
			Dictionary hello;
			hello["op"] = "hello";
			hello["name"] = pilot;
			hello["token"] = token;
			hello["color"] = color_index;
			send(hello);
			hello_sent = true;
		}
		std::vector<Dictionary> packets;
		connection.poll(packets);
		for (const auto &p : packets) {
			receive(p);
		}
		ping_clock += dt;
		if (ping_clock > 1) {
			Dictionary ping;
			ping["op"] = "ping";
			send(ping);
			ping_clock = 0;
		}
		if (age - last_packet > 10) {
			connection.close();
			error = "Connection lost. Reconnect to recover your reserved slot within 30 seconds.";
			error_clock = 12;
			connecting = false;
		}
		if (connection.failed) {
			error = "Dedicated server connection closed. Reconnect from Play Online.";
			error_clock = 12;
			connecting = false;
		}
	}
	if (page == "match" || page == "task" || page == "rules") {
		Vector2 move;
		bool typing = chat_edit && chat_edit->has_focus();
		if (page == "match" && !typing) {
			auto *in = Input::get_singleton();
			move.x = int(in->is_physical_key_pressed(bindings["right"]) || in->is_physical_key_pressed(Key::RIGHT)) - int(in->is_physical_key_pressed(bindings["left"]) || in->is_physical_key_pressed(Key::LEFT));
			move.y = int(in->is_physical_key_pressed(bindings["down"]) || in->is_physical_key_pressed(Key::DOWN)) - int(in->is_physical_key_pressed(bindings["up"]) || in->is_physical_key_pressed(Key::UP));
		}
		int current_phase = snapshot.get("phase", 0);
		send_clock += dt;
		if (send_clock >= .05 && (current_phase == cosmic::Lobby || current_phase == cosmic::Playing)) {
			action("move", -1, move.x, move.y);
			send_clock = 0;
		}
		Array players = snapshot.get("players", Array());
		for (int i = 0; i < players.size(); i++) {
			Dictionary p = players[i];
			int id = p.get("id", 0);
			Vector2 target(p.get("x", 0), p.get("y", 0));
			auto found = rendered_positions.find(id);
			if (found == rendered_positions.end() || found->second.distance_to(target) > 200) {
				rendered_positions[id] = target;
			} else {
				found->second = found->second.lerp(target, 1 - std::exp(-dt * 16));
			}
		}
		if (tutorial_step == 0 && move.length() > 0) {
			tutorial_step = 1;
		}
		if (tutorial_step == 1 && snapshot.has("puzzle")) {
			tutorial_step = 2;
		}
		Array done = snapshot.get("done", Array());
		if (tutorial_step == 2 && !done.is_empty()) {
			tutorial_step = 3;
			profile->set_value("pilot", "tutorial_tasks", true);
			save_profile();
		}
	}
	if (world_view && (page == "match" || page == "task" || page == "rules")) {
		int phase = snapshot.get("phase", 0);
		world_view->update_view("res://maps/" + String(map_files[selected_map]) + ".oscn", snapshot, my_id, color_index, reduced_motion, show_map, phase == cosmic::Lobby ? Vector2(745, 535) : Vector2(1368, 540));
	}
	if (task_ui && page == "task") {
		Dictionary puzzle = snapshot.get("puzzle", Dictionary());
		task_ui->set_puzzle(puzzle, task_title(puzzle.get("station", 0)), reduced_motion);
	}
	bool mission = offline || page == "match" || page == "task" || page == "rules" || page == "sabotage_menu";
	if (music && game_music != mission) {
		game_music = mission;
		Ref<AudioStream> track = ResourceLoader::load(game_music ? "res://assets/audio/game-loop.wav" : "res://assets/audio/menu-loop.wav");
		if (track.is_valid()) {
			music->set_stream(track);
			music->play();
		}
	}
	if (mission) {
		int phase = snapshot.get("phase", 0), finished = Array(snapshot.get("done", Array())).size(), emergency = snapshot.get("sabotage", 0);
		if (finished > sounded_tasks) {
			sound("task-success");
		}
		sounded_tasks = finished;
		if (emergency && emergency != sounded_sabotage) {
			sound("alarm");
		}
		sounded_sabotage = emergency;
		if (phase != sounded_phase) {
			if (phase == cosmic::Discussion) {
				sound("report");
			} else if (phase == cosmic::Voting) {
				sound("vote");
			} else if (phase == cosmic::Results) {
				String winner = snapshot.get("winner", "");
				bool won = (int(snapshot.get("role", 0)) == cosmic::Crew && winner == "Crew") || (int(snapshot.get("role", 0)) == cosmic::Infiltrator && winner == "Infiltrators");
				sound(won ? "victory" : "defeat");
			}
			sounded_phase = phase;
		}
	} else {
		sounded_phase = -1;
		sounded_tasks = 0;
		sounded_sabotage = 0;
	}
	if (music && !music->is_playing()) {
		music->play();
	}
	queue_redraw();
}

void CosmicRuntime::input(const Ref<InputEvent> &e) {
	if (!initialized || dedicated || smoke) {
		return;
	}
	Ref<InputEventKey> key = e;
	if (key.is_null() || !key->is_pressed() || key->is_echo()) {
		return;
	}
	if (chat_edit && chat_edit->has_focus()) {
		if (key->get_keycode() == Key::ENTER) {
			click("send_chat");
		}
		return;
	}
	Key code = key->get_physical_keycode();
	if (!awaiting_binding.is_empty()) {
		if (code != Key::ESCAPE && code != Key::NONE) {
			bindings[awaiting_binding] = code;
		}
		awaiting_binding = String();
		rebuild();
		return;
	}
	if (code == Key::ESCAPE) {
		if (page == "task") {
			click("close_task");
		} else if (page == "rules") {
			click("back_match");
		} else if (page == "match") {
			show_map = !show_map;
		} else {
			page = "main";
			rebuild();
		}
		return;
	}
	if (page == "match") {
		if (code == bindings["use"] || code == Key::SPACE) {
			click("use");
		}
		if (code == bindings["report"]) {
			click("report");
		}
		if (code == bindings["kill"]) {
			click("kill");
		}
		if (code == bindings["sabotage"]) {
			click("sabotage");
		}
		if (code == bindings["map"]) {
			click("map_overlay");
		}
		if (code == Key::V) {
			click("vent");
		}
	}
	if (page == "task") {
		int value = int(code) - int(Key::KEY_1);
		if (value >= 0 && value < 6) {
			action("task_step", value);
		}
	}
}

void CosmicRuntime::_notification(int what) {
	if (what == NOTIFICATION_ENTER_STAGE) {
		initialize();
	} else if (what == NOTIFICATION_FRAME && initialized) {
		tick(std::min(float(get_frame_delta()), .1f));
	} else if (what == NOTIFICATION_DRAW && !dedicated && !smoke && background.is_valid()) {
		draw_screen();
	} else if (what == NOTIFICATION_WM_CLOSE_REQUEST) {
		save_profile();
	}
}

void CosmicRuntime::text(Vector2 at, const String &value, int size, Color color) {
	Ref<Font> font = get_theme_default_font();
	if (font.is_valid()) {
		draw_string(font, at, value, HORIZONTAL_ALIGNMENT_LEFT, -1, size, color);
	}
}
void CosmicRuntime::panel(const Rect2 &rect, Color border, float alpha) {
	Ref<StyleBoxFlat> style;
	style.instantiate();
	style->set_bg_color(contrast ? Color(.01, .015, .035, 1) : Color(.025, .04, .1, alpha));
	style->set_border_color(contrast ? Color(.7, .85, 1) : border);
	style->set_border_width_all(contrast ? 2 : 1);
	style->set_corner_radius_all(14);
	draw_style_box(style, rect);
}
void CosmicRuntime::progress(const Rect2 &rect, float value, Color color) {
	draw_rect(rect, Color(.13, .17, .29));
	Rect2 fill = rect;
	fill.size.x *= std::clamp(value, 0.f, 1.f);
	draw_rect(fill, color);
}

void CosmicRuntime::draw_character(Vector2 at, Color color, float scale, bool alive, float stride) {
	if (scale > 1.5f && alive && pilot_portrait.is_valid()) {
		float portrait_scale = scale * .72f;
		draw_texture_rect(pilot_portrait, Rect2(at - Vector2(48, 93) * portrait_scale, Vector2(96, 112) * portrait_scale), false, color);
		return;
	}
	if (pilot_atlas.is_valid()) {
		float sprite_scale = scale * .72f;
		int frame = reduced_motion ? 0 : int(age * 8) % 8;
		int row = alive ? 7 : 6;
		draw_texture_rect_region(pilot_atlas, Rect2(at - Vector2(48, 93) * sprite_scale, Vector2(96, 112) * sprite_scale), Rect2(frame * 96, row * 112, 96, 112), color);
		return;
	}
	Color suit = color;
	if (!alive) {
		suit.a = .42;
	}
	auto rect = [&](float x, float y, float w, float h, Color c) { draw_rect(Rect2(at + Vector2(x, y) * scale, Vector2(w, h) * scale), c); };
	draw_circle(at + Vector2(0, 25) * scale, 22 * scale, Color(0, 0, 0, .2));
	float gait = alive && !reduced_motion ? std::sin(stride) * 3 : 0;
	rect(-15, 4 + gait, 11, 23, suit.darkened(.32));
	rect(4, 4 - gait, 11, 23, suit.darkened(.32));
	rect(-18, -30, 36, 39, suit);
	rect(-26, -24 - gait, 8, 29, suit.darkened(.15));
	rect(18, -24 + gait, 8, 29, suit.darkened(.15));
	rect(-13, -61, 26, 29, suit.lightened(.12));
	rect(-10, -55, 20, 12, Color(.02, .08, .16, suit.a));
	rect(-8, -54, 15, 3, Color(.51, .97, 1, suit.a));
	rect(-10, -23, 20, 13, suit.darkened(.5));
	rect(-7, -20, 5, 5, Color(.61, 1, 1, suit.a));
	rect(2, -20, 5, 2, Color(.61, 1, 1, suit.a));
	rect(-16, 5, 32, 4, Color(.12, .16, .28, suit.a));
}

void CosmicRuntime::draw_world(const Rect2 &viewport) {
	if (world_view && world_view->texture().is_valid()) {
		draw_texture_rect(world_view->texture(), viewport);
		return;
	}
	Dictionary self = self_view();
	Vector2 center(self.get("x", 1100), self.get("y", 750));
	float zoom = show_map ? .43f : .72f;
	Vector2 offset = viewport.get_center() - center * zoom;
	if (show_map) {
		offset = viewport.get_center() - Vector2(1100, 750) * zoom;
	}
	draw_rect(viewport, Color(.015, .025, .065));
	auto point = [&](float x, float y) { return Vector2(x, y) * zoom + offset; };
	for (size_t i = 0; i < maps[selected_map].rooms.size(); i++) {
		Rect2 room = maps[selected_map].rooms[i];
		Rect2 screen(room.position * zoom + offset, room.size * zoom);
		if (!viewport.intersects(screen)) {
			continue;
		}
		Rect2 clipped = viewport.intersection(screen);
		Color base = selected_map == 3 ? Color(.16, .075, .08) : selected_map == 1 ? Color(.085, .13, .16)
																				   : Color(.08, .065, .18);
		draw_rect(clipped, base);
		draw_rect(clipped, Color(.22, .38, .52), false, 2);
		for (float x = room.position.x + 30; x < room.get_end().x; x += 70) {
			Vector2 a = point(x, room.position.y + 5), b = point(x, room.get_end().y - 5);
			if (viewport.has_point(a) && viewport.has_point(b)) {
				draw_line(a, b, Color(.13, .18, .28), 1);
			}
		}
		if (screen.size.x > 110 && screen.size.y > 80 && viewport.has_point(screen.position + Vector2(14, 26))) {
			text(screen.position + Vector2(14, 26), maps[selected_map].room_names[i].to_upper(), show_map ? 12 : 15, Color(.49, .67, .82));
		}
	}
	Array tasks = snapshot.get("tasks", Array()), done = snapshot.get("done", Array());
	for (const auto &s : maps[selected_map].model.stations) {
		Vector2 at = point(s.x, s.y);
		if (!viewport.grow(-22).has_point(at)) {
			continue;
		}
		bool assigned = has_value(tasks, s.id) && !has_value(done, s.id);
		Color color = assigned ? mint : Color(.28, .37, .56);
		draw_circle(at, 17 * zoom, Color(color.r, color.g, color.b, .12));
		draw_rect(Rect2(at - Vector2(12, 10) * zoom, Vector2(24, 20) * zoom), color.darkened(.5));
		draw_line(at + Vector2(-9, -7) * zoom, at + Vector2(9, -7) * zoom, color, 3);
		if (assigned) {
			text(at + Vector2(-4, 5), "!", 16, mint);
		}
	}
	Vector2 emergency = point(maps[selected_map].model.spawn.x, maps[selected_map].model.spawn.y);
	if (viewport.has_point(emergency)) {
		draw_circle(emergency, 23 * zoom, Color(.9, .3, .5, .3));
		draw_circle(emergency, 11 * zoom, danger);
	}
	Array bodies = snapshot.get("bodies", Array());
	for (int i = 0; i < bodies.size(); i++) {
		Dictionary b = bodies[i];
		Vector2 at = point(b.get("x", 0), b.get("y", 0));
		if (viewport.grow(-20).has_point(at)) {
			draw_rect(Rect2(at - Vector2(18, 8), Vector2(36, 16)), player_color(b.get("id", 0)).darkened(.35));
			text(at + Vector2(-6, 5), "X", 16, danger);
		}
	}
	Array players = snapshot.get("players", Array());
	bool viewer_alive = self.get("alive", true);
	for (int i = 0; i < players.size(); i++) {
		Dictionary p = players[i];
		int id = p.get("id", 0);
		bool alive = p.get("alive", true);
		if (!alive && viewer_alive) {
			continue;
		}
		Vector2 pos = rendered_positions.count(id) ? rendered_positions[id] : Vector2(p.get("x", 0), p.get("y", 0));
		Vector2 at = pos * zoom + offset;
		if (!viewport.grow(-42).has_point(at)) {
			continue;
		}
		float distance = center.distance_to(pos);
		float visibility = int(snapshot.get("sabotage", 0)) == 2 ? 170 : 750;
		if (viewer_alive && distance > visibility && !show_map) {
			continue;
		}
		draw_character(at, player_color(id == my_id ? color_index : id), zoom * .8f, alive, float(age * 9 + id));
		text(at + Vector2(-28, -54) * zoom, String(p.get("name", "")), show_map ? 12 : 16, id == my_id ? mint : Color(.9, .92, 1));
	}
	if (int(snapshot.get("sabotage", 0)) != 0) {
		draw_rect(viewport, Color(.5, .02, .12, .12f + float(std::sin(age * 4) * .04)));
	}
}

void CosmicRuntime::draw_screen() {
	draw_texture_rect(background, Rect2(0, 0, 1440, 900));
	float motion = reduced_motion ? 0 : std::sin(age * .12) * 55;
	draw_texture_rect(glow, Rect2(540 + motion, 0, 1000, 900));
	for (int i = 0; i < 35 * (graphics_quality + 1); i++) {
		float x = float((i * 739 + 53) % 1440), y = float((i * 421 + 91) % 900);
		float alpha = .25f + float(std::sin((reduced_motion ? 0 : age * .4) + i)) * .12f;
		draw_circle(Vector2(x, y), i % 7 == 0 ? 1.8f : 1, Color(.65, .8, 1, alpha));
	}
	if (page == "splash") {
		if (logo.is_valid()) {
			draw_texture_rect(logo, Rect2(535, 165, 370, 370));
		}
		text(Vector2(535, 594), "POWERED BY UGN ENGINE", 27, Color(.8, .88, 1));
		text(Vector2(552, 633), "Universal Gaming Network", 20, Color(.54, .65, .81));
		return;
	}
	draw_line(Vector2(90, 99), Vector2(1350, 99), Color(.3, .35, .55), 1);
	text(Vector2(90, 59), "U G N   /   COSMIC DECEPTION", 21, Color(.91, .94, 1));
	String status = offline ? "OFFLINE PRACTICE" : connection.socket.is_valid() && !connection.failed && hello_sent ? "DEDICATED SERVER CONNECTED"
			: connecting																							? "CONNECTING..."
																													: "LOCAL PROFILE";
	text(Vector2(965, 59), status, 15, connecting ? violet : cyan);
	if (page == "main") {
		text(Vector2(92, 174), "A UNIVERSAL GAMING NETWORK ORIGINAL", 15, cyan);
		text(Vector2(88, 272), "COSMIC", 86, Color(.95, .94, 1));
		text(Vector2(88, 356), "DECEPTION", 68, Color(.74, .62, 1));
		text(Vector2(94, 391), "One crew. Four frontiers. Trust is a limited resource.", 18, Color(.59, .7, .85));
		panel(Rect2(635, 166, 690, 574), Color(.32, .25, .59), .72);
		for (int j = 0; j < 5; j++) {
			draw_arc(Vector2(980, 432), 150 + j * 34, .12f, 5.45f, 80, Color(.3, .47, .83, .13), 1.4);
		}
		draw_character(Vector2(990, 517), player_color(color_index), 4.1f, true, 0);
		text(Vector2(688, 651), "NEBULA VANGUARD", 20, cyan);
		text(Vector2(688, 685), "Your next assignment is waiting.", 18, Color(.62, .7, .86));
		text(Vector2(675, 786), "NATIVE UGN ENGINE  /  DEVELOPMENT BUILD", 14, Color(.5, .6, .76));
	} else if (page == "match") {
		int phase = snapshot.get("phase", 0);
		String code = snapshot.get("code", "OFFLINE");
		text(Vector2(90, 142), gs(maps[selected_map].model.name).to_upper() + "   /   " + code, 24, Color(.91, .94, 1));
		if (phase == cosmic::Playing) {
			draw_world(Rect2(36, 172, 1368, 540));
			panel(Rect2(60, 188, 290, 236), Color(.23, .4, .5), .92);
			String role = int(snapshot.get("role", 0)) == cosmic::Infiltrator ? "INFILTRATOR" : "CREW";
			text(Vector2(80, 219), role, 22, role == "CREW" ? mint : danger);
			text(Vector2(80, 250), bool(snapshot.get("alive", true)) ? "WASD / arrows to move" : "GHOST / continue your tasks", 16);
			Array tasks = snapshot.get("tasks", Array()), done = snapshot.get("done", Array());
			for (int i = 0; i < std::min(5, tasks.size()); i++) {
				int id = tasks[i];
				text(Vector2(80, 282 + i * 25), (has_value(done, id) ? "[+] " : "[ ] ") + task_title(id), 14, has_value(done, id) ? mint : Color(.83, .88, 1));
			}
			progress(Rect2(90, 747, 470, 8), snapshot.get("progress", 0), mint);
			text(Vector2(90, 735), "CREW OBJECTIVES  " + itos(int(float(snapshot.get("progress", 0)) * 100)) + "%", 16, mint);
			if (int(snapshot.get("role", 0)) == cosmic::Infiltrator) {
				text(Vector2(90, 771), "Elimination cooldown: " + itos(int(float(snapshot.get("cooldown", 0)))) + "s", 14, danger);
			}
			int sabotage = snapshot.get("sabotage", 0);
			if (sabotage) {
				text(Vector2(610, 747), "EMERGENCY  /  " + itos(int(float(snapshot.get("sabotage_timer", 0)))) + "s   USE A CONSOLE TO REPAIR", 18, danger);
			}
			if (tutorial_step >= 0) {
				String instructions[] = { "TRAINING: Move with WASD or the arrow keys.", "TRAINING: Walk to a marked task console and press E.", "TRAINING: Enter the displayed console sequence with 1-6.", "TRAINING: Task recorded. Use the central terminal to call a meeting, then vote." };
				panel(Rect2(390, 183, 930, 50), cyan, .96);
				text(Vector2(410, 216), instructions[std::min(tutorial_step, 3)], 17, cyan);
			}
		} else if (phase == cosmic::Lobby) {
			draw_world(Rect2(55, 172, 745, 535));
			panel(Rect2(835, 172, 510, 535));
			text(Vector2(860, 210), "WAITING LOBBY", 23, cyan);
			Array players = snapshot.get("players", Array());
			int capacity = Dictionary(snapshot.get("settings", Dictionary())).get("max_players", 15);
			text(Vector2(860, 246), itos(players.size()) + " / " + itos(capacity) + " pilots   |   Ready before starting", 16);
			for (int i = 0; i < players.size(); i++) {
				Dictionary p = players[i];
				text(Vector2(860, 280 + i * 20), String(p.get("name", "")) + (int(p.get("id", 0)) == int(snapshot.get("host", 0)) ? "  [HOST]" : "") + (bool(p.get("ready", false)) ? "  READY" : ""), 15, bool(p.get("ready", false)) ? mint : Color(.83, .88, 1));
			}
			Array chat = snapshot.get("chat", Array());
			for (int i = std::max(0, chat.size() - 2); i < chat.size(); i++) {
				Dictionary line = chat[i];
				text(Vector2(860, 592 + (i - std::max(0, chat.size() - 2)) * 20), String(line.get("name", "")) + ": " + String(line.get("text", "")), 14, cyan);
			}
			text(Vector2(90, 840), "Share invite code " + code + ". The dedicated server validates the match start.", 17, cyan);
		} else if (phase == cosmic::Discussion || phase == cosmic::Voting) {
			text(Vector2(90, 199), (phase == cosmic::Discussion ? "DISCUSSION" : "VOTE OR SKIP") + String("    ") + itos(int(float(snapshot.get("timer", 0)))) + "s", 28, phase == cosmic::Discussion ? cyan : mint);
			text(Vector2(360, 690), String(snapshot.get("message", "")), 17);
			Array chat = snapshot.get("chat", Array());
			for (int i = std::max(0, chat.size() - 4); i < chat.size(); i++) {
				Dictionary c = chat[i];
				text(Vector2(400, 590 + (i - std::max(0, chat.size() - 4)) * 25), String(c.get("name", "")) + ": " + String(c.get("text", "")), 16, Color(.7, .79, .92));
			}
		} else {
			text(Vector2(450, 330), String(snapshot.get("winner", "")) + " VICTORY", 52, mint);
			text(Vector2(450, 387), "The mission is over. Review the crew, then rematch.", 18);
			Array players = snapshot.get("players", Array());
			for (int i = 0; i < players.size(); i++) {
				Dictionary p = players[i];
				text(Vector2(390 + (i % 3) * 250, 445 + (i / 3) * 34), String(p.get("name", "")) + " / " + (int(p.get("role", 0)) == cosmic::Infiltrator ? "Infiltrator" : "Crew"), 16);
			}
		}
	} else if (page == "task" && !task_ui) {
		Dictionary puzzle = snapshot.get("puzzle", Dictionary());
		int station = puzzle.get("station", 0), kind = puzzle.get("kind", 0);
		panel(Rect2(260, 160, 920, 615), Color(.35, .42, .75));
		text(Vector2(330, 230), task_title(station).to_upper(), 32, cyan);
		text(Vector2(330, 275), "Console " + itos(station + 1) + "   /   Protocol " + itos(kind + 1) + "   /   Enter signals in order", 18);
		Array sequence = puzzle.get("sequence", Array());
		int index = puzzle.get("index", 0);
		String signals;
		for (int i = 0; i < sequence.size(); i++) {
			signals += (i < index ? "[+] " : itos(int(sequence[i]) + 1) + "   ");
		}
		text(Vector2(330, 350), signals, 34, mint);
		progress(Rect2(330, 386, 780, 8), sequence.is_empty() ? 0 : float(index) / sequence.size(), cyan);
		text(Vector2(330, 678), "Keyboard 1-6 or select a signal. A wrong signal resets this console.", 16);
	} else if (page == "rules") {
		text(Vector2(90, 159), "HOST RULES / CHANGES RESET READY STATUS", 25, cyan);
		Dictionary settings = snapshot.get("settings", Dictionary());
		text(Vector2(90, 735), "Players " + itos(settings.get("max_players", 15)) + " | Infiltrators " + itos(settings.get("infiltrators", 1)) + " | Tasks " + itos(settings.get("tasks", 5)) + " | Speed " + itos(settings.get("speed", 180)) + " | Cooldown " + itos(settings.get("kill_cooldown", 25)), 17);
	} else {
		String title = page.replace("_", " ").to_upper();
		text(Vector2(90, 160), title, 32, cyan);
		if (page == "online" || page == "host_page" || page == "join_page") {
			text(Vector2(90, 445), "PUBLIC LOBBIES ON THE CONNECTED SERVER", 18, cyan);
			text(Vector2(90, 782), "Run the dedicated server separately. Internet discovery and account services are not deployed.", 17);
		}
		if (page == "practice") {
			text(Vector2(90, 706), "Explore four native maps with AI-controlled crew. Bots navigate, work and vote.", 20);
			text(Vector2(90, 746), "Practice results and local experience save to your pilot profile.", 18);
		}
		if (page == "customize") {
			draw_character(Vector2(1000, 580), player_color(color_index), 5, true, 0);
			text(Vector2(90, 587), "Your two-arm exploration suit keeps a clear pilot silhouette.", 18);
		}
		if (page == "profile") {
			int xp = profile->get_value("stats", "xp", 0);
			text(Vector2(90, 250), pilot, 42);
			text(Vector2(90, 320), "Level " + itos(1 + xp / 500) + "   /   " + itos(xp) + " local XP", 26, mint);
			text(Vector2(90, 380), "Practice matches recorded: " + itos(matches_saved), 22);
			text(Vector2(90, 450), "Cloud accounts, recovery, daily challenges and online progression remain pending.", 19);
		}
		if (page == "friends") {
			text(Vector2(90, 250), "Invite pilots with your private room code.", 26, mint);
			text(Vector2(90, 314), "Friends, parties, requests, block lists and moderation require an account service.", 19);
			text(Vector2(90, 353), "That service has not been deployed in this development build.", 19);
		}
		if (page == "help") {
			const char *lines[] = { "CREW: Complete assigned consoles, repair emergencies, and identify infiltrators.", "INFILTRATORS: Blend in, trigger sabotage and eliminate isolated crew.", "MEETINGS: Report an incident with R, or use the central emergency terminal.", "VOTING: Discuss the evidence, then select a living pilot or skip. Ties eject nobody.", "GHOSTS: Eliminated crew can keep completing tasks. Living pilots cannot see ghosts.", "HIDE AND SEEK: Seekers are visible. Survive the timer or complete all tasks.", "MOVEMENT: WASD / arrows. E interacts or repairs. M opens the map overlay.", "ONLINE: Connect to a separately running dedicated server, then create or join a room." };
			for (int i = 0; i < 8; i++) {
				text(Vector2(90, 240 + i * 60), lines[i], 19);
			}
		}
		if (page == "credits") {
			text(Vector2(90, 245), "UNIVERSAL GAMING NETWORK", 34);
			text(Vector2(90, 310), "Created with UGN Engine / Orblit contributors. Original procedural visuals and audio.", 20);
			text(Vector2(90, 370), "Source and dependency notices are included in the distribution licenses folder.", 19);
			text(Vector2(90, 430), "Independent content. See ASSET_LICENSES.md for provenance and generation methods.", 19);
		}
	}
	text(Vector2(90, 880), "UGN: COSMIC DECEPTION   /   DEVELOPMENT BUILD   /   " + pilot, 13, Color(.44, .55, .73));
	if (!error.is_empty()) {
		panel(Rect2(70, 106, 1300, 48), danger, .98);
		text(Vector2(90, 138), error, 17, Color(1, .79, .81));
	}
}

void CosmicRuntime::capture() {
	Ref<Image> image = get_viewport()->get_texture()->get_image();
	if (image.is_null() || image->save_png(capture_path) != OK) {
		print_error("COSMIC_CAPTURE_FAILED");
		Stage::get_singleton()->quit(1);
		return;
	}
	print_line("COSMIC_CAPTURE_OK " + capture_path);
	Stage::get_singleton()->quit();
}

void CosmicRuntime::sound(const String &name) {
	if (!effects || volume <= 0) {
		return;
	}
	Ref<AudioStream> clip = ResourceLoader::load("res://assets/audio/" + name + ".wav");
	if (clip.is_valid()) {
		effects->set_stream(clip);
		effects->set_volume_db(20 * std::log10(volume));
		effects->play();
	}
}
