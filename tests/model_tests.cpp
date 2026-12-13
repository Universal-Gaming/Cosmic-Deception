#include "../native/cosmic_game/cosmic_model.h"
#include "../native/cosmic_game/cosmic_visibility.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

using namespace cosmic;
namespace {
int checks = 0;
#define CHECK(condition) \
	do { \
		++checks; \
		if (!(condition)) \
			throw std::runtime_error(std::string(__func__) + ":" + std::to_string(__LINE__) + ": " #condition); \
	} while (false)

Map arena() {
	Map map;
	map.name = "test arena";
	map.spawn = { 300, 300 };
	map.walkable = { { 0, 0, 1200, 1200 } };
	for (int i = 0; i < 20; ++i) {
		map.stations.push_back({ 100 + i, i, 300, 300 });
	}
	return map;
}
Match waiting(int count = 4, unsigned seed = 17) {
	Match m(seed);
	m.map = arena();
	for (int i = 1; i <= count; ++i) {
		CHECK(m.add_player(i, "Pilot " + std::to_string(i)));
		CHECK(m.action(i, "ready"));
	}
	return m;
}
Match active(int count = 4, unsigned seed = 17) {
	Match m = waiting(count, seed);
	CHECK(m.start(1));
	return m;
}
int infiltrator(const Match &m) {
	for (const auto &p : m.players) {
		if (p.role == Infiltrator) {
			return p.id;
		}
	}
	return 0;
}
int crew(const Match &m, int except = 0) {
	for (const auto &p : m.players) {
		if (p.role == Crew && p.alive && p.id != except) {
			return p.id;
		}
	}
	return 0;
}
void advance(Match &m, float seconds) {
	while (seconds > 0) {
		float dt = std::min(seconds, .1f);
		m.tick(dt);
		seconds -= dt;
	}
}
void solve(Match &m, int id, int station) {
	CHECK(m.action(id, "task_begin", station));
	std::vector<int> sequence = m.puzzles.at(id).sequence;
	for (int value : sequence) {
		advance(m, .15f);
		CHECK(m.action(id, "task_step", value));
	}
}

void capacities_and_secrecy() {
	for (int size : { 4, 10, 15 }) {
		Match m = waiting(size);
		CHECK(m.host == 1);
		CHECK(!m.start(2));
		CHECK(m.phase == Lobby);
		CHECK(m.start(1));
		CHECK(m.phase == Playing);
		CHECK(infiltrator(m) != 0);
		int inf = infiltrator(m), viewer = crew(m), count = 0;
		for (const auto &p : m.players) {
			if (p.role == Infiltrator) {
				++count;
			}
		}
		CHECK(count == 1);
		CHECK(!m.add_player(size + 1, "Late"));
		Snapshot snapshot = m.snapshot_for(viewer);
		for (const auto &p : snapshot.players) {
			CHECK(p.role == (p.id == viewer ? int(Crew) : -1));
		}
		CHECK(m.snapshot_for(-500).tasks.empty());
		CHECK(!m.snapshot_for(-500).has_puzzle);
		CHECK(m.action(viewer, "task_begin", m.player(viewer)->tasks[0]));
		CHECK(m.snapshot_for(viewer).has_puzzle);
		CHECK(!m.snapshot_for(inf).has_puzzle);
		CHECK(m.action(viewer, "task_cancel"));
		CHECK(!m.puzzles.count(viewer));
	}
	Match full = waiting(15);
	CHECK(!full.add_player(16, "Overflow"));
	Match too_small = waiting(3);
	CHECK(!too_small.start(1));
	Match not_ready = waiting();
	CHECK(not_ready.action(4, "ready"));
	CHECK(!not_ready.start(1));
	Match invalid = waiting();
	invalid.settings.infiltrators = 2;
	CHECK(!invalid.start(1));
	invalid.settings.infiltrators = 1;
	invalid.settings.speed = std::numeric_limits<float>::quiet_NaN();
	CHECK(!invalid.start(1));
	Match invalid_map = waiting();
	invalid_map.map.spawn = { -100, -100 };
	CHECK(!invalid_map.start(1));
	Match bad_names;
	CHECK(!bad_names.add_player(1, "bad\nname"));
	CHECK(!bad_names.add_player(0, "Pilot"));
	Match deterministic = active(15, 123), again = active(15, 123);
	for (int i = 1; i <= 15; ++i) {
		CHECK(deterministic.player(i)->role == again.player(i)->role);
		CHECK(deterministic.player(i)->tasks == again.player(i)->tasks);
	}
	Match entropy = waiting(15, 123), entropy_again = waiting(15, 123);
	const std::vector<std::uint32_t> words = { 0x7a310f2a, 0x91ef31b8, 0xf1a307ad, 0x52b9a603, 0x2f31d9e4, 0x3a179bef, 0x792f314c, 0x13ce9a84 };
	entropy.set_entropy(words);
	entropy_again.set_entropy(words);
	CHECK(entropy.start(1));
	CHECK(entropy_again.start(1));
	bool changed = false;
	for (int i = 1; i <= 15; ++i) {
		CHECK(entropy.player(i)->role == entropy_again.player(i)->role);
		CHECK(entropy.player(i)->tasks == entropy_again.player(i)->tasks);
		changed = changed || entropy.player(i)->role != deterministic.player(i)->role || entropy.player(i)->tasks != deterministic.player(i)->tasks;
	}
	CHECK(changed);
}

void movement_and_geometry() {
	Rect r{ 0, 0, 10, 20 };
	CHECK(r.contains(5, 5));
	CHECK(!r.contains(-1, 5));
	CHECK(!r.contains(std::numeric_limits<float>::infinity(), 0));
	Match m = active();
	int id = crew(m);
	float before = m.player(id)->x;
	CHECK(m.action(id, "move", -1, 1000, 0));
	advance(m, 1);
	CHECK(std::abs(m.player(id)->x - before - m.settings.speed) < .1f);
	CHECK(!m.action(id, "move", -1, std::numeric_limits<float>::quiet_NaN(), 0));
	CHECK(m.action(id, "move", -1, 0, 0));
	float stopped = m.player(id)->x;
	advance(m, 1);
	CHECK(m.player(id)->x == stopped);
	m.map.walkable = { { 0, 0, 200, 600 }, { 201, 0, 1000, 600 } };
	m.player(id)->x = 180;
	m.player(id)->y = 300;
	CHECK(m.action(id, "move", -1, 1, 0));
	advance(m, 2);
	CHECK(m.player(id)->x <= 191.01f);
	int inf = infiltrator(m);
	m.player(inf)->x = 180;
	m.player(inf)->y = 300;
	m.player(inf)->cooldown = 0;
	m.player(id)->x = 215;
	CHECK(!m.action(inf, "kill", id));
	CHECK(m.player(id)->alive);
	m.player(id)->x = 180;
	m.player(id)->y = 300;
	CHECK(!m.action(id, "task_begin", m.player(id)->tasks[0]));
}

void editable_spawn_slots() {
	Match match;
	match.map = arena();
	match.map.spawns = { { 270, 270 }, { 330, 270 }, { 270, 330 }, { 330, 330 } };
	for (int id = 1; id <= 4; ++id) {
		CHECK(match.add_player(id, "Pilot " + std::to_string(id)));
		CHECK(match.player(id)->x == match.map.spawns[id - 1].x);
		CHECK(match.player(id)->y == match.map.spawns[id - 1].y);
		CHECK(match.action(id, "ready"));
	}
	CHECK(match.start(1));
	for (int id = 1; id <= 4; ++id) {
		CHECK(match.player(id)->x == match.map.spawns[id - 1].x);
		CHECK(match.player(id)->y == match.map.spawns[id - 1].y);
		match.player(id)->x = 350;
	}
	CHECK(match.action(1, "meeting"));
	for (int id = 1; id <= 4; ++id) {
		CHECK(match.player(id)->x == match.map.spawns[id - 1].x);
		match.player(id)->x = 450;
	}
	advance(match, match.settings.discussion + .1f);
	for (int id = 1; id <= 4; ++id) {
		CHECK(match.action(id, "vote", -1));
	}
	CHECK(match.phase == Playing);
	for (int id = 1; id <= 4; ++id) {
		CHECK(match.player(id)->x == match.map.spawns[id - 1].x);
		CHECK(match.player(id)->y == match.map.spawns[id - 1].y);
	}
	Match invalid = waiting();
	invalid.map.spawns = { { 300, 300 }, { -10, 300 } };
	CHECK(!invalid.start(1));
	CHECK(invalid.phase == Lobby);
	Match narrow = waiting();
	narrow.map.spawns = { { 1, 300 } };
	CHECK(!narrow.start(1));
	Match cycling;
	cycling.map = arena();
	cycling.map.spawns = { { 300, 300 }, { 330, 300 } };
	for (int id = 1; id <= 4; ++id) {
		CHECK(cycling.add_player(id, "Pilot " + std::to_string(id)));
	}
	CHECK(cycling.player(3)->x == cycling.player(1)->x);
	CHECK(cycling.player(4)->x == cycling.player(2)->x);
}

void visibility_and_occlusion() {
	Map map = arena();
	CHECK(visible_between(map, { 100, 100 }, { 200, 100 }, 100));
	CHECK(!visible_between(map, { 100, 100 }, { 200, 100 }, 99.9f));
	CHECK(visible_between(map, { 100, 100 }, { 100, 100 }, 0));
	CHECK(!visible_between(map, { -1, -1 }, { -1, -1 }, 100));
	CHECK(!visible_between(map, { 100, 100 }, { 200, 100 }, -1));
	CHECK(!visible_between(map, { 100, 100 }, { 200, 100 }, std::numeric_limits<float>::infinity()));
	CHECK(!visible_between(map, { std::numeric_limits<float>::quiet_NaN(), 100 }, { 200, 100 }, 1000));
	CHECK(!visible_between(map, { 100, 100 }, { std::numeric_limits<float>::infinity(), 100 }, 1000));
	map.walkable = { { 0, 0, 100, 100 }, { 100, 0, 100, 100 } };
	CHECK(visible_between(map, { 10, 50 }, { 190, 50 }, 300));
	CHECK(visible_between(map, { 190, 50 }, { 10, 50 }, 300));
	map.walkable[1].x = 100.0001f;
	CHECK(!visible_between(map, { 10, 50 }, { 190, 50 }, 300));
	CHECK(!visible_between(map, { 190, 50 }, { 10, 50 }, 300));
	map.walkable = { { 0, 0, 100, 100 }, { 200, 0, 100, 100 }, { 90, 40, 120, 20 } };
	CHECK(visible_between(map, { 50, 50 }, { 250, 50 }, 300));
	CHECK(!visible_between(map, { 50, 20 }, { 250, 20 }, 300));
	// The map is connected, but its L-shaped corridor does not provide diagonal sight.
	map.walkable = { { 0, 0, 300, 50 }, { 250, 0, 50, 300 } };
	CHECK(visible_between(map, { 25, 25 }, { 275, 25 }, 300));
	CHECK(visible_between(map, { 275, 25 }, { 275, 275 }, 300));
	CHECK(!visible_between(map, { 25, 25 }, { 275, 275 }, 500));
	// Rectangle order and redundant overlap cannot alter the union's coverage.
	map.walkable = { { 100, 0, 100, 100 }, { 50, 0, 100, 100 }, { 0, 0, 100, 100 } };
	CHECK(visible_between(map, { 10, 50 }, { 190, 50 }, 300));
	map.walkable = { { 0, 0, 100, 100 }, { 100, 0, -100, 100 } };
	CHECK(!visible_between(map, { 10, 50 }, { 190, 50 }, 300));
	map.walkable.clear();
	CHECK(!visible_between(map, { 10, 50 }, { 20, 50 }, 300));
}

void eliminations_and_ghosts() {
	Match m = active();
	int inf = infiltrator(m), victim = crew(m), witness = crew(m, victim);
	std::string public_message = m.message;
	CHECK(!m.action(witness, "kill", inf));
	CHECK(m.message == public_message);
	CHECK(!m.error.empty());
	CHECK(!m.action(inf, "kill", victim));
	advance(m, 26);
	CHECK(m.action(inf, "kill", victim));
	CHECK(m.message == public_message);
	CHECK(!m.player(victim)->alive);
	CHECK(m.bodies.size() == 1);
	CHECK(m.phase == Playing);
	CHECK(!m.action(inf, "kill", witness));
	CHECK(!m.action(victim, "meeting"));
	CHECK(!m.action(victim, "sabotage", 1));
	CHECK(!m.action(victim, "report"));
	int task = m.player(victim)->tasks[0];
	solve(m, victim, task);
	CHECK(m.player(victim)->done.size() == 1);
	CHECK(m.action(witness, "report"));
	CHECK(m.phase == Discussion);
	CHECK(!m.action(witness, "move", -1, 1, 0));
	CHECK(!m.action(witness, "vote", inf));
}

void voting_and_rematch() {
	Match m = active();
	int caller = crew(m), inf = infiltrator(m);
	CHECK(m.action(caller, "meeting"));
	advance(m, m.settings.discussion + .1f);
	CHECK(m.phase == Voting);
	CHECK(!m.action(caller, "vote", 500));
	CHECK(m.action(1, "vote", inf));
	CHECK(!m.action(1, "vote", -1));
	CHECK(m.action(2, "vote", inf));
	CHECK(m.action(3, "vote", -1));
	CHECK(m.action(4, "vote", -1));
	CHECK(m.phase == Playing);
	CHECK(m.player(inf)->alive);
	CHECK(m.bodies.empty());
	int second = crew(m, caller);
	CHECK(m.action(second, "meeting"));
	advance(m, m.settings.discussion + .1f);
	for (int id = 1; id <= 4; ++id) {
		CHECK(m.action(id, "vote", id == inf ? -1 : inf));
	}
	CHECK(m.phase == Results);
	CHECK(m.winner == "Crew");
	CHECK(!m.action(inf == 1 ? 2 : inf, "rematch"));
	CHECK(m.action(1, "rematch"));
	CHECK(m.phase == Lobby);
	CHECK(m.winner.empty());
	CHECK(!m.start(1));
	for (int id = 1; id <= 4; ++id) {
		CHECK(m.action(id, "ready"));
	}
	CHECK(m.start(1));
}

void tasks_and_sabotage() {
	Match m = active();
	int worker = crew(m), inf = infiltrator(m), other = crew(m, worker);
	int task = m.player(worker)->tasks[0];
	CHECK(!m.action(inf, "task_begin", task));
	CHECK(m.action(worker, "task_begin", task));
	int first = m.puzzles[worker].sequence[0];
	CHECK(!m.action(worker, "task_step", first));
	advance(m, .15f);
	CHECK(!m.action(worker, "task_step", (first + 1) % 6));
	CHECK(m.puzzles[worker].index == 0);
	solve(m, worker, task);
	CHECK(m.player(worker)->done.size() == 1);
	CHECK(m.task_progress() > 0);
	CHECK(!m.action(worker, "task_begin", task));
	CHECK(!m.action(worker, "task_step", first));
	CHECK(m.player(worker)->done.size() == 1);
	CHECK(!m.action(worker, "sabotage", 1));
	CHECK(!m.action(inf, "sabotage", 1));
	advance(m, 11);
	CHECK(m.action(inf, "sabotage", 1));
	CHECK(!m.action(worker, "meeting"));
	CHECK(!m.action(inf, "sabotage", 2));
	CHECK(m.action(worker, "repair", 100));
	CHECK(m.sabotage == 1);
	CHECK(m.action(worker, "repair", 100));
	CHECK(m.sabotage == 1);
	CHECK(m.action(other, "repair", 100));
	CHECK(m.sabotage == 0);
	CHECK(!m.action(worker, "repair", 100));
	advance(m, 36);
	CHECK(m.action(inf, "sabotage", 3));
	CHECK(!m.action(worker, "task_begin", m.player(worker)->tasks[1]));
	CHECK(m.action(other, "repair"));
	// Every station variant generates a bounded, completable challenge.
	for (int kind = 0; kind < 20; ++kind) {
		Match variant = active();
		int p = crew(variant);
		variant.player(p)->tasks = { 100 + kind };
		CHECK(variant.action(p, "task_begin", 100 + kind));
		CHECK(variant.puzzles[p].kind == kind);
		for (int value : variant.puzzles[p].sequence) {
			CHECK(value >= 0 && value <= 5);
		}
		solve(variant, p, 100 + kind);
		CHECK(variant.player(p)->done.size() == 1);
	}
	Match emergency = active();
	advance(emergency, 11);
	CHECK(emergency.action(infiltrator(emergency), "sabotage", 1));
	advance(emergency, 51);
	CHECK(emergency.phase == Results);
	CHECK(emergency.winner == "Infiltrators");
}

void reconnection_and_host() {
	Match lobby = waiting();
	CHECK(lobby.remove_player(1));
	CHECK(lobby.host == 2);
	CHECK(lobby.players.size() == 3);
	Match m = active();
	int inf = infiltrator(m);
	CHECK(m.remove_player(inf));
	CHECK(!m.player(inf)->connected);
	CHECK(!m.action(inf, "move", -1, 1, 0));
	advance(m, 20);
	CHECK(m.phase == Playing);
	CHECK(m.add_player(inf, "ignored: transport authenticated identity"));
	CHECK(m.player(inf)->connected);
	advance(m, 20);
	CHECK(m.player(inf)->alive);
	CHECK(m.remove_player(inf));
	advance(m, 31);
	CHECK(!m.player(inf)->alive);
	CHECK(m.phase == Results);
	CHECK(m.winner == "Crew");
	CHECK(!m.add_player(inf, "Expired"));
}

void seek_and_bots() {
	Match seek = waiting();
	seek.settings.mode = 1;
	CHECK(seek.start(1));
	int inf = infiltrator(seek);
	Snapshot snap = seek.snapshot_for(crew(seek));
	for (const auto &view : snap.players) {
		CHECK(view.role >= 0);
	}
	CHECK(!seek.action(crew(seek), "meeting"));
	CHECK(!seek.action(inf, "kill", crew(seek)));
	advance(seek, 11);
	CHECK(seek.action(inf, "kill", crew(seek)));
	CHECK(seek.phase == Playing);
	advance(seek, 12);
	CHECK(seek.action(inf, "kill", crew(seek)));
	CHECK(seek.phase == Playing);
	advance(seek, 12);
	CHECK(seek.action(inf, "kill", crew(seek)));
	CHECK(seek.phase == Results);
	CHECK(seek.winner == "Infiltrators");
	Match survival = waiting();
	survival.settings.mode = 1;
	CHECK(survival.start(1));
	advance(survival, 181);
	CHECK(survival.winner == "Crew");
	Match bots = waiting();
	for (auto &p : bots.players) {
		p.bot = true;
	}
	CHECK(bots.start(1));
	advance(bots, 24);
	CHECK(bots.phase == Results);
	CHECK(bots.winner == "Crew");
	Match navigation = waiting();
	navigation.map.walkable = { { 50, 50, 550, 100 }, { 500, 50, 100, 550 } };
	navigation.map.spawn = { 100, 100 };
	navigation.map.stations = { { 100, 1, 550, 550 } };
	navigation.settings.tasks = 1;
	CHECK(navigation.start(1));
	int bot = crew(navigation);
	navigation.player(bot)->bot = true;
	advance(navigation, 12);
	CHECK(navigation.player(bot)->done.size() == 1);
}
} // namespace

int main() {
	try {
		capacities_and_secrecy();
		movement_and_geometry();
		editable_spawn_slots();
		visibility_and_occlusion();
		eliminations_and_ghosts();
		voting_and_rematch();
		tasks_and_sabotage();
		reconnection_and_host();
		seek_and_bots();
		std::cout << "COSMIC_MODEL_TESTS:PASS checks=" << checks << '\n';
		return 0;
	} catch (const std::exception &e) {
		std::cerr << "COSMIC_MODEL_TESTS:FAIL " << e.what() << " checks=" << checks << '\n';
		return 1;
	}
}
