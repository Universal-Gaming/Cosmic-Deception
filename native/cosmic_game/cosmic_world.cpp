#include "cosmic_world.h"

#include "core/io/resource_loader.h"
#include "scene/planar/line_planar.h"
#include "scene/planar/polygon_planar.h"
#include "scene/planar/sprite_planar.h"
#include "scene/resources/prefab.h"
#include "scene/resources/world_planar.h"
#include "scene/stage/viewport.h"
#include "scene/ui/label.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace {
Color suit_color(int p_index) {
	const Color colors[] = { Color(.2, .82, 1), Color(.73, .44, 1), Color(1, .52, .32), Color(.4, .95, .73),
		Color(1, .78, .3), Color(1, .43, .69), Color(.42, .6, 1), Color(.83, .91, 1), Color(.58, .89, .3),
		Color(.8, .56, .36), Color(.4, .87, .83), Color(.88, .4, .95), Color(.9, .86, .6), Color(.6, .66, .81), Color(1, .36, .35) };
	return colors[(p_index % 15 + 15) % 15];
}
bool includes(const Array &p_array, int p_id) {
	for (int i = 0; i < p_array.size(); ++i) {
		if (int(p_array[i]) == p_id) {
			return true;
		}
	}
	return false;
}
Vector2 position_of(const Dictionary &p_player, Vector2 p_default = Vector2(1100, 750)) {
	double x = p_player.get("x", p_default.x), y = p_player.get("y", p_default.y);
	return std::isfinite(x) && std::isfinite(y) ? Vector2(x, y) : p_default;
}
} // namespace

void CosmicWorld::initialize() {
	if (viewport) {
		return;
	}
	viewport = memnew(SubViewport);
	viewport->set_name("NativeMapViewport");
	viewport->set_size(Size2i(1368, 540));
	viewport->set_transparent_background(false);
	viewport->set_disable_input(true);
	viewport->set_update_mode(SubViewport::UPDATE_ALWAYS);
	viewport->set_clear_mode(SubViewport::CLEAR_MODE_ALWAYS);
	Ref<World2D> world;
	world.instantiate();
	viewport->set_world_2d(world);
	add_child(viewport);
	atlas = ResourceLoader::load("res://assets/characters/pilot-atlas.svg");
	task_icon = ResourceLoader::load("res://assets/icons/task.svg");
	backdrop = memnew(Sprite2D);
	backdrop->set_z_index(-20);
	backdrop->set_position(Vector2(1100, 750));
	backdrop->set_scale(Vector2(2200.0 / 1600, 1500.0 / 900));
	backdrop->set_modulate(Color(.5, .5, .65));
	viewport->add_child(backdrop);
	actors_root = memnew(Entity2D);
	actors_root->set_name("Pilots");
	actors_root->set_z_index(20);
	actors_root->set_y_sort_enabled(true);
	viewport->add_child(actors_root);
}

bool CosmicWorld::load_map(const String &p_path) {
	Ref<Prefab> scene = ResourceLoader::load(p_path);
	if (scene.is_null()) {
		return false;
	}
	Entity *instance = scene->instantiate();
	Entity2D *new_map = Object::cast_to<Entity2D>(instance);
	if (!new_map) {
		if (instance) {
			memdelete(instance);
		}
		return false;
	}
	if (map_root) {
		viewport->remove_child(map_root);
		map_root->queue_destroy();
	}
	if (indicators_root) {
		viewport->remove_child(indicators_root);
		indicators_root->queue_destroy();
	}
	map_root = new_map;
	viewport->add_child(map_root);
	map_bounds = map_root->get_meta("bounds", Rect2(0, 0, 2200, 1500));
	indicators_root = memnew(Entity2D);
	indicators_root->set_name("ObjectiveIndicators");
	indicators_root->set_z_index(12);
	viewport->add_child(indicators_root);
	floor_bounds.clear();
	task_markers.clear();
	bodies.clear();
	scan_markers(map_root);
	String slug = p_path.get_file().get_basename();
	Ref<Texture2D> art = ResourceLoader::load("res://assets/backgrounds/" + slug + ".svg");
	backdrop->set_texture(art);
	active_path = p_path;
	for (auto &entry : actors) {
		actors_root->remove_child(entry.second.root);
		entry.second.root->queue_destroy();
	}
	actors.clear();
	return true;
}

void CosmicWorld::scan_markers(Entity *p_entity) {
	auto *node = Object::cast_to<Entity2D>(p_entity);
	if (node && bool(node->get_meta("walkable", false))) {
		Rect2 rect = node->get_meta("rect", Rect2());
		auto *polygon = Object::cast_to<Polygon2D>(node);
		if (polygon && !polygon->get_polygon().is_empty()) {
			const Vector<Vector2> points = polygon->get_polygon();
			rect = Rect2(node->to_global(points[0]), Vector2());
			for (const Vector2 &point : points) {
				rect.expand_to(node->to_global(point));
			}
		} else {
			rect = node->get_global_transform().xform(rect);
		}
		floor_bounds.push_back(rect);
	}
	if (node && node->has_meta("station_id")) {
		int id = node->get_meta("station_id");
		auto *marker = memnew(Sprite2D);
		marker->set_texture(task_icon);
		marker->set_position(node->get_global_position() + Vector2(0, -43));
		marker->set_scale(Vector2(.4, .4));
		marker->set_modulate(Color(.35, .95, .79));
		indicators_root->add_child(marker);
		task_markers[id] = marker;
	}
	if (node && bool(node->get_meta("emergency", false))) {
		auto *ring = memnew(Line2D);
		Vector<Vector2> points;
		for (int i = 0; i < 32; ++i) {
			float angle = i / 32.0f * 6.28318530718f;
			points.push_back(Vector2(std::cos(angle), std::sin(angle)) * 26);
		}
		ring->set_points(points);
		ring->set_closed(true);
		ring->set_width(3);
		ring->set_default_color(Color(.97, .35, .48));
		ring->set_position(node->get_global_position());
		indicators_root->add_child(ring);
		auto *label = memnew(Label);
		label->set_text("!");
		label->set_position(node->get_global_position() + Vector2(-6, -17));
		label->add_theme_font_size_override("font_size", 25);
		label->add_theme_color_override("font_color", Color(1, .5, .6));
		indicators_root->add_child(label);
	}
	for (int i = 0; i < p_entity->get_child_count(); ++i) {
		scan_markers(p_entity->get_child(i));
	}
}

CosmicWorld::Actor CosmicWorld::make_actor() {
	Actor actor;
	actor.root = memnew(Entity2D);
	actors_root->add_child(actor.root);
	auto *shadow = memnew(Polygon2D);
	Vector<Vector2> points;
	for (int i = 0; i < 24; ++i) {
		float angle = i / 24.0f * 6.28318530718f;
		points.push_back(Vector2(std::cos(angle) * 20, std::sin(angle) * 7));
	}
	shadow->set_polygon(points);
	shadow->set_color(Color(0, 0, 0, .3));
	actor.root->add_child(shadow);
	actor.sprite = memnew(Sprite2D);
	actor.sprite->set_texture(atlas);
	actor.sprite->set_hframes(8);
	actor.sprite->set_vframes(8);
	actor.sprite->set_offset(Vector2(0, -37));
	actor.sprite->set_scale(Vector2(.65, .65));
	actor.root->add_child(actor.sprite);
	actor.label = memnew(Label);
	actor.label->set_position(Vector2(-90, -77));
	actor.label->set_size(Vector2(180, 28));
	actor.label->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
	actor.label->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
	actor.label->add_theme_font_size_override("font_size", 17);
	actor.label->add_theme_color_override("font_shadow_color", Color(.02, .03, .08, .95));
	actor.label->add_theme_constant_override("shadow_offset_x", 1);
	actor.label->add_theme_constant_override("shadow_offset_y", 2);
	actor.root->add_child(actor.label);
	return actor;
}

bool CosmicWorld::line_visible(Vector2 p_from, Vector2 p_to) const {
	// Presentation culling only; authoritative actions use the model's exact
	// segment/rectangle-union test. Native walls/decor remain rendered intact.
	int steps = std::max(1, int(p_from.distance_to(p_to) / 12));
	for (int i = 0; i <= steps; ++i) {
		Vector2 p = p_from.lerp(p_to, float(i) / steps);
		bool inside = false;
		for (const Rect2 &rect : floor_bounds) {
			if (rect.has_point(p)) {
				inside = true;
				break;
			}
		}
		if (!inside) {
			return false;
		}
	}
	return true;
}

void CosmicWorld::update_view(const String &p_map_path, const Dictionary &snapshot, int p_my_id, int p_color_index,
		bool reduced_motion, bool show_map, Vector2 size) {
	initialize();
	if (p_map_path != active_path && !load_map(p_map_path)) {
		return;
	}
	if (!std::isfinite(size.x) || !std::isfinite(size.y) || size.x < 32 || size.y < 32 || size.x > 4096 || size.y > 4096) {
		return;
	}
	Size2i pixels(int(size.x), int(size.y));
	if (viewport->get_size() != pixels) {
		viewport->set_size(pixels);
	}
	float dt = std::clamp(float(get_frame_delta()), 0.0f, .1f);
	age += dt;
	Array players = snapshot.get("players", Array());
	Dictionary self;
	for (int i = 0; i < players.size(); ++i) {
		if (players[i].get_type() != Variant::DICTIONARY) {
			continue;
		}
		Dictionary player = players[i];
		if (int(player.get("id", 0)) == p_my_id) {
			self = player;
			break;
		}
	}
	Vector2 center = position_of(self, map_bounds.get_center());
	bool viewer_alive = self.get("alive", true);
	int phase = snapshot.get("phase", 0);
	float visibility = int(snapshot.get("sabotage", 0)) == 2 ? 170 : 750;
	Dictionary settings = snapshot.get("settings", Dictionary());
	int mode = settings.get("mode", 0);
	std::set<int> retained;
	for (int i = 0; i < players.size(); ++i) {
		if (players[i].get_type() != Variant::DICTIONARY) {
			continue;
		}
		Dictionary player = players[i];
		int id = player.get("id", 0);
		if (id <= 0) {
			continue;
		}
		retained.insert(id);
		// Hidden roster entries intentionally omit coordinates and life state.
		// Retain a dormant actor for interpolation after it becomes observable,
		// without inventing a position or revealing its last known location.
		if (!bool(player.get("visible", true)) || !player.has("x") || !player.has("y")) {
			auto hidden = actors.find(id);
			if (hidden != actors.end()) {
				hidden->second.root->set_visible(false);
			}
			continue;
		}
		if (!actors.count(id)) {
			actors[id] = make_actor();
			actors[id].position = position_of(player);
		}
		Actor &actor = actors[id];
		Vector2 target = position_of(player, actor.position);
		Vector2 delta = target - actor.position;
		bool moving = delta.length() > .8f;
		if (moving) {
			if (std::abs(delta.x) > std::abs(delta.y)) {
				actor.direction = delta.x > 0 ? 2 : 1;
			} else {
				actor.direction = delta.y > 0 ? 0 : 3;
			}
		}
		if (delta.length() > 200 || reduced_motion) {
			actor.position = target;
		} else {
			actor.position = actor.position.lerp(target, 1 - std::exp(-dt * 16));
		}
		actor.root->set_position(actor.position);
		bool alive = player.get("alive", true);
		actor.alive = alive;
		bool visible = (alive || !viewer_alive) && (phase == 0 || id == p_my_id || !viewer_alive || (center.distance_to(target) <= visibility && line_visible(center, target)));
		actor.root->set_visible(visible);
		int row = !alive ? 6 : moving && !reduced_motion ? actor.direction
														 : 7;
		int frame = reduced_motion ? 0 : int(age * (moving ? 10 : 5)) % 8;
		actor.sprite->set_frame_coords(Vector2i(frame, row));
		Color tint = suit_color(player.get("color", id == p_my_id ? p_color_index : id));
		if (!alive) {
			tint.a = .7;
		}
		actor.sprite->set_modulate(tint);
		String name = String(player.get("name", "Pilot")) + " #" + itos(id);
		if (phase == 0 && bool(player.get("ready", false))) {
			name += " [READY]";
		}
		if (mode == 1 && int(player.get("role", -1)) == 1) {
			name += " [SEEKER]";
		} else if (id == int(snapshot.get("host", 0)) && phase == 0) {
			name += " [HOST]";
		}
		actor.label->set_text(name);
		actor.label->add_theme_color_override("font_color", id == p_my_id ? Color(.35, .95, .79) : Color(.9, .95, 1));
	}
	for (auto it = actors.begin(); it != actors.end();) {
		if (!retained.count(it->first)) {
			actors_root->remove_child(it->second.root);
			it->second.root->queue_destroy();
			it = actors.erase(it);
		} else {
			++it;
		}
	}
	Array assigned = snapshot.get("tasks", Array()), completed = snapshot.get("done", Array());
	for (auto &entry : task_markers) {
		bool visible = phase == 1 && includes(assigned, entry.first) && !includes(completed, entry.first);
		entry.second->set_visible(visible);
		entry.second->set_modulate(Color(.35, .95, .79, reduced_motion ? 1 : .75 + .25 * std::sin(age * 3)));
	}
	Array incidents = snapshot.get("bodies", Array());
	retained.clear();
	for (int i = 0; i < incidents.size(); ++i) {
		if (incidents[i].get_type() != Variant::DICTIONARY) {
			continue;
		}
		Dictionary incident = incidents[i];
		int id = incident.get("id", 0);
		if (id <= 0) {
			continue;
		}
		retained.insert(id);
		if (!bodies.count(id)) {
			auto *body = memnew(Sprite2D);
			body->set_texture(atlas);
			body->set_hframes(8);
			body->set_vframes(8);
			body->set_frame_coords(Vector2i(7, 5));
			body->set_offset(Vector2(0, -37));
			body->set_scale(Vector2(.65, .65));
			body->set_modulate(suit_color(incident.get("color", id)));
			indicators_root->add_child(body);
			bodies[id] = body;
		}
		Vector2 target = position_of(incident);
		bodies[id]->set_position(target);
		bodies[id]->set_visible(!viewer_alive || (center.distance_to(target) <= visibility && line_visible(center, target)));
	}
	for (auto it = bodies.begin(); it != bodies.end();) {
		if (!retained.count(it->first)) {
			indicators_root->remove_child(it->second);
			it->second->queue_destroy();
			it = bodies.erase(it);
		} else {
			++it;
		}
	}
	if (actors.count(p_my_id)) {
		center = actors[p_my_id].position;
	}
	float zoom = .82f;
	if (show_map) {
		zoom = std::min(size.x / (map_bounds.size.x + 160), size.y / (map_bounds.size.y + 120));
		center = map_bounds.get_center();
	}
	Vector2 offset = size * .5f - center * zoom;
	viewport->set_canvas_transform(Transform2D(zoom, 0, 0, zoom, offset.x, offset.y));
	map_root->set_modulate(int(snapshot.get("sabotage", 0)) == 2 ? Color(.38, .43, .6) : Color(1, 1, 1));
}

Ref<Texture2D> CosmicWorld::texture() const {
	return viewport ? Ref<Texture2D>(viewport->get_texture()) : Ref<Texture2D>();
}
