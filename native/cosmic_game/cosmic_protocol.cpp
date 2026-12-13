#include "cosmic_protocol.h"

#include "cosmic_visibility.h"

#include "core/crypto/crypto_core.h"
#include "core/io/json.h"
#include "core/string/print_string.h"

#include <algorithm>
#include <cmath>

namespace {
String gs(const std::string &p_text) {
	return String::utf8(p_text.c_str());
}
std::string ss(const String &p_text) {
	return p_text.utf8().get_data();
}
Array ints(const std::vector<int> &p_values) {
	Array result;
	for (int value : p_values) {
		result.push_back(value);
	}
	return result;
}
bool number(const Dictionary &p_packet, const char *p_key, double &r_value) {
	Variant v = p_packet.get(p_key, Variant());
	if (v.get_type() != Variant::INT && v.get_type() != Variant::FLOAT) {
		return false;
	}
	r_value = v;
	return std::isfinite(r_value);
}
int bounded_int(double p_value, int p_low, int p_high) {
	return static_cast<int>(std::clamp(p_value, double(p_low), double(p_high)));
}
bool valid_string(const Dictionary &p_packet, const char *p_key) {
	return !p_packet.has(p_key) || p_packet[p_key].get_type() == Variant::STRING;
}
} //namespace

void CosmicWire::send(const Dictionary &p_packet) {
	if (failed) {
		return;
	}
	std::string frame = ss(JSON::stringify(p_packet)) + "\n";
	if (frame.size() > 32768 || outgoing.size() - sent + frame.size() > 131072) {
		close();
		return;
	}
	if (sent) {
		outgoing.erase(0, sent);
		sent = 0;
	}
	outgoing += frame;
}
void CosmicWire::poll(std::vector<Dictionary> &r_packets) {
	if (failed || socket.is_null()) {
		return;
	}
	socket->poll();
	if (socket->get_status() == StreamPeerSocket::STATUS_CONNECTING) {
		return;
	}
	if (socket->get_status() != StreamPeerSocket::STATUS_CONNECTED) {
		close();
		return;
	}
	int budget = 65536;
	while (socket->get_available_bytes() > 0 && budget > 0) {
		uint8_t buffer[4096];
		int received = 0;
		int count = std::min(4096, std::min(socket->get_available_bytes(), budget));
		Error err = socket->get_partial_data(buffer, count, received);
		if (err != OK) {
			close();
			return;
		}
		incoming.append(reinterpret_cast<char *>(buffer), received);
		budget -= received;
		if (!received) {
			break;
		}
	}
	for (int n = 0; n < 64; n++) {
		size_t end = incoming.find('\n');
		if (end == std::string::npos) {
			break;
		}
		if (end > 32768) {
			close();
			return;
		}
		String frame;
		if (frame.append_utf8(incoming.data(), static_cast<int>(end)) != OK) {
			close();
			return;
		}
		incoming.erase(0, end + 1);
		Variant parsed = JSON::parse_string(frame);
		if (parsed.get_type() != Variant::DICTIONARY) {
			close();
			return;
		}
		r_packets.push_back(parsed);
	}
	if (incoming.size() > 32768) {
		close();
		return;
	}
	if (sent < outgoing.size()) {
		int count = 0;
		Error err = socket->put_partial_data(reinterpret_cast<const uint8_t *>(outgoing.data() + sent), static_cast<int>(outgoing.size() - sent), count);
		if (err != OK) {
			close();
			return;
		}
		sent += count;
		if (sent == outgoing.size()) {
			outgoing.clear();
			sent = 0;
		}
	}
}
void CosmicWire::close() {
	failed = true;
	if (socket.is_valid()) {
		socket->disconnect_from_host();
	}
}

String cosmic_random_id(int p_bytes) {
	std::vector<uint8_t> bytes(p_bytes);
	if (CryptoCore::generate_random(bytes.data(), bytes.size()) != OK) {
		return String();
	}
	static const char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
	String result;
	for (uint8_t b : bytes) {
		result += String::chr(alphabet[b % 32]);
	}
	return result;
}

Dictionary cosmic_snapshot(const cosmic::Match &p_match, int p_viewer) {
	Dictionary d;
	d["op"] = "state";
	d["id"] = p_viewer;
	d["phase"] = int(p_match.phase);
	d["host"] = p_match.host;
	d["timer"] = p_match.timer;
	d["winner"] = gs(p_match.winner);
	d["message"] = gs(p_match.message);
	d["sabotage"] = p_match.sabotage;
	d["sabotage_timer"] = p_match.sabotage_timer;
	d["progress"] = p_match.task_progress();
	Dictionary settings;
	settings["max_players"] = p_match.settings.max_players;
	settings["infiltrators"] = p_match.settings.infiltrators;
	settings["speed"] = p_match.settings.speed;
	settings["kill_cooldown"] = p_match.settings.kill_cooldown;
	settings["tasks"] = p_match.settings.tasks;
	settings["discussion"] = p_match.settings.discussion;
	settings["voting"] = p_match.settings.voting;
	settings["anonymous"] = p_match.settings.anonymous;
	settings["mode"] = p_match.settings.mode;
	d["settings"] = settings;
	Array players;
	const cosmic::Snapshot private_view = p_match.snapshot_for(p_viewer);
	const auto *viewer = p_match.player(p_viewer);
	for (const auto &p : p_match.players) {
		Dictionary v;
		v["id"] = p.id;
		v["name"] = gs(p.name);
		bool visible = p_match.phase != cosmic::Playing || p.id == p_viewer || (viewer && !viewer->alive);
		if (!visible && viewer && p.alive) {
			visible = cosmic::visible_between(p_match.map, { viewer->x, viewer->y }, { p.x, p.y }, p_match.sabotage == 2 ? 170 : 750);
		}
		v["visible"] = visible;
		if (visible) {
			v["x"] = p.x;
			v["y"] = p.y;
			v["alive"] = p.alive;
		}
		v["ready"] = p.ready;
		v["connected"] = p.connected;
		v["bot"] = p.bot;
		// A vote target is disclosed only by a non-anonymous rule or at results.
		v["voted"] = p.vote != -2;
		if (!p_match.settings.anonymous || p_match.phase == cosmic::Results) {
			v["vote"] = p.vote;
		}
		for (const auto &visible : private_view.players) {
			if (visible.id == p.id && visible.role >= 0) {
				v["role"] = visible.role;
			}
		}
		players.push_back(v);
	}
	d["players"] = players;
	const cosmic::Player *self = p_match.player(p_viewer);
	if (self) {
		d["role"] = p_match.phase == cosmic::Lobby ? -1 : int(self->role);
		d["alive"] = self->alive;
		d["cooldown"] = self->cooldown;
		d["tasks"] = ints(self->tasks);
		d["done"] = ints(self->done);
	}
	auto puzzle = p_match.puzzles.find(p_viewer);
	if (puzzle != p_match.puzzles.end()) {
		Dictionary v;
		v["station"] = puzzle->second.station;
		v["kind"] = puzzle->second.kind;
		v["sequence"] = ints(puzzle->second.sequence);
		v["index"] = puzzle->second.index;
		v["elapsed"] = puzzle->second.elapsed;
		d["puzzle"] = v;
	}
	Array bodies;
	for (const auto &b : p_match.bodies) {
		if (b.reported) {
			continue;
		}
		if (viewer && viewer->alive && p_match.phase == cosmic::Playing && !cosmic::visible_between(p_match.map, { viewer->x, viewer->y }, { b.x, b.y }, p_match.sabotage == 2 ? 170 : 750)) {
			continue;
		}
		Dictionary v;
		v["id"] = b.player;
		v["x"] = b.x;
		v["y"] = b.y;
		bodies.push_back(v);
	}
	d["bodies"] = bodies;
	return d;
}

Error CosmicServer::listen(int p_port, const String &p_bind, const std::vector<cosmic::Map> &p_maps) {
	maps = p_maps;
	listener.instantiate();
	return listener->listen(p_port, IPAddress(p_bind));
}
void CosmicServer::reply_error(Peer &p_peer, const String &p_text) {
	Dictionary d;
	d["op"] = "error";
	d["message"] = p_text;
	p_peer.wire.send(d);
}
void CosmicServer::leave(Session &p_session) {
	auto room = rooms.find(p_session.room);
	if (room != rooms.end()) {
		room->second.match.remove_player(p_session.id);
	}
	p_session.room = String();
}
Dictionary CosmicServer::state(const Session &p_session) const {
	auto room = rooms.find(p_session.room);
	if (room == rooms.end()) {
		Dictionary d;
		d["op"] = "rooms";
		Array list;
		for (const auto &entry : rooms) {
			if (!entry.second.visible || entry.second.match.phase != cosmic::Lobby) {
				continue;
			}
			Dictionary v;
			v["code"] = entry.first;
			v["map"] = entry.second.map;
			v["players"] = int(entry.second.match.players.size());
			v["max"] = entry.second.match.settings.max_players;
			v["mode"] = entry.second.match.settings.mode;
			list.push_back(v);
		}
		d["rooms"] = list;
		return d;
	}
	Dictionary d = cosmic_snapshot(room->second.match, p_session.id);
	d["code"] = room->first;
	d["map"] = room->second.map;
	d["public"] = room->second.visible;
	Array portraits = d["players"];
	for (int i = 0; i < portraits.size(); i++) {
		Dictionary portrait = portraits[i];
		int id = portrait.get("id", 0);
		auto session = sessions.find(id);
		portrait["color"] = session == sessions.end() ? id % 15 : session->second.color;
		portraits[i] = portrait;
	}
	d["players"] = portraits;
	Array corpses = d["bodies"];
	for (int i = 0; i < corpses.size(); i++) {
		Dictionary body = corpses[i];
		int id = body.get("id", 0);
		auto session = sessions.find(id);
		body["color"] = session == sessions.end() ? id % 15 : session->second.color;
		corpses[i] = body;
	}
	d["bodies"] = corpses;
	Array chat;
	const cosmic::Player *viewer = room->second.match.player(p_session.id);
	for (const Chat &c : room->second.chat) {
		if (c.ghost && viewer && viewer->alive) {
			continue;
		}
		Dictionary line;
		line["name"] = c.name;
		line["text"] = c.text;
		line["ghost"] = c.ghost;
		chat.push_back(line);
	}
	d["chat"] = chat;
	return d;
}

void CosmicServer::packet(Peer &p_peer, const Dictionary &d) {
	if (d.get("op", Variant()).get_type() != Variant::STRING) {
		p_peer.wire.close();
		return;
	}
	String op = d["op"];
	if (!p_peer.id) {
		if (op != "hello") {
			reply_error(p_peer, "Send hello before other actions.");
			return;
		}
		if (!valid_string(d, "name") || !valid_string(d, "token")) {
			reply_error(p_peer, "Pilot name and session token must be text.");
			return;
		}
		String name = String(d.get("name", "Pilot")).strip_edges();
		if (name.length() < 2 || name.length() > 20) {
			reply_error(p_peer, "Use a pilot name of 2 to 20 characters.");
			return;
		}
		for (int i = 0; i < name.length(); i++) {
			if (name[i] < 32 || name[i] == 127) {
				p_peer.wire.close();
				return;
			}
		}
		String token = d.get("token", "");
		double color = 0;
		if (d.has("color") && (!number(d, "color", color) || color != std::floor(color) || color < 0 || color > 14)) {
			reply_error(p_peer, "Suit color must be an integer from 0 to 14.");
			return;
		}
		for (auto &entry : sessions) {
			if (!token.is_empty() && entry.second.token == token && entry.second.idle < 90) {
				p_peer.id = entry.first;
				for (auto &other : peers) {
					if (&other != &p_peer && other.id == p_peer.id) {
						other.wire.close();
						other.id = 0;
					}
				}
				break;
			}
		}
		if (!p_peer.id) {
			if (sessions.size() >= 256) {
				reply_error(p_peer, "Server capacity reached. Try again shortly.");
				return;
			}
			Session session;
			session.id = next_id++;
			session.name = name;
			session.color = int(color);
			session.token = cosmic_random_id(32);
			if (session.token.is_empty()) {
				reply_error(p_peer, "Secure session initialization failed.");
				return;
			}
			p_peer.id = session.id;
			sessions[session.id] = session;
		}
		Session &session = sessions[p_peer.id];
		session.idle = 0;
		auto r = rooms.find(session.room);
		if (r != rooms.end()) {
			auto *p = r->second.match.player(session.id);
			if (!p || !p->connected) {
				if (!r->second.match.add_player(session.id, ss(session.name))) {
					session.room = String();
				}
			}
		}
		Dictionary welcome;
		welcome["op"] = "welcome";
		welcome["id"] = p_peer.id;
		welcome["token"] = session.token;
		welcome["resumed"] = !session.room.is_empty();
		p_peer.wire.send(welcome);
		p_peer.wire.send(state(session));
		return;
	}
	Session &session = sessions[p_peer.id];
	if (op == "ping") {
		Dictionary pong;
		pong["op"] = "pong";
		p_peer.wire.send(pong);
		return;
	}
	if (op == "list") {
		p_peer.wire.send(state(session));
		return;
	}
	if (op == "leave") {
		leave(session);
		p_peer.wire.send(state(session));
		return;
	}
	if (op == "create") {
		if (!session.room.is_empty()) {
			reply_error(p_peer, "Leave your current room first.");
			return;
		}
		if (rooms.size() >= 32 || maps.empty()) {
			reply_error(p_peer, "No room capacity available.");
			return;
		}
		double map_value = 0;
		if (d.has("map") && !number(d, "map", map_value)) {
			reply_error(p_peer, "Invalid map.");
			return;
		}
		if (d.has("public") && d["public"].get_type() != Variant::BOOL) {
			reply_error(p_peer, "Lobby privacy must be true or false.");
			return;
		}
		Room room;
		room.map = bounded_int(map_value, 0, int(maps.size()) - 1);
		room.match.map = maps[room.map];
		room.visible = bool(d.get("public", true));
		std::vector<uint32_t> entropy(8);
		if (CryptoCore::generate_random(reinterpret_cast<uint8_t *>(entropy.data()), entropy.size() * sizeof(uint32_t)) != OK) {
			reply_error(p_peer, "Secure role assignment initialization failed.");
			return;
		}
		room.match.set_entropy(entropy);
		if (!room.match.add_player(session.id, ss(session.name))) {
			reply_error(p_peer, "Could not create room.");
			return;
		}
		String code;
		do {
			code = cosmic_random_id(6);
		} while (!code.is_empty() && rooms.count(code));
		if (code.is_empty()) {
			reply_error(p_peer, "Secure room-code generation failed.");
			return;
		}
		session.room = code;
		rooms[code] = std::move(room);
		p_peer.wire.send(state(session));
		return;
	}
	if (op == "join" || op == "quick") {
		if (!session.room.is_empty()) {
			reply_error(p_peer, "Leave your current room first.");
			return;
		}
		if (!valid_string(d, "code")) {
			reply_error(p_peer, "Invitation code must be text.");
			return;
		}
		String code = String(d.get("code", "")).strip_edges().to_upper();
		if (op == "quick") {
			for (const auto &entry : rooms) {
				if (entry.second.visible && entry.second.match.phase == cosmic::Lobby && int(entry.second.match.players.size()) < entry.second.match.settings.max_players) {
					code = entry.first;
					break;
				}
			}
		}
		auto room = rooms.find(code);
		if (room == rooms.end()) {
			reply_error(p_peer, "No matching lobby. Check the code or create a room.");
			return;
		}
		if (!room->second.match.add_player(session.id, ss(session.name))) {
			reply_error(p_peer, gs(room->second.match.error));
			return;
		}
		session.room = code;
		p_peer.wire.send(state(session));
		return;
	}
	auto found = rooms.find(session.room);
	if (found == rooms.end()) {
		reply_error(p_peer, "Join a lobby before sending gameplay actions.");
		return;
	}
	Room &room = found->second;
	cosmic::Match &match = room.match;
	if (op == "cosmetic") {
		double color = 0;
		if (match.phase != cosmic::Lobby || !number(d, "color", color) || color != std::floor(color) || color < 0 || color > 14) {
			reply_error(p_peer, "Choose a suit color from 0 to 14 while in the lobby.");
			return;
		}
		session.color = int(color);
		return;
	}
	if (op == "settings") {
		if (match.host != session.id || match.phase != cosmic::Lobby) {
			reply_error(p_peer, "Only the lobby host may change settings.");
			return;
		}
		for (const char *key : { "map", "max_players", "infiltrators", "speed", "kill_cooldown", "tasks", "discussion", "voting", "mode" }) {
			double checked = 0;
			if (d.has(key) && !number(d, key, checked)) {
				reply_error(p_peer, "Match settings must contain finite numeric values.");
				return;
			}
		}
		for (const char *key : { "anonymous", "public" }) {
			if (d.has(key) && d[key].get_type() != Variant::BOOL) {
				reply_error(p_peer, "Voting and privacy flags must be true or false.");
				return;
			}
		}
		double value = 0;
		if (number(d, "map", value)) {
			room.map = bounded_int(value, 0, int(maps.size()) - 1);
			match.map = maps[room.map];
			size_t spawn_index = 0;
			for (auto &p : match.players) {
				cosmic::Point at = match.map.spawns.empty() ? match.map.spawn : match.map.spawns[spawn_index++ % match.map.spawns.size()];
				p.x = at.x;
				p.y = at.y;
				p.ready = false;
			}
		}
		if (number(d, "max_players", value)) {
			match.settings.max_players = bounded_int(value, std::max(4, int(match.players.size())), 15);
		}
		if (number(d, "infiltrators", value)) {
			match.settings.infiltrators = bounded_int(value, 1, 3);
		}
		if (number(d, "speed", value)) {
			match.settings.speed = float(std::clamp(value, 90.0, 260.0));
		}
		if (number(d, "kill_cooldown", value)) {
			match.settings.kill_cooldown = float(std::clamp(value, 10.0, 60.0));
		}
		if (number(d, "tasks", value)) {
			match.settings.tasks = bounded_int(value, 1, 20);
		}
		if (number(d, "discussion", value)) {
			match.settings.discussion = float(std::clamp(value, 0.0, 120.0));
		}
		if (number(d, "voting", value)) {
			match.settings.voting = float(std::clamp(value, 5.0, 180.0));
		}
		if (number(d, "mode", value)) {
			match.settings.mode = bounded_int(value, 0, 1);
		}
		if (d.get("anonymous", Variant()).get_type() == Variant::BOOL) {
			match.settings.anonymous = d["anonymous"];
		}
		if (d.get("public", Variant()).get_type() == Variant::BOOL) {
			room.visible = d["public"];
		}
		for (auto &p : match.players) {
			p.ready = false;
		}
		return;
	}
	if (op == "chat") {
		if (!valid_string(d, "text")) {
			reply_error(p_peer, "Chat message must be text.");
			return;
		}
		if (session.chat_cooldown > 0) {
			reply_error(p_peer, "Wait a moment before sending another chat message.");
			return;
		}
		String text = String(d.get("text", "")).strip_edges();
		auto *p = match.player(session.id);
		if (!p || text.is_empty() || text.length() > 160) {
			reply_error(p_peer, "Chat messages must contain 1 to 160 characters.");
			return;
		}
		for (int i = 0; i < text.length(); i++) {
			if (text[i] < 32 || text[i] == 127) {
				reply_error(p_peer, "Control characters are not allowed in chat.");
				return;
			}
		}
		if (p->alive && match.phase == cosmic::Playing) {
			reply_error(p_peer, "Living players can chat in lobbies and meetings.");
			return;
		}
		room.chat.push_back({ session.name, text, !p->alive });
		session.chat_cooldown = 1;
		while (room.chat.size() > 30) {
			room.chat.pop_front();
		}
		return;
	}
	if (op == "action") {
		if (!valid_string(d, "type")) {
			reply_error(p_peer, "Action type must be text.");
			return;
		}
		String type = d.get("type", "");
		double target = -1, dx = 0, dy = 0;
		if (d.has("target") && !number(d, "target", target)) {
			reply_error(p_peer, "Invalid action target.");
			return;
		}
		if (d.has("dx") && !number(d, "dx", dx)) {
			reply_error(p_peer, "Invalid movement.");
			return;
		}
		if (d.has("dy") && !number(d, "dy", dy)) {
			reply_error(p_peer, "Invalid movement.");
			return;
		}
		if (std::abs(target) > 1000000 || target != std::floor(target) || std::abs(dx) > 1.01 || std::abs(dy) > 1.01) {
			reply_error(p_peer, "Action outside valid bounds.");
			return;
		}
		if (!match.action(session.id, ss(type), int(target), float(dx), float(dy))) {
			reply_error(p_peer, gs(match.error));
		}
		return;
	}
	reply_error(p_peer, "Unknown protocol operation.");
}

void CosmicServer::tick(double p_delta) {
	if (listener.is_null()) {
		return;
	}
	while (listener->is_connection_available() && peers.size() < 128) {
		Peer peer;
		peer.wire.socket = listener->take_connection();
		if (peer.wire.socket.is_valid()) {
			peer.wire.socket->set_no_delay(true);
			peers.push_back(std::move(peer));
		} else {
			break;
		}
	}
	for (auto &entry : sessions) {
		entry.second.idle += p_delta;
		entry.second.chat_cooldown = std::max(0.0, entry.second.chat_cooldown - p_delta);
	}
	for (auto &peer : peers) {
		peer.idle += p_delta;
		peer.credit = std::min(60.0, peer.credit + p_delta * 35);
		std::vector<Dictionary> packets;
		peer.wire.poll(packets);
		for (const auto &d : packets) {
			peer.credit -= 1;
			if (peer.credit < 0) {
				peer.wire.close();
				break;
			}
			peer.idle = 0;
			packet(peer, d);
		}
		if (peer.idle > 15 || (!peer.id && peer.idle > 5)) {
			peer.wire.close();
		}
		if (peer.id && !peer.wire.failed) {
			sessions[peer.id].idle = 0;
		}
		if (peer.wire.failed && peer.id) {
			auto s = sessions.find(peer.id);
			if (s != sessions.end()) {
				auto r = rooms.find(s->second.room);
				if (r != rooms.end()) {
					r->second.match.remove_player(peer.id);
				}
			}
		}
	}
	peers.erase(std::remove_if(peers.begin(), peers.end(), [](const Peer &p) { return p.wire.failed; }), peers.end());
	for (auto &entry : rooms) {
		entry.second.match.tick(float(p_delta));
		bool connected = false;
		for (const auto &p : entry.second.match.players) {
			connected = connected || p.connected;
		}
		entry.second.idle = connected ? 0 : entry.second.idle + p_delta;
	}
	for (auto it = sessions.begin(); it != sessions.end();) {
		if (it->second.idle > 90) {
			leave(it->second);
			it = sessions.erase(it);
		} else {
			++it;
		}
	}
	for (auto it = rooms.begin(); it != rooms.end();) {
		if (it->second.idle > 120) {
			it = rooms.erase(it);
		} else {
			++it;
		}
	}
	broadcast_clock += p_delta;
	if (broadcast_clock >= 0.10) {
		broadcast_clock = 0;
		for (auto &peer : peers) {
			if (peer.id && !peer.wire.failed) {
				peer.wire.send(state(sessions[peer.id]));
			}
		}
	}
}
void CosmicServer::stop() {
	for (auto &peer : peers) {
		peer.wire.close();
	}
	peers.clear();
	if (listener.is_valid()) {
		listener->stop();
		listener.unref();
	}
}
