#pragma once

// Server-owned simulation. This file deliberately has no renderer or engine dependency.
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace cosmic {

struct Point {
	float x = 0, y = 0;
};
struct Rect {
	float x = 0, y = 0, w = 0, h = 0;
	bool contains(float px, float py) const;
	bool contains(Point p) const { return contains(p.x, p.y); }
};
struct Station {
	int id = 0, kind = 0;
	float x = 0, y = 0;
};
struct Map {
	std::string name;
	std::vector<Rect> walkable;
	std::vector<Station> stations;
	Point spawn;
	std::vector<Point> spawns;
};
struct Settings {
	int max_players = 15, infiltrators = 1;
	float speed = 180, kill_cooldown = 25, kill_distance = 70;
	int tasks = 5;
	float discussion = 15, voting = 35;
	bool anonymous = true;
	int mode = 0; // 0 classic, 1 hide and seek.
};
enum Role { Crew,
	Infiltrator };
enum Phase { Lobby,
	Playing,
	Discussion,
	Voting,
	Results };
struct Player {
	int id = 0;
	std::string name;
	float x = 0, y = 0;
	bool alive = true, connected = true, ready = false;
	Role role = Crew;
	std::vector<int> tasks, done;
	float cooldown = 0;
	int vote = -2; // -2 not voted, -1 skip.
	bool bot = false;
};
struct Body {
	int player = 0;
	float x = 0, y = 0;
	bool reported = false;
};
struct Puzzle {
	int station = -1, kind = 0;
	std::vector<int> sequence;
	int index = 0;
	float elapsed = 0, step_elapsed = 0;
};
struct PlayerView {
	int id = 0;
	std::string name;
	float x = 0, y = 0;
	bool alive = true, connected = true, ready = false, bot = false;
	int role = -1; // Hidden unless own role, an infiltrator teammate, seek, or results.
	int vote = -2;
};
struct Snapshot {
	Phase phase = Lobby;
	int host = 0, sabotage = 0;
	float timer = 0, sabotage_timer = 0, task_progress = 0;
	std::string winner, message;
	std::vector<PlayerView> players;
	std::vector<Body> bodies;
	std::vector<int> tasks, done;
	Puzzle puzzle;
	bool has_puzzle = false;
};

class Match {
	std::mt19937 random;
	std::map<int, Point> intents;
	std::map<int, float> disconnected, vent_cooldowns;
	std::map<int, int> emergencies;
	std::map<int, float> repairers;
	float sabotage_cooldown = 0, seek_elapsed = 0, bot_think = 0;
	bool reject(const std::string &reason);
	bool walkable(float x, float y, float radius = 0) const;
	bool clear_path(Point from, Point to, float radius = 0) const;
	Point waypoint(Point from, Point to) const;
	const Station *station(int id) const;
	const Station *nearest_station(const Player &p, bool passage = false) const;
	void move_player(Player &p, float dt);
	void check_victory();
	void finish(const std::string &result);
	void begin_meeting();
	void resolve_votes();
	void run_bots();
	Puzzle make_puzzle(const Station &s);
	bool task_valid(Player &p, int station_id);

public:
	Settings settings;
	Map map;
	std::vector<Player> players;
	Phase phase = Lobby;
	int host = 0;
	std::string winner, message, error;
	float timer = 0;
	int sabotage = 0;
	float sabotage_timer = 0;
	std::vector<Body> bodies;
	std::map<int, Puzzle> puzzles; // Server only; serialize via snapshot_for().

	explicit Match(std::uint32_t seed = 1);
	void set_seed(std::uint32_t seed);
	// Dedicated servers supply OS-backed random words; deterministic seed remains for tests.
	void set_entropy(const std::vector<std::uint32_t> &words);
	Player *player(int id);
	const Player *player(int id) const;
	bool add_player(int id, const std::string &name);
	bool remove_player(int id);
	bool start(int id);
	void tick(float dt);
	// move sets a normalized velocity intent; tick integrates it with collisions.
	// task_step target is the chosen value (0..5), vote target -1 means skip.
	bool action(int id, const std::string &type, int target = -1, float dx = 0, float dy = 0);
	float task_progress() const;
	Snapshot snapshot_for(int viewer) const;
};

} // namespace cosmic
