# Cosmic Deception Windows x64 preview

This is a playable UGN Engine development preview. The complete production game is unfinished. `Cosmic-Deception-Complete-Windows-x64.zip` combines the standalone Windows game, editable native project, source, original assets, screenshots, build information, license notices and actual test evidence. The word “Complete” in the bundle name does not establish feature completion.

The verified standalone executable is packaged as CosmicDeception.exe without changing its bytes. The release manifest, build information and SHA-256 sidecar identify the exact tested binary and combined archive; report scopes remain explicit.

## Implemented preview scope

- Four native maps: Nebula Vanguard, Lunar Outpost 7, Blackstar Station and Crimson Colony, with editable floor geometry, collision boundaries, spawn markers and task stations.
- Native menus, original field-pilot artwork, directional animation, cosmic gradients, music and interaction audio.
- A separate authoritative TCP server with public/private rooms, invite codes, host settings, ready/start, movement validation, reconnect handling and recipient-specific visibility/role state.
- Classic and hide-and-seek rules, offline practice with navigating AI, tasks, sabotage, eliminations, ghosts, reports, meetings, voting, victory conditions and rematches.
- Twenty task controls, saved guest preferences/keybindings and local backup recovery.

## Actual local test evidence

The retained reports identify the tested executable and source/harness hashes. They record 1,187 authoritative model checks; 1,155 native-server checks with 4, 10 and 15 independent Python TCP participants; 120 native task mouse/timer cases; 31 checks with one actual native graphical client and three Python peers; eight native rendered captures; three profile persistence/recovery checks; and 11 focused engine cases with 99 assertions. Native station/floor edits survived packing, saving and reopening on all four maps.

Both earlier distribution archives passed CRC, manifest, payload-hash and safe-extraction checks. The extracted game launched, the editable project imported with zero diagnostics, its raw native template ran against the extracted scenes, the extracted C++ source rebuilt, and the rebuilt executable passed native smoke. The new combined bundle requires its own retained integrity, extraction and launch checks; earlier ZIP checks do not automatically certify a differently named archive.

## Limitations

Production internet hosting, regional discovery, encrypted/authenticated account transport, optional UGN accounts and cloud saves are not deployed. Friends, parties, invitations beyond room codes, blocking, reporting and privileged moderation remain unfinished. Advanced roles, extended outfits/cosmetics/progression/challenges, a full interactive tutorial, unique map hazards, additional sabotage types, localization and further accessibility/graphics settings remain open.

Task completion validates ordered proofs, timing, assignment and proximity; it does not prevent a modified client from automating valid proofs. Native keyboard control testing does not certify physical mouse input, four simultaneous graphical clients or human usability. WAN latency/loss, long-duration load, server restart/recovery, clean Windows installations, broader graphics-driver coverage, audio-quality review and final map/presentation balance remain unverified.

The GitHub release must be marked as a prerelease/preview, with these limitations visible in its body and in `docs/VALIDATION.md`. No Steam integration or additional editor distribution is included. The existing UGN Engine editor and Preview 5 releases are unchanged; no engine main-branch merge is authorized.
