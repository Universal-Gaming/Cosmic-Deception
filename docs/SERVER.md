# Dedicated server operation

The same native UGN executable runs the client and a separate headless authoritative server process. A room host is a lobby permission holder; the dedicated process owns match rules. Do not treat a host player's client as an authoritative server.

The current service implements bounded newline-delimited JSON over the engine's native TCP streams. It validates phase, player identity, movement intent, geometry, action targets, proximity, cooldowns and task proof order. Cryptographic randomness is used for hidden-role selection and session material. Recipient-specific state must preserve hidden information, and adversarial tests must be rerun whenever serialization or session rules change.

TCP framing and random session tokens do not establish encrypted internet transport, platform account authentication, durable cloud storage or a production abuse response. Those remain separate implementation/deployment requirements. The task server checks ordered proof tokens and timing/proximity; a modified client can automate its UI and generate those tokens, so this is not proof of a physical mouse interaction.

For local testing:

```powershell
UGN-Cosmic-Deception.exe --headless -- --cosmic-server --port=27870 --bind=127.0.0.1
```

The default loopback bind deliberately limits the development service to the local computer. Start clients separately and connect to `127.0.0.1:27870`. Multiple rooms must remain isolated within the server process. Retain its logs when testing joins, invites, hidden roles, illegal actions, disconnects and cleanup.

An explicit `--bind=*` opens listening interfaces for LAN/deployment testing. Firewall, routability, publicly trusted TLS, authentication, account persistence, operational monitoring and abuse handling require their own configured deployment and validation. A successful localhost session does not establish those services. No production credentials are embedded in this source tree.

## Validation sequence

1. Run deterministic model tests before starting the server.
2. Launch a new dedicated process with an isolated test port.
3. Connect 4, 10 and 15 independent clients and check names, room membership and private invite codes.
4. Inspect per-client snapshots for hidden role leakage. Exercise invalid phase/proximity/cooldown/task/vote inputs and cross-room actions.
5. Test disconnect/reconnect, host departure, capacity limits, stale clients and empty-room cleanup.
6. Repeat with controlled delay/loss and server restarts in a separate network test environment.

Record the actual executable SHA-256, command line, participant count, elapsed time, assertions, failures and limitations in a machine-readable result. Include that result through `package_game.py --evidence path` so reviewers can identify exactly which executable was tested.

The final localhost integration run passed 1,155 checks on the packaged executable: 237 for four participants, 324 for ten and 594 for fifteen. All sixteen previously identified adversarial defects passed regression checks. Coverage includes synchronized cosmetics, hidden-state/ghost/visibility filtering, reconnects, room isolation, forged identity attempts, type/range/UTF-8 validation and a complete kill/report/vote/rematch cycle. These participants are independent Python TCP clients connected to native UGN servers. The included report's executable and harness SHA-256 values identify the tested build; a different binary requires a new run.

A separate native-client regression passed 31 checks with one real graphical UGN client and three Python peers. It used keyboard messages only within the spawned game process to exercise menu/lobby controls, movement, meetings, voting and leave/exit. Native window mouse hover and simultaneous multi-native-client sessions remain separate tests.

## Deployment acceptance still required

Production internet hosting, regional matchmaking, fully hardened recoverable sessions, optional UGN accounts/cloud saves, friends and party services, moderation, durable reporting, AFK policy, monitoring, capacity planning, backups and verified server restore procedures remain open work unless the build's validation evidence explicitly proves them. Local preference backup recovery does not constitute server or cloud recovery. WAN delay/loss, load/balance and restart testing still require suitable environments and retained results.
