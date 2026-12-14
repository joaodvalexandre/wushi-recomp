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

## Task 41: the launcher as a template (branch `cloud/2026-12-14-launcher-template`, from `vu1-native`)
Stage 1 of the `GameProfile` is done and tested on Linux (391 checks, the command is in the research note);
`main.cpp` passes `-fsyntax-only` there. Windows check: `scripts\build.cmd -LauncherOnly` (builds the launcher and runs
`launcher_tests`), then start the launcher: nothing should look or behave differently (same title, same Steam shortcut, the
update check and the support report use the same names; the `.mksmslot` export and import still work). Stages 2 to 5 are
designed in the note, not done.
