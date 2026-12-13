# Validation record and remaining acceptance

This is a development build. The full production-quality feature set in the Cosmic Deception master brief is not accepted. Only checks supported by retained logs/results count as verified. Package manifests identify the executable, custom runtime template and exact UGN Engine source revision; `Reports/` contains the actual evidence selected during packaging.

## Checks already performed

On December 13, 2026, before adding game functionality:

- The native UGN editor rebuilt successfully on Windows x64 with MSVC and SCons.
- The existing Cosmic Collector native project completed a headless editor import.
- Focused engine tests passed six cases and 71 assertions with no failures.

Original content validation then passed for four connected native map layouts, 80 task stations, 15 safe spawn points per map, 20 task definitions, 41 provenance-tracked assets, 26 valid SVGs and 13 PCM WAV files. The deterministic generator's `--check` command verified all 53 generated content files. These are content integrity checks; they do not establish finished art quality or twenty distinct minigame mechanics.

The expanded focused engine suite subsequently passed eleven cases and 99 assertions, including native-runtime path resolution and deferred documentation shutdown regression tests. Four repeated headless project imports completed with exit zero and no errors. The authoritative standalone C++ model suite passed 1,187 checks, including authored spawn slots, collision, visibility, role privacy, tasks, meetings, sabotage and reconnect behavior. These results exercise engine facilities and deterministic rules; they do not establish all interactive game flows on the final exported executable.

The final exported executable passed 1,155 real dedicated-server localhost checks: 237 with four participants, 324 with ten, and 594 with fifteen. These use independent Python TCP clients against native UGN servers. They cover codes, privacy, room isolation, authoritative movement, roles/tasks, cosmetics, reconnects, visibility, chat, invalid input and a kill/report/vote/victory/rematch cycle. All sixteen defects found in the earlier adversarial run passed their regression checks. `Reports/network-tests.json` binds these results to the executable and harness hashes. WAN conditions and simultaneous native graphical clients remain separate verification scopes.

One actual native graphical client also passed 31 checks with three independent Python peers. PID-scoped keyboard messages exercised the real menu, public-room creation, ready/start, physical-key movement, meeting/discussion/voting, leave/host migration and clean exit. Authoritative movement was observed on the server. Its report and passing logs are under `Reports/native-client-verified/`. This checks one native client; it does not establish four simultaneous native graphical clients, physical mouse input or human usability acceptance.

Python packaging/validation scripts pass syntax compilation and the repository's configured Ruff checks. The PowerShell build script parses without syntax errors. Archive regression checks passed for an AMD64 PE import inspection, a valid archive roundtrip, rejection of a tampered archive payload and rejection of an invalid executable. Native mirror-sync regression checks preserved the original content bytes, mirrored a task-station edit, applied a parent translation and rejected an unsupported parent rotation.

Twenty native task mouse controls passed 120 cases across all twenty kinds and six reference values using mouse press/motion/release and hold timers. The exported native smoke also edited a station and floor polygon in each of the four maps, packed and saved those native scenes, reopened them and verified that the gameplay geometry and station edits persisted. Native preferences passed a save/reload roundtrip. The smoke and task reports bind these checks to the executable SHA-256; they do not substitute for human usability review.

## Current implementation and verification limits

The current source renders ordinary native map scenes through an isolated UGN `SubViewport` and uses original character atlas artwork. It includes menu/game music and sound effects, saved preferences and keybindings with backup recovery, bounded TCP framing and authoritative rules, cryptographic randomness for hidden-role selection, and recipient-specific state. Eight native rendered captures passed with clean logs: menu, practice, settings, all four maps and a task interface. Three native profile checks passed: valid preference save/reload, corrupted-primary recovery and missing-primary recovery. Reports under `Reports/visual-hidden/` and `Reports/profile-verified/` include executable and log/image hashes. Capture windows were hidden only after verifying their spawned process IDs. Captures stage real runtime screens; they do not constitute a complete physical-input usability review or audio-quality acceptance.

Task controls cover circuit dragging, spectral sliders, reactor output allocation, sample memory, memory block/cargo sorting, valve rotation, contaminant removal, compass bearings, relay tracking, scrubbing, breaker patterns, cipher entry, battery charging, gravity thrusters, waveform tuning, measured fuel pumps, irrigation, seal locking and diagnostic probes. The server validates ordered proof tokens, timing, assignment and proximity. It does not independently observe the client's physical mouse gestures or prevent an automated client from generating valid proofs.

Native scene authoring uses the existing UGN editor. Editor Play for the C++ runtime requires revision `bae687215ddda954be9896930f4085ff61a22857` or a compatible later version, which adds `application/run/runtime_executable`. The editable template must use `disable_path_overrides=no`. Older editors can inspect ordinary authoring scenes but do not support that Play integration.

The dedicated source repository includes the exact engine additions as `publishing/ugn-engine-cosmic.patch` against publicly reachable engine base `1858e4d0abbc885b33a37d5d70ecf422ef3000fc`. `publishing/prepare_engine.py` verifies the resulting engine source trees. Rebuilding does not require fetching the unpublished extension commit IDs above. See `publishing/BUILDING.md` for the isolated dependency and editor procedure.

## Build-specific evidence

`Reports/build-info.json` records the exported executable and native template SHA-256 values, engine revision, build arguments, whether a native compilation ran during that invocation and any dirty paths. `Reports/smoke.json` records the exported native smoke result and binds it to the executable hash. Other reports are included only when provided as actual evidence. The archive packager refuses mismatched smoke/build hashes.

`package-verification.json` beside the ZIPs records archive CRC and per-payload manifest verification. Successful packaging checks archive integrity and source completeness; it does not imply final gameplay acceptance.

Both distribution archives also passed actual safe extraction and payload-hash checks. On the current Windows host, the extracted executable passed native smoke, the project imported in the generic editor with zero diagnostics, and the raw project template ran against the extracted native scenes. The extracted C++ project rebuilt successfully with MSVC/SCons, and that rebuilt game passed all native smoke checks. The external distribution-check report records the exact ZIP hashes; physical editor interaction and a clean Windows installation remain separate acceptance work.

The combined `Cosmic-Deception-Complete-Windows-x64.zip` has a separate verification report identifying its exact SHA-256, payload integrity, renamed game launch, editable-project import, native runtime launch and extracted-source rebuild. That report is a separate release asset to avoid putting a self-referential ZIP hash inside the ZIP. The combined bundle includes eight screenshots and the prior input-archive reports. Its name describes the game-and-source bundle; the game remains a preview.

## Remaining acceptance

The following require implementation, direct review, or additional evidence before a production release. A row remains open until its complete scope has been exercised:

| Area | Required acceptance evidence |
| --- | --- |
| Menus and first launch | Complete the full interactive tutorial and retained progress; manually verify every implemented menu, accessibility path and error state. Friends currently explains a pending service. |
| Multiplayer | Extend the passing 4/10/15 TCP-client and one-native-client keyboard-flow regressions with simultaneous multi-client graphical matches and physical mouse interaction. |
| Online services | Implement/deploy regional public discovery, hardened authentication/session transport, optional UGN accounts and guest upgrades. |
| Core match | Verify complete native player flows for hidden roles, tasks, eliminations, reporting, sabotage/repair, meetings, votes/ties, ghosts, wins and rematches; add the remaining sabotage types. |
| Task controls | Run the 120 native mouse-input cases and independent usability tests across all twenty task types, then exercise server proof acceptance/rejection in real sessions. |
| Four maps | Review native scene visuals, collisions, lighting and interaction placement; implement unique environmental hazards/mechanics and balance travel/visibility at different player counts. |
| Alternate modes/roles/AI | Implement advanced special roles; verify Classic, hide-and-seek and practical AI objective/navigation behavior in native gameplay. |
| Social features | Implement friends, party/room invitations, recent players, quick chat, muting, blocking, reporting and privileged moderation; verify living/ghost communication restrictions. |
| Profiles/progression | Extend basic guest preferences/statistics with outfits, unlocks, achievements, match history, daily challenges, optional accounts/cloud saves, recovery and migrations. |
| Presentation/settings | Extend the passing native captures and profile recovery checks with physical input, audio review, all transitions, remaining graphics/accessibility controls and localization. |
| Staff workflow | Extend the passing native edit/save/reopen, extracted import/runtime and source rebuild checks with physical editor Play and staff boundary/task usability tests. Keep native wall mirrors consistent with edited floor geometry. |
| Security/operations | Extend the passing adversarial/fuzz/hidden-state checks with production threat review, privileged tools, AFK policy, durable logging, monitoring, capacity, server backups and restore drills. |
| Network reliability | Test WAN delay/loss, disconnect/reconnect, restarts and long-running multi-room load; local TCP checks do not establish those conditions. |
| Windows delivery | Verify final interactive exported startup/gameplay and archive extraction, then test a clean supported Windows installation with no developer tools and compatible drivers. |
| Releases | Run CI and verify both archives independently. Publish stable only after the full production acceptance scope is complete. |

## External blockers

No production internet endpoint, DNS/TLS deployment, service credentials, account provider, cloud persistence service or moderation operation was supplied. Local dedicated-server work can be verified independently. It cannot honestly establish a publicly available regional service or cloud account recovery.

A clean Windows installation and a second physical network host are separate test environments. Local headless processes are useful regression evidence and do not substitute for those checks. Do not publish this development build as a stable production release based solely on its automated smoke or packaging checks.
