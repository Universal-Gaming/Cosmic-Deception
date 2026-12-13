# UGN: Cosmic Deception

Original Windows x64 social-deduction game built with the native UGN Engine.

**Preview 1: production development is unfinished.** The release filename contains
`Complete` because it bundles the Windows game and editable project together. It
does not mean the production feature set is complete. Read [the limitations](docs/VALIDATION.md).

[Download the Windows preview bundle](https://github.com/Universal-Gaming/Cosmic-Deception/releases/download/v0.1.0-preview.1/Cosmic-Deception-Complete-Windows-x64.zip)

Extract the ZIP and run `CosmicDeception/Game/CosmicDeception.exe`. Offline Practice
works without a server. Online play requires a separate dedicated server; no
production regional/account service is deployed.

## Editable source and rebuilding

The native project is `project.orblit`. Source, maps, procedural artwork/audio,
asset provenance, game components and tests are in this repository. Build outputs
and runtime executables are included in the release bundle, rather than Git.

See [BUILDING.md](publishing/BUILDING.md) and
[engine compatibility](publishing/engine-compatibility.json). The dependency helper
checks out an existing public UGN Engine revision and applies the supplied source
patch locally. It does not push to the engine repository, merge engine main,
replace an installed editor or change Preview 5 releases.

```powershell
python publishing/prepare_engine.py --destination _engine
```

Build the compatible editor in that dependency checkout, then build the game with
`tools/build_game.ps1` using explicit `-EngineRoot` and `-EditorExe` arguments.
The complete instructions and reproducible CI configuration are included.

## Validation

The preview has native model, networking, task-input, GUI-client, rendered-screen,
profile-recovery and extracted-project build checks. Actual binary-bound results,
build information and screenshots are inside the release bundle. Their scopes do
not establish WAN reliability, simultaneous graphical clients, clean Windows
installation support or production feature completeness.

```powershell
python tools/test_model.py --output Build/model-tests
python tools/validate_content.py
```

## Licenses

Preserve [LICENSE.md](LICENSE.md), [asset provenance](ASSET_LICENSES.md), and the
engine/dependency notices. UGN branding is provided for this UGN project. No Steam
integration or separate editor package is included in this game release.
