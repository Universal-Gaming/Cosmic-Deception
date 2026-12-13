# Dedicated Cosmic Deception source handoff

This directory accompanies the independently editable Cosmic Deception game source. The game remains a preview. A ZIP with “Complete” in its filename describes the combined game/source bundle, not completed production acceptance.

The dedicated repository should contain `project.orblit`, `main.oscn`, `assets/`, `content/`, `maps/`, `native/`, `tests/`, `tools/`, `docs/`, licensing, and this `publishing/` directory at its root. Commit original sources and procedural generators. Keep imported caches, build outputs, profiles, tokens, `_engine/`, and generated runtime executables out of Git. The release bundle can include the verified raw runtime so staff can use editor Play after updating their local editor from the pinned source.

`engine-compatibility.json` pins the public UGN Engine dependency to `1858e4d0abbc885b33a37d5d70ecf422ef3000fc`. The adjacent `ugn-engine-cosmic.patch` reconstructs the tested engine source changes locally, including native runtime Play, documentation shutdown guards, audio cleanup, and the prior controller refinements present in the validated engine. `prepare_engine.py` checks the patch checksum, exact source hashes and reconstructed Git tree IDs.

Use an isolated dependency checkout. Preparing that checkout does not update an installed UGN editor, merge into the engine main branch, push engine changes, or alter Preview 5 releases. The helper never resets, checks out, fetches, stages or commits an existing checkout. Already compatible checkouts are verified without changes; incompatible dirty checkouts are refused.

See [BUILDING.md](BUILDING.md) for the dedicated-repository workflow and [preview-release-notes.md](preview-release-notes.md) for the publication scope. Preserve the existing engine and dependency notices with both source and binary distributions.
