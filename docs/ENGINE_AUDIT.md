# UGN Engine capability audit

Audit date: December 13, 2026. Baseline source revision: `6cc4245a` (resolve the full revision through the build record). No replacement engine is needed for this implementation.

## Verified baseline

The existing native editor was rebuilt on Windows x64 using MSVC, Python/SCons and the established minimal engine-module flags. SCons completed successfully. The rebuilt editor's focused native test command passed six cases and 71 assertions with no failures:

```powershell
bin/orblit.windows.editor.x86_64.console.exe --headless --test --test-case="*[Gradient]*,*[GradientTexture]*,*[Entity2D]*,*[NetworkSession]*"
```

The existing `samples/ugn-starters/cosmic-collector` project also completed a headless editor import successfully. Those checks establish the engine baseline; they are separate from Cosmic Deception gameplay acceptance.

The later expanded focused suite passed eleven cases and 99 assertions. Engine revision `bae687215ddda954be9896930f4085ff61a22857` adds the native desktop Play setting `application/run/runtime_executable`, allowing the existing editor to launch the game-owned runtime template against the editable project. The subsequent `a9af651a` revision guards deferred documentation callbacks during editor shutdown; four repeated imports passed after that fix. Use the exact engine revision recorded in the package build report. The custom template must use `disable_path_overrides=no`; ordinary authoring scenes remain standard native content.

## Existing native facilities

| Requirement | Evidence in engine source | Consequence |
| --- | --- | --- |
| Native project/editor format | `project.orblit`, `.oscn`, `.ores`, `.ograph`; `engine/editor/` | Keep maps in ordinary native scenes. |
| 2D rendering and collision | `engine/scene/planar/`, native sprites, cameras, character/static bodies and shapes | No external renderer or collision engine is needed. |
| Input, UI and animation | `engine/core/input/`, `engine/scene/ui/`, animation/sprite systems | Use native controls and input events. |
| Gradients | `Gradient`, `GradientTexture2D` under `engine/scene/resources/` | Existing configurable RGBA stops and linear/radial fills can produce cosmic branding. |
| Audio and resources | Native audio players, WAV import, `ResourceLoader`/`ResourceSaver` | Original procedural audio and SVG assets remain native resources. |
| Graph/C++ scripting | `engine/modules/scripting/graph_script/` and C++ `custom_modules` | Game code can be compiled independently of engine internals. |
| Networking | Core TCP/UDP/TLS APIs and optional ENet/WebSocket/scene-multiplayer modules | A game authority and service layer are still required. |
| Windows export | Existing Windows export platform, custom templates and embedded resource packs | Build the game module into its own runtime template. |
| Map editing | Native 2D canvas, polygon, collision, light and marker editing | Existing editor can open and save authoring scenes. |

`NetworkSession` supplies a basic dedicated/lobby/ready/start flow, but it does not provide production matchmaking, session recovery, multi-room gameplay authority, player accounts, moderation or cloud persistence. Those requirements cannot be inferred from the transport's existence or its focused tests.

## Integration choices

Cosmic Deception uses a game-owned C++ module through `custom_modules`, keeping the engine reusable. A bootstrap attaches runtime services to the project's marked scene, following the repository's established native-game integration pattern. Maps serialize standard native classes and metadata, allowing the existing generic editor to inspect and save them without custom class imports. The exported game template contains the game module.

Authoritative rules are independent of native rendering APIs so they can be tested directly. Client input must be treated as bounded intent and validated against server phase, identity, geometry, proximity, cooldowns and task state. Hidden roles require recipient-specific snapshots; native networking alone does not protect them.

The approved engine artwork is `branding/ugn-engine-approved.png`; its original bytes remain unchanged. `branding/README.md` records that approval. Original procedural game content is documented separately in `ASSET_LICENSES.md` and `assets/manifest.json`.

## Native editor Play improvement

The initial generic editor could open standard game scenes but its Play command
always launched another copy of the editor executable. A game module compiled
only into a game-owned export template therefore did not execute through Play.

Reusable engine commit
`bae687215ddda954be9896930f4085ff61a22857`
adds the optional `application/run/runtime_executable` project property. An empty
value preserves the existing launch behavior. A configured `res://` path or
relative path resolves against the project directory; an absolute path also
works. The editor validates the file and forwards its normal project, scene,
debugger, movie and instance arguments directly to that executable. Stop still
tracks the launched process. Missing or non-executable templates produce errors.

This is the minimum compatible editor source revision for Cosmic Deception's
native Play workflow. Staff can keep using the existing editor installation by
updating its executable to an editor built from that revision or later. Older
generic editors can still inspect standard map scenes but ignore the new Play
property and cannot execute the game-owned native module through that route.
No additional editor distribution is included in the game packages.

The project's setting points to `res://runtime/cosmic_debug.exe`. That template
must be built with `disable_path_overrides=no` and without an embedded game pack
to load current editable scenes and assets. Native C++ changes require a template
rebuild. Export template selection remains in `export_presets.cfg`, independent
of the editor Play setting. See the engine's `docs/NATIVE_RUNTIME_PLAY.md` and
the project's `STAFF_EDITING.md` for the complete staff workflow.

Existing gradient facilities already satisfy the engine-side linear/radial,
RGBA color-stop and animated-property requirements. They were reused instead of
adding a duplicate gradient implementation. Game authority, UI and content remain
in the game-owned module; the engine does not depend on Cosmic Deception.

## Official feature benchmark review

Official references were accessed on December 13, 2026:

- [Among Us official game page](https://www.innersloth.com/games/among-us/)
  describes 4–15-player sessions, tasks and ejection victories, hidden opponents,
  reports/emergency meetings, voting, sabotage, vents and door locking. Its
  current page also highlights the Influencer ghost role.
- [2026 Roadmap, Part 2](https://www.innersloth.com/2026-roadmap-part-2/),
  published August 1, 2026, discusses additional role development, a match
  information guide covering lobby rules and role probabilities, and cosmetics.
  Roadmap plans are not treated as proof that every announced feature had
  shipped by the access date.

These sources inform the breadth of the comparison; the user's master brief
defines this project's acceptance requirements. Core rules alone do not establish
parity with a mature multiplayer product's matchmaking, host controls, roles,
tasks, communication, accessibility, persistence, operations or presentation.
All maps, field-pilot designs, task interfaces, code, illustrations and audio are
independently developed. No proprietary game assets, maps, character art or source
code were imported from the benchmark.

## Verification boundaries

A native source build does not establish production runtime quality. A native scene import does not establish map balance or save/edit/rebuild acceptance. Headless localhost clients do not establish latency, packet-loss, internet hosting, platform account security or clean Windows compatibility. These require independent evidence recorded in `VALIDATION.md`.
