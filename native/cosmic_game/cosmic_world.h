#pragma once

#include "core/variant/dictionary.h"
#include "scene/planar/entity_planar.h"
#include "scene/resources/texture.h"

#include <map>
#include <vector>

class Label;
class Sprite2D;
class SubViewport;

// Renders authored native scenes in an isolated native viewport. The dedicated
// simulation owns movement and collisions; this class owns presentation only.
class CosmicWorld : public Entity {
	ORBLIT_CLASS(CosmicWorld, Entity);

	struct Actor {
		Entity2D *root = nullptr;
		Sprite2D *sprite = nullptr;
		Label *label = nullptr;
		Vector2 position;
		int direction = 0;
		bool alive = true;
	};
	SubViewport *viewport = nullptr;
	Entity2D *map_root = nullptr;
	Entity2D *actors_root = nullptr;
	Entity2D *indicators_root = nullptr;
	Sprite2D *backdrop = nullptr;
	Ref<Texture2D> atlas;
	Ref<Texture2D> task_icon;
	String active_path;
	std::map<int, Actor> actors;
	std::map<int, Sprite2D *> task_markers;
	std::map<int, Sprite2D *> bodies;
	std::vector<Rect2> floor_bounds;
	Rect2 map_bounds = Rect2(0, 0, 2200, 1500);
	double age = 0;
	bool load_map(const String &p_path);
	void scan_markers(Entity *p_entity);
	bool line_visible(Vector2 p_from, Vector2 p_to) const;
	Actor make_actor();

protected:
	static void register_members() {}

public:
	void initialize();
	void update_view(const String &p_map_path, const Dictionary &p_snapshot, int p_my_id, int p_color_index,
			bool p_reduced_motion, bool p_show_map, Vector2 p_size = Vector2(1368, 540));
	Ref<Texture2D> texture() const;
};
