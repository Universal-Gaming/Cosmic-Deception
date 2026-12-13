# Building the dedicated source repository

Cosmic Deception uses UGN Engine as its native application, rendering, input, UI, audio and scene runtime. Windows x64 rebuilding requires Python 3.10 or later, SCons 4.11.1, Visual Studio C++ Build Tools and a Windows SDK. The exported game does not require development tools to launch.

From the dedicated game repository root:

```powershell
python -m pip install scons==4.11.1 zstandard
python publishing/prepare_engine.py --destination _engine
New-Item -ItemType File -Path _engine/.oignore -Force | Out-Null
```

The helper clones the public engine repository at exact base commit `1858e4d0abbc885b33a37d5d70ecf422ef3000fc`, detaches that new dependency checkout, validates and applies `publishing/ugn-engine-cosmic.patch`, and verifies the materialized source trees. The resulting engine tree is `3f27e9a747881b99af1ffe6f7996e37db58a0685`, matching the validated engine additions through `a9af651a35385719cffb577a4b2516803a94d3b9`. The checkout remains based on the publicly reachable commit with an explicit local overlay; the unpublished extension commits need not be fetched or pushed.

Keep `_engine/` ignored by the game repository. After preparation, an `_engine/.oignore` file prevents the game editor from scanning the dependency's source/build outputs. Create that marker after patch preparation, because a pristine existing dependency checkout is required before applying the overlay.

Build a compatible local editor from the isolated dependency:

```powershell
python -m SCons -C _engine -f build_engine.py platform=windows arch=x86_64 target=editor tests=yes accesskit=no d3d12=no angle=no vulkan=no redirect_build_objects=no optimize=none debug_symbols=no use_static_cpp=yes modules_enabled_by_default=no module_controllers_enabled=yes module_graph_script_enabled=yes module_physics_spatial_enabled=yes module_physics_planar_enabled=yes module_freetype_enabled=yes module_svg_enabled=yes module_text_system_fallback_enabled=yes module_zip_enabled=yes module_etcpak_enabled=yes module_raycast_enabled=yes -j4
```

Then build and smoke-test the game:

```powershell
python tools/generate_content.py --check
python tools/validate_content.py --output Build/content-validation.json
python tools/test_model.py --output Build/model-tests
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/build_game.ps1 -EngineRoot _engine -EditorExe _engine/bin/orblit.windows.editor.x86_64.exe -Smoke
python tools/test_network.py --exe Build/UGN-Cosmic-Deception.exe --output Build/network-tests.json
```

The PowerShell policy argument affects only that process. It does not change machine policy. The native module is supplied through an absolute `custom_modules` path to this project's `native/` directory. The custom runtime template must retain `disable_path_overrides=no` for editor Play against editable scenes.

Open `project.orblit` in the compatible local editor. The project setting `application/run/runtime_executable` points at `res://runtime/cosmic_debug.exe`. Ordinary native maps can be edited in a generic UGN editor; running the game through Play requires the patched runtime-selector support. Do not replace a user's installed editor binary or package another editor with this game.

Use `--engine-root _engine` for `tools/package_game.py` and fresh `Build/` output directories for profile and render tests. The standalone tooling prunes `_engine`, ignored caches and `.oignore` subtrees when validating authored resources. `python -m unittest discover -s tests -p test_source_layout.py -v` verifies the dependency exclusions and missing-resource protections. Procedural branding generation can reuse the exact approved logo already stored in `assets/branding/`.

## Dedicated CI requirements

Check out the game source and the pinned engine dependency separately. Do not reuse the old engine-repository workflow unchanged: its `games/cosmic-deception/` paths and local `.github/actions/setup-scons` action assume an engine checkout at the workflow root. Install Python/SCons directly or reference the setup action from the isolated engine checkout. Prepare and verify the overlay before building. Run engine, content, model, exported smoke and separate-process network checks, then verify archive extraction and source rebuilding. GUI input/capture checks require a Windows graphics environment and must remain scoped to their spawned game windows.

Publish only the dedicated game repository and its release assets. Do not update the engine's main ref, installed editor, existing tags or Preview 5 release assets. Existing engine changes remain a versioned dependency patch until an engine merge receives explicit approval.
