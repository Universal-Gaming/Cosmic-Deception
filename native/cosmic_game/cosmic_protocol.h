#pragma once

#include "cosmic_model.h"

#include "core/io/stream_peer_tcp.h"
#include "core/io/tcp_server.h"
#include "core/variant/dictionary.h"

#include <deque>
#include <map>
#include <string>
#include <vector>

// Bounded, nonblocking JSON frames. The transport never accepts a client player ID.
struct CosmicWire {
	Ref<StreamPeerTCP> socket;
	std::string incoming;
	std::string outgoing;
	size_t sent = 0;
	bool failed = false;
	void send(const Dictionary &p_packet);
	void poll(std::vector<Dictionary> &r_packets);
	void close();
};

Dictionary cosmic_snapshot(const cosmic::Match &p_match, int p_viewer);
String cosmic_random_id(int p_bytes);

class CosmicServer {
	struct Session {
		int id = 0;
		int color = 0;
		String token, name, room;
		double idle = 0;
		double chat_cooldown = 0;
	};
	struct Peer {
		CosmicWire wire;
		int id = 0;
		double idle = 0;
		double credit = 60;
	};
	struct Chat {
		String name, text;
		bool ghost = false;
	};
	struct Room {
		cosmic::Match match;
		int map = 0;
		bool visible = true;
		double idle = 0;
		std::deque<Chat> chat;
	};
	Ref<TCPServer> listener;
	std::vector<Peer> peers;
	std::map<int, Session> sessions;
	std::map<String, Room> rooms;
	std::vector<cosmic::Map> maps;
	int next_id = 1;
	double broadcast_clock = 0;
	void packet(Peer &p_peer, const Dictionary &p_packet);
	void reply_error(Peer &p_peer, const String &p_text);
	void leave(Session &p_session);
	Dictionary state(const Session &p_session) const;

public:
	Error listen(int p_port, const String &p_bind, const std::vector<cosmic::Map> &p_maps);
	void tick(double p_delta);
	void stop();
	~CosmicServer() { stop(); }
};
