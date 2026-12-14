# Cloud notes - 2026-12-13, task 33 (`.mksmslot` in save_tool.py)

Branch `cloud/2026-12-13-mksmslot`, from `origin/vu1-native`.

## Done
- `tools/save_tool.py`: `export-slot`, `import-slot`; AGENTS.md table updated.
- Tests in `tools/tests/test_save_tool.py`, including a byte-for-byte comparison with the launcher's `saves.cpp`
  (compiled with g++ by the test, skipped when there is no compiler).

## Verify on Windows
`python -I -m unittest discover -s tools/tests` (the C++ comparison is skipped without a compiler on PATH);
`python tools/save_tool.py export-slot game\mc0\BESLES-53524\BESLES-53524 1 test.mksmslot`, then import it in the
launcher's Saves page.

# Cloud notes - 2026-12-13, task 32 (pad bindings review)

Branch `cloud/2026-12-13-pad-review`, from `origin/vu1-native`.

## Done
- `patches/0110-pad-read-review.patch` (compose/deviceAfter split, three fixes) with a test in `pad_input_tests.cpp`;
  `ps2x_tests` 557/557 on Linux with every patch applied.
- `docs/research/2026-12-13-pad-bindings-review.md`.

## Left / for the owner
The held-key-across-a-menu-change behaviour and the wall-clock 250 ms window (see the research note).

## Verify on Windows
`scripts\build.cmd -Tests`; in Ko-op press buttons on pad 2: player 1's prompts must stay on the keyboard's icons;
unplug the gamepad: the prompts return to the keyboard.

# Cloud notes - 2026-12-13, task 29 (GS hardware renderer research)

Branch `cloud/2026-12-13-gs-hw-renderer`, from `origin/vu1-native`. Research only, no code.

## Done
`docs/research/2026-12-13-gs-hardware-renderer.md`. Limit: PCSX2's code could not be fetched from the cloud, so its
parts are from knowledge (marked M/L in the note).

## Verify on Windows
Open the PCSX2 files named in the note's feature table and correct any name that moved; run the six cheap checks at
the end of the note on a `MKSM_GS_DUMP`.

# Cloud notes - 2026-12-13, task 30 (OpenShao ideas): blocked

Branch `cloud/2026-12-13-openshao-ideas`. Fetching github.com/OAleex/OpenShao was refused from the cloud, so nothing
of theirs was read; task 30 is marked [!]. The note holds our side and a reading checklist. To finish: paste or clone
OpenShao locally and run the task on Windows, or give the cloud run the files.

## Board
Nothing changes.

## Task 40: the VU translator into the fork's tree, design and first step (branch `cloud/2026-12-14-vu-translator`, from `vu1-native`)
Done on Linux: `cmake -S tools/vu1gen -B /tmp/vubuild -G Ninja && cmake --build /tmp/vubuild && /tmp/vubuild/vu1gen/vu1n_tests`
prints `44 cases, 2172 checks, 0 failed checks`. Windows check: `scripts\build.cmd` still builds (only a GCC/Clang branch
of `tools/vu1gen/cmake/targets.cmake` changed) and `scripts\build.cmd -Tests` still runs `vu1n_tests`. The move into the
fork is designed, not done (see the note's order of work).
