#include "cosmic_model.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace cosmic {
namespace {
float distance(float ax, float ay, float bx, float by) {
	return std::hypot(ax - bx, ay - by);
}
bool has(const std::vector<int> &v, int n) {
	return std::find(v.begin(), v.end(), n) != v.end();
}
bool finite(float f) {
	return std::isfinite(f);
}
constexpr float PLAYER_RADIUS = 9;
constexpr float STATION_DISTANCE = 95;
constexpr float REPORT_DISTANCE = 115;
constexpr float RECONNECT_GRACE = 30;
Point spawn_for(const Map &map, std::size_t index) {
	return map.spawns.empty() ? map.spawn : map.spawns[index % map.spawns.size()];
}
} // namespace

bool Rect::contains(float px, float py) const {
	return finite(px) && finite(py) && finite(x) && finite(y) && finite(w) && finite(h) &&
			w > 0 && h > 0 && px >= x && py >= y && px <= x + w && py <= y + h;
}
Match::Match(std::uint32_t seed) : random(seed) {}
void Match::set_seed(std::uint32_t seed) {
	random.seed(seed);
}
void Match::set_entropy(const std::vector<std::uint32_t> &words) {
	if (words.empty()) {
		return;
	}
	std::seed_seq sequence(words.begin(), words.end());
	random.seed(sequence);
}
bool Match::reject(const std::string &reason) {
	error = reason;
	return false;
}
Player *Match::player(int id) {
	for (auto &p : players) {
		if (p.id == id) {
			return &p;
		}
	}
	return nullptr;
}
const Player *Match::player(int id) const {
	for (const auto &p : players) {
		if (p.id == id) {
			return &p;
		}
	}
	return nullptr;
}
bool Match::walkable(float x, float y, float radius) const {
	// Check the footprint against the union, allowing adjacent corridor rectangles.
	const Point offsets[] = { { 0, 0 }, { -radius, 0 }, { radius, 0 }, { 0, -radius }, { 0, radius },
		{ -radius * .7071f, -radius * .7071f }, { radius * .7071f, -radius * .7071f },
		{ -radius * .7071f, radius * .7071f }, { radius * .7071f, radius * .7071f } };
	for (Point offset : offsets) {
		bool inside = false;
		for (const auto &r : map.walkable) {
			if (r.contains(x + offset.x, y + offset.y)) {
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
bool Match::clear_path(Point from, Point to, float radius) const {
	if (!finite(from.x) || !finite(from.y) || !finite(to.x) || !finite(to.y)) {
		return false;
	}
	const Point offsets[] = { { 0, 0 }, { -radius, 0 }, { radius, 0 }, { 0, -radius }, { 0, radius },
		{ -radius * .7071f, -radius * .7071f }, { radius * .7071f, -radius * .7071f },
		{ -radius * .7071f, radius * .7071f }, { radius * .7071f, radius * .7071f } };
	for (Point offset : offsets) {
		std::vector<std::pair<double, double>> intervals;
		for (const Rect &r : map.walkable) {
			if (!(r.w > 0 && r.h > 0)) {
				continue;
			}
			double lo = 0, hi = 1;
			bool intersects = true;
			for (int axis = 0; axis < 2; ++axis) {
				double a = axis == 0 ? from.x + offset.x : from.y + offset.y;
				double delta = axis == 0 ? double(to.x) - from.x : double(to.y) - from.y;
				double minimum = axis == 0 ? r.x : r.y, maximum = minimum + (axis == 0 ? r.w : r.h);
				if (std::abs(delta) < 1e-12) {
					if (a < minimum || a > maximum) {
						intersects = false;
					}
				} else {
					double entry = (minimum - a) / delta, exit = (maximum - a) / delta;
					if (entry > exit) {
						std::swap(entry, exit);
					}
					lo = std::max(lo, entry);
					hi = std::min(hi, exit);
					if (lo > hi) {
						intersects = false;
					}
				}
			}
			if (intersects) {
				intervals.push_back({ lo, hi });
			}
		}
		std::sort(intervals.begin(), intervals.end());
		double covered = 0;
		for (const auto &interval : intervals) {
			if (interval.first > covered + 1e-8) {
				return false;
			}
			covered = std::max(covered, interval.second);
			if (covered >= 1) {
				break;
			}
		}
		if (covered < 1) {
			return false;
		}
	}
	return true;
}
Point Match::waypoint(Point from, Point to) const {
	if (clear_path(from, to, PLAYER_RADIUS)) {
		return to;
	}
	const int count = static_cast<int>(map.walkable.size());
	std::vector<int> queue, previous(count, -2);
	for (int i = 0; i < count; ++i) {
		if (map.walkable[i].contains(from)) {
			previous[i] = -1;
			queue.push_back(i);
		}
	}
	int goal = -1;
	for (std::size_t head = 0; head < queue.size(); ++head) {
		int current = queue[head];
		if (map.walkable[current].contains(to)) {
			goal = current;
			break;
		}
		const Rect &a = map.walkable[current];
		for (int next = 0; next < count; ++next) {
			if (previous[next] != -2) {
				continue;
			}
			const Rect &b = map.walkable[next];
			float left = std::max(a.x, b.x), right = std::min(a.x + a.w, b.x + b.w);
			float top = std::max(a.y, b.y), bottom = std::min(a.y + a.h, b.y + b.h);
			if (right < left || bottom < top || (right - left < PLAYER_RADIUS * 2 && bottom - top < PLAYER_RADIUS * 2)) {
				continue;
			}
			previous[next] = current;
			queue.push_back(next);
		}
	}
	if (goal < 0) {
		return from;
	}
	std::vector<int> path;
	for (int i = goal; i >= 0; i = previous[i]) {
		path.push_back(i);
	}
	std::reverse(path.begin(), path.end());
	for (std::size_t i = 1; i < path.size(); ++i) {
		const Rect &a = map.walkable[path[i - 1]], &b = map.walkable[path[i]];
		Point crossing{ (std::max(a.x, b.x) + std::min(a.x + a.w, b.x + b.w)) * .5f,
			(std::max(a.y, b.y) + std::min(a.y + a.h, b.y + b.h)) * .5f };
		if (distance(from.x, from.y, crossing.x, crossing.y) > 12) {
			return crossing;
		}
	}
	return to;
}
const Station *Match::station(int id) const {
	for (const auto &s : map.stations) {
		if (s.id == id) {
			return &s;
		}
	}
	return nullptr;
}
const Station *Match::nearest_station(const Player &p, bool passage) const {
	const Station *closest = nullptr;
	float best = STATION_DISTANCE;
	for (const auto &s : map.stations) {
		if (passage && s.kind < 18) {
			continue;
		}
		float d = distance(p.x, p.y, s.x, s.y);
		if (d <= best && clear_path({ p.x, p.y }, { s.x, s.y })) {
			closest = &s;
			best = d;
		}
	}
	return closest;
}
bool Match::add_player(int id, const std::string &name) {
	if (id <= 0) {
		return reject("Invalid player identity.");
	}
	if (auto *existing = player(id)) {
		if (existing->connected) {
			return reject("Player is already connected.");
		}
		if (!disconnected.count(id) || disconnected[id] >= RECONNECT_GRACE) {
			return reject("The reconnection window has expired.");
		}
		existing->connected = true;
		disconnected.erase(id);
		message = existing->name + " reconnected.";
		return true;
	}
	if (phase != Lobby) {
		return reject("This match has already started.");
	}
	if (settings.max_players < 4 || settings.max_players > 15 || players.size() >= static_cast<std::size_t>(settings.max_players)) {
		return reject("This room is full or has invalid capacity.");
	}
	if (name.empty() || name.size() > 24) {
		return reject("Use a name of 1 to 24 characters.");
	}
	for (unsigned char c : name) {
		if (c < 32 || c == 127) {
			return reject("Player names cannot contain control characters.");
		}
	}
	Player p;
	p.id = id;
	p.name = name;
	Point spawn = spawn_for(map, players.size());
	p.x = spawn.x;
	p.y = spawn.y;
	players.push_back(p);
	if (!host) {
		host = id;
	}
	message = name + " joined.";
	return true;
}
bool Match::remove_player(int id) {
	auto *p = player(id);
	if (!p || !p->connected) {
		return reject("Player is not connected.");
	}
	if (phase == Lobby || phase == Results) {
		players.erase(std::remove_if(players.begin(), players.end(), [id](const Player &p) { return p.id == id; }), players.end());
		disconnected.erase(id);
	} else {
		p->connected = false;
		p->ready = false;
		disconnected[id] = 0;
	}
	intents.erase(id);
	puzzles.erase(id);
	if (host == id) {
		host = 0;
		for (const auto &other : players) {
			if (other.connected) {
				host = other.id;
				break;
			}
		}
	}
	message = "Player disconnected; active match slots remain reserved for 30 seconds.";
	return true;
}
bool Match::start(int id) {
	if (phase != Lobby || id != host || !player(id) || !player(id)->connected) {
		return reject("Only the connected room host can start a waiting match.");
	}
	if (players.size() < 4 || players.size() > 15 || players.size() > static_cast<std::size_t>(settings.max_players)) {
		return reject("A match requires 4 to 15 players within room capacity.");
	}
	if (settings.max_players < 4 || settings.max_players > 15 || settings.infiltrators < 1 ||
			settings.infiltrators * 2 >= static_cast<int>(players.size()) || settings.tasks < 0 || settings.tasks > 20 ||
			!finite(settings.speed) || settings.speed < 60 || settings.speed > 360 ||
			!finite(settings.kill_cooldown) || settings.kill_cooldown < 5 || settings.kill_cooldown > 120 ||
			!finite(settings.kill_distance) || settings.kill_distance < 20 || settings.kill_distance > 110 ||
			!finite(settings.discussion) || settings.discussion < 0 || settings.discussion > 180 ||
			!finite(settings.voting) || settings.voting < 5 || settings.voting > 180 || settings.mode < 0 || settings.mode > 1) {
		return reject("Invalid match settings.");
	}
	if (!walkable(map.spawn.x, map.spawn.y, PLAYER_RADIUS) || map.stations.empty()) {
		return reject("The map has no valid spawn or task stations.");
	}
	for (Point spawn : map.spawns) {
		if (!walkable(spawn.x, spawn.y, PLAYER_RADIUS)) {
			return reject("The map contains an obstructed player spawn.");
		}
	}
	std::set<int> ids;
	for (const auto &s : map.stations) {
		if (!ids.insert(s.id).second || s.kind < 0 || s.kind > 19 || !walkable(s.x, s.y)) {
			return reject("The map contains an invalid or duplicate task station.");
		}
	}
	for (const auto &p : players) {
		if (!p.connected || (!p.ready && !p.bot)) {
			return reject("All players must be connected and ready.");
		}
	}
	std::vector<int> order;
	for (const auto &p : players) {
		order.push_back(p.id);
	}
	std::shuffle(order.begin(), order.end(), random);
	std::size_t spawn_index = 0;
	for (auto &p : players) {
		p.alive = true;
		p.role = Crew;
		p.vote = -2;
		p.tasks.clear();
		p.done.clear();
		Point spawn = spawn_for(map, spawn_index++);
		p.x = spawn.x;
		p.y = spawn.y;
		p.cooldown = settings.mode == 1 ? 10.0f : settings.kill_cooldown;
		if (std::find(order.begin(), order.begin() + settings.infiltrators, p.id) != order.begin() + settings.infiltrators) {
			p.role = Infiltrator;
		}
		if (p.role == Crew) {
			std::vector<int> assignments;
			for (const auto &s : map.stations) {
				assignments.push_back(s.id);
			}
			std::shuffle(assignments.begin(), assignments.end(), random);
			assignments.resize(std::min(assignments.size(), static_cast<std::size_t>(settings.tasks)));
			p.tasks = assignments;
		}
		emergencies[p.id] = 1;
	}
	phase = Playing;
	timer = settings.mode == 1 ? 180.0f : 0;
	sabotage = 0;
	sabotage_timer = 0;
	sabotage_cooldown = 10;
	seek_elapsed = 0;
	bodies.clear();
	puzzles.clear();
	intents.clear();
	disconnected.clear();
	vent_cooldowns.clear();
	repairers.clear();
	winner.clear();
	message = settings.mode == 1 ? "Seekers are revealed. Survive for three minutes or finish tasks." : "Complete your objectives. Trust carefully.";
	return true;
}
void Match::finish(const std::string &result) {
	phase = Results;
	winner = result;
	timer = 0;
	sabotage = 0;
	sabotage_timer = 0;
	puzzles.clear();
	intents.clear();
	message = result + " victory.";
}
float Match::task_progress() const {
	int total = 0, complete = 0;
	for (const auto &p : players) {
		if (p.role == Crew) {
			total += static_cast<int>(p.tasks.size());
			complete += static_cast<int>(p.done.size());
		}
	}
	return total > 0 ? static_cast<float>(complete) / total : 0;
}
void Match::check_victory() {
	if (phase != Playing && phase != Discussion && phase != Voting) {
		return;
	}
	int crew = 0, infiltrators = 0;
	for (const auto &p : players) {
		if (p.alive) {
			if (p.role == Crew) {
				++crew;
			} else {
				++infiltrators;
			}
		}
	}
	if (!infiltrators) {
		finish("Crew");
	} else if (!crew || (settings.mode == 0 && infiltrators >= crew)) {
		finish("Infiltrators");
	} else if (task_progress() >= 1) {
		finish("Crew");
	} else if (settings.mode == 1 && timer <= 0) {
		finish("Crew");
	}
}
void Match::move_player(Player &p, float dt) {
	if (!p.connected || !intents.count(p.id)) {
		return;
	}
	Point direction = intents[p.id];
	float speed = settings.speed;
	if (!p.alive) {
		speed *= 1.15f;
	}
	if (settings.mode == 1 && p.role == Infiltrator) {
		speed *= 1.08f;
	}
	// Small substeps and footprint tests prevent moving through narrow walls.
	float dx = direction.x * speed * dt, dy = direction.y * speed * dt;
	if (clear_path({ p.x, p.y }, { p.x + dx, p.y }, p.alive ? PLAYER_RADIUS : 0)) {
		p.x += dx;
	}
	if (clear_path({ p.x, p.y }, { p.x, p.y + dy }, p.alive ? PLAYER_RADIUS : 0)) {
		p.y += dy;
	}
	if (puzzles.count(p.id)) {
		const auto *s = station(puzzles[p.id].station);
		if (!s || distance(p.x, p.y, s->x, s->y) > STATION_DISTANCE) {
			puzzles.erase(p.id);
		}
	}
}
void Match::begin_meeting() {
	phase = settings.discussion > 0 ? Discussion : Voting;
	timer = settings.discussion > 0 ? settings.discussion : settings.voting;
	puzzles.clear();
	intents.clear();
	std::size_t spawn_index = 0;
	for (auto &p : players) {
		p.vote = -2;
		Point spawn = spawn_for(map, spawn_index++);
		p.x = spawn.x;
		p.y = spawn.y;
	}
	for (auto &b : bodies) {
		b.reported = true;
	}
	message = "Discuss the evidence, then vote or skip.";
}
void Match::resolve_votes() {
	std::map<int, int> tally;
	for (const auto &p : players) {
		if (p.alive && p.connected && p.vote >= -1) {
			++tally[p.vote];
		}
	}
	int best = 0, candidate = -1;
	bool tie = false;
	for (const auto &entry : tally) {
		if (entry.second > best) {
			best = entry.second;
			candidate = entry.first;
			tie = false;
		} else if (entry.second == best) {
			tie = true;
		}
	}
	if (!tie && candidate >= 0 && player(candidate)) {
		player(candidate)->alive = false;
		message = player(candidate)->name + " was ejected.";
	} else {
		message = "No one was ejected: tied vote or skip.";
	}
	phase = Playing;
	timer = settings.mode == 1 ? timer : 0;
	bodies.clear();
	puzzles.clear();
	intents.clear();
	std::size_t spawn_index = 0;
	for (auto &p : players) {
		Point spawn = spawn_for(map, spawn_index++);
		p.x = spawn.x;
		p.y = spawn.y;
		p.cooldown = std::max(p.cooldown, 10.0f);
	}
	check_victory();
}
Puzzle Match::make_puzzle(const Station &s) {
	Puzzle puzzle;
	puzzle.station = s.id;
	puzzle.kind = s.kind;
	const int count = 4 + s.kind / 5;
	for (int i = 0; i < count; ++i) {
		int value = 0;
		switch (s.kind % 5) {
			case 0:
				value = i % 6;
				break; // Route a shuffled set of circuits.
			case 1:
				value = static_cast<int>(random() % 6);
				break; // Calibration targets.
			case 2:
				value = static_cast<int>(random() % 2);
				break; // Binary switches.
			case 3:
				value = (i + s.kind) % 6;
				break; // Increasing phase sequence.
			case 4:
				value = 5 - (i % 6);
				break; // Cargo ordering.
		}
		puzzle.sequence.push_back(value);
	}
	if (s.kind % 5 == 0 || s.kind % 5 == 3) {
		std::shuffle(puzzle.sequence.begin(), puzzle.sequence.end(), random);
	}
	return puzzle;
}
bool Match::task_valid(Player &p, int station_id) {
	const Station *s = station(station_id);
	if (p.role != Crew || !has(p.tasks, station_id) || has(p.done, station_id) || !s) {
		return reject("That station is not an unfinished assigned task.");
	}
	if (distance(p.x, p.y, s->x, s->y) > STATION_DISTANCE || !clear_path({ p.x, p.y }, { s->x, s->y })) {
		return reject("Move closer to the task station.");
	}
	if (sabotage == 3) {
		return reject("Restore communications before starting tasks.");
	}
	return true;
}
bool Match::action(int id, const std::string &type, int target, float dx, float dy) {
	Player *p = player(id);
	if (!p || !p->connected) {
		return reject("A connected player session is required.");
	}
	if (type == "ready") {
		if (phase != Lobby) {
			return reject("Ready status can only change in the lobby.");
		}
		p->ready = !p->ready;
		return true;
	}
	if (type == "start") {
		return start(id);
	}
	if (type == "rematch") {
		if (phase != Results || id != host) {
			return reject("Only the host can return a finished match to the lobby.");
		}
		players.erase(std::remove_if(players.begin(), players.end(), [](const Player &other) { return !other.connected; }), players.end());
		phase = Lobby;
		winner.clear();
		bodies.clear();
		puzzles.clear();
		intents.clear();
		disconnected.clear();
		emergencies.clear();
		for (auto &other : players) {
			other.role = Crew;
			other.alive = true;
			other.ready = other.bot;
			other.tasks.clear();
			other.done.clear();
			other.vote = -2;
			other.cooldown = 0;
		}
		message = "Waiting for players to ready up.";
		return true;
	}
	if (type == "move") {
		if (phase != Lobby && phase != Playing) {
			return reject("Movement is paused during meetings and results.");
		}
		if (!finite(dx) || !finite(dy)) {
			return reject("Movement must be finite.");
		}
		float length = std::hypot(dx, dy);
		if (length > 1) {
			dx /= length;
			dy /= length;
		}
		intents[id] = { dx, dy };
		return true;
	}
	if (type == "vote") {
		if (phase != Voting || !p->alive || p->vote != -2) {
			return reject("Only living players may cast one vote during voting.");
		}
		if (target != -1 && (!player(target) || !player(target)->alive || !player(target)->connected)) {
			return reject("Vote for a living connected player or skip.");
		}
		p->vote = target;
		bool all = true;
		for (const auto &other : players) {
			if (other.alive && other.connected && other.vote == -2) {
				all = false;
			}
		}
		if (all) {
			resolve_votes();
		}
		return true;
	}
	if (phase != Playing) {
		return reject("That action requires an active match.");
	}
	if (type == "task_cancel") {
		puzzles.erase(id);
		return true;
	}
	if (type == "task_begin") {
		if (!task_valid(*p, target)) {
			return false;
		}
		if (puzzles.count(id) && puzzles[id].station == target) {
			return true;
		}
		puzzles[id] = make_puzzle(*station(target));
		intents[id] = {};
		return true;
	}
	if (type == "task_step") {
		if (!puzzles.count(id)) {
			return reject("Open a nearby assigned task first.");
		}
		Puzzle &puzzle = puzzles[id];
		if (!task_valid(*p, puzzle.station)) {
			puzzles.erase(id);
			return false;
		}
		if (puzzle.step_elapsed < .12f) {
			return reject("Console input is too fast.");
		}
		if (target < 0 || target > 5 || puzzle.index >= static_cast<int>(puzzle.sequence.size())) {
			return reject("Invalid console input.");
		}
		puzzle.step_elapsed = 0;
		if (puzzle.sequence[puzzle.index] != target) {
			puzzle.index = 0;
			return reject("Sequence mismatch. Start the sequence again.");
		}
		++puzzle.index;
		if (puzzle.index == static_cast<int>(puzzle.sequence.size())) {
			p->done.push_back(puzzle.station);
			puzzles.erase(id);
			check_victory();
		}
		return true;
	}
	if (!p->alive) {
		return reject("Ghosts can move and finish crew tasks.");
	}
	if (type == "kill") {
		Player *victim = player(target);
		if (p->role != Infiltrator || !victim || !victim->alive || !victim->connected || victim->role == Infiltrator) {
			return reject("There is no valid elimination target.");
		}
		if (p->cooldown > .0001f || (settings.mode == 1 && seek_elapsed < 10)) {
			return reject("Elimination is cooling down.");
		}
		if (distance(p->x, p->y, victim->x, victim->y) > settings.kill_distance || !clear_path({ p->x, p->y }, { victim->x, victim->y })) {
			return reject("The target is out of reach or behind a wall.");
		}
		victim->alive = false;
		intents.erase(target);
		puzzles.erase(target);
		bodies.push_back({ target, victim->x, victim->y, false });
		p->cooldown = settings.mode == 1 ? std::max(5.0f, settings.kill_cooldown * .45f) : settings.kill_cooldown;
		check_victory();
		return true;
	}
	if (type == "report") {
		if (settings.mode != 0) {
			return reject("There are no meetings in hide and seek.");
		}
		for (auto &b : bodies) {
			if (!b.reported && (target < 0 || b.player == target) &&
					distance(p->x, p->y, b.x, b.y) <= REPORT_DISTANCE && clear_path({ p->x, p->y }, { b.x, b.y })) {
				begin_meeting();
				return true;
			}
		}
		return reject("No unreported incident is within reach.");
	}
	if (type == "meeting") {
		if (settings.mode != 0 || emergencies[id] <= 0 || sabotage == 1) {
			return reject("An emergency meeting is unavailable.");
		}
		if (distance(p->x, p->y, map.spawn.x, map.spawn.y) > STATION_DISTANCE || !clear_path({ p->x, p->y }, map.spawn)) {
			return reject("Use the emergency terminal at the crew spawn.");
		}
		--emergencies[id];
		begin_meeting();
		return true;
	}
	if (type == "sabotage") {
		if (settings.mode != 0 || p->role != Infiltrator || target < 1 || target > 3 || sabotage || sabotage_cooldown > 0) {
			return reject("Sabotage is unavailable or cooling down.");
		}
		sabotage = target;
		sabotage_timer = target == 1 ? 50.0f : 35.0f;
		sabotage_cooldown = 35;
		repairers.clear();
		if (target == 3) {
			puzzles.clear();
		}
		message = target == 1 ? "Reactor critical: two crew members must repair consoles." : target == 2 ? "Blackout: restore a nearby console."
																										 : "Communications offline: restore a nearby console.";
		return true;
	}
	if (type == "repair") {
		const Station *console = target >= 0 ? station(target) : nearest_station(*p);
		if (!sabotage || !console || distance(p->x, p->y, console->x, console->y) > STATION_DISTANCE || !clear_path({ p->x, p->y }, { console->x, console->y })) {
			return reject("An active emergency and a nearby repair console are required.");
		}
		if (sabotage == 1) {
			repairers[id] = 6;
			if (repairers.size() < 2) {
				message = "One repair held. A second player must repair within six seconds.";
				return true;
			}
		}
		sabotage = 0;
		sabotage_timer = 0;
		repairers.clear();
		message = "Emergency repaired.";
		return true;
	}
	if (type == "vent") {
		const Station *source = nearest_station(*p, true), *destination = station(target);
		if (p->role != Infiltrator || !source || !destination || destination->kind < 18 || source->id == destination->id || vent_cooldowns[id] > 0) {
			return reject("A passage entrance and a different valid exit are required.");
		}
		if (!walkable(destination->x, destination->y, PLAYER_RADIUS)) {
			return reject("The passage exit is obstructed.");
		}
		p->x = destination->x;
		p->y = destination->y;
		intents.erase(id);
		vent_cooldowns[id] = 8;
		return true;
	}
	return reject("Unknown action.");
}
void Match::run_bots() {
	std::vector<int> ids;
	for (const auto &p : players) {
		if (p.bot && p.connected) {
			ids.push_back(p.id);
		}
	}
	for (int id : ids) {
		Player *p = player(id);
		if (phase == Voting && p->alive && p->vote == -2) {
			std::vector<int> candidates = { -1, -1 };
			for (const auto &other : players) {
				if (other.alive && other.connected && other.id != id) {
					candidates.push_back(other.id);
				}
			}
			action(id, "vote", candidates[random() % candidates.size()]);
			continue;
		}
		if (phase != Playing) {
			continue;
		}
		if (p->role == Infiltrator && p->alive) {
			const Player *closest = nullptr;
			float best = std::numeric_limits<float>::max();
			for (const auto &other : players) {
				if (other.alive && other.connected && other.role == Crew) {
					float d = distance(p->x, p->y, other.x, other.y);
					if (d < best) {
						best = d;
						closest = &other;
					}
				}
			}
			if (closest) {
				int victim = closest->id;
				Point next = waypoint({ p->x, p->y }, { closest->x, closest->y });
				Point direction{ next.x - p->x, next.y - p->y };
				action(id, "move", -1, direction.x, direction.y);
				if (best <= settings.kill_distance && p->cooldown <= 0) {
					action(id, "kill", victim);
				}
			}
			continue;
		}
		if (p->alive && settings.mode == 0) {
			bool reportable = false;
			for (const auto &body : bodies) {
				if (!body.reported && distance(p->x, p->y, body.x, body.y) <= REPORT_DISTANCE) {
					reportable = true;
				}
			}
			if (reportable && action(id, "report")) {
				continue;
			}
		}
		if (p->alive && sabotage && nearest_station(*p)) {
			action(id, "repair");
			continue;
		}
		if (puzzles.count(id)) {
			const Puzzle &puzzle = puzzles[id];
			if (puzzle.index < static_cast<int>(puzzle.sequence.size())) {
				action(id, "task_step", puzzle.sequence[puzzle.index]);
			}
			continue;
		}
		const Station *goal = nullptr;
		float best = std::numeric_limits<float>::max();
		for (int task : p->tasks) {
			if (!has(p->done, task) && station(task)) {
				const Station *s = station(task);
				float d = distance(p->x, p->y, s->x, s->y);
				if (d < best) {
					best = d;
					goal = s;
				}
			}
		}
		if (goal) {
			if (best <= STATION_DISTANCE && clear_path({ p->x, p->y }, { goal->x, goal->y })) {
				action(id, "task_begin", goal->id);
			} else {
				Point next = waypoint({ p->x, p->y }, { goal->x, goal->y });
				action(id, "move", -1, next.x - p->x, next.y - p->y);
			}
		} else {
			action(id, "move", -1, 0, 0);
		}
	}
}
void Match::tick(float dt) {
	if (!finite(dt) || dt <= 0) {
		return;
	}
	// Bound a pathological stall; callers should tick on a monotonic fixed clock.
	dt = std::min(dt, 60.0f);
	while (dt > .00001f) {
		float step = std::min(dt, .02f);
		dt -= step;
		if (phase == Results) {
			return;
		}
		if (phase == Lobby) {
			for (auto &p : players) {
				move_player(p, step);
			}
			continue;
		}
		for (auto &entry : disconnected) {
			entry.second += step;
			if (entry.second >= RECONNECT_GRACE && player(entry.first)) {
				player(entry.first)->alive = false;
			}
		}
		for (auto &entry : vent_cooldowns) {
			entry.second = std::max(0.0f, entry.second - step);
		}
		for (auto it = repairers.begin(); it != repairers.end();) {
			it->second -= step;
			if (it->second <= 0 || !player(it->first) || !player(it->first)->alive || !player(it->first)->connected) {
				it = repairers.erase(it);
			} else {
				++it;
			}
		}
		if (phase == Discussion || phase == Voting) {
			timer = std::max(0.0f, timer - step);
			if (timer <= 0) {
				if (phase == Discussion) {
					phase = Voting;
					timer = settings.voting;
				} else {
					resolve_votes();
				}
			}
		} else if (phase == Playing) {
			seek_elapsed += step;
			sabotage_cooldown = std::max(0.0f, sabotage_cooldown - step);
			if (settings.mode == 1) {
				timer = std::max(0.0f, timer - step);
			}
			for (auto &p : players) {
				p.cooldown = std::max(0.0f, p.cooldown - step);
				move_player(p, step);
			}
			for (auto &entry : puzzles) {
				entry.second.elapsed += step;
				entry.second.step_elapsed += step;
			}
			if (sabotage) {
				sabotage_timer = std::max(0.0f, sabotage_timer - step);
				if (sabotage_timer <= 0) {
					if (sabotage == 1) {
						finish("Infiltrators");
						return;
					}
					sabotage = 0;
					repairers.clear();
				}
			}
		}
		bot_think += step;
		if (bot_think >= .25f) {
			bot_think = 0;
			run_bots();
		}
		check_victory();
	}
}
Snapshot Match::snapshot_for(int viewer) const {
	Snapshot result;
	result.phase = phase;
	result.host = host;
	result.timer = timer;
	result.sabotage = sabotage;
	result.sabotage_timer = sabotage_timer;
	result.task_progress = task_progress();
	result.winner = winner;
	result.message = message;
	const Player *self = player(viewer);
	for (const auto &p : players) {
		PlayerView view;
		view.id = p.id;
		view.name = p.name;
		view.x = p.x;
		view.y = p.y;
		view.alive = p.alive;
		view.connected = p.connected;
		view.ready = p.ready;
		view.bot = p.bot;
		if (phase != Lobby && (phase == Results || settings.mode == 1 || (self && (self->id == p.id || (self->role == Infiltrator && p.role == Infiltrator))))) {
			view.role = p.role;
		}
		if (!settings.anonymous && (phase == Voting || phase == Results)) {
			view.vote = p.vote;
		}
		result.players.push_back(view);
	}
	for (const auto &body : bodies) {
		if (!body.reported) {
			result.bodies.push_back(body);
		}
	}
	if (self) {
		result.tasks = self->tasks;
		result.done = self->done;
		auto puzzle = puzzles.find(viewer);
		if (puzzle != puzzles.end()) {
			result.has_puzzle = true;
			result.puzzle = puzzle->second;
		}
	}
	return result;
}
} // namespace cosmic
