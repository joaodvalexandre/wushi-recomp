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

# Cloud notes - 2026-12-14, task 42 (install-time recompile): done (research)

Branch `cloud/2026-12-14-install-recompile` (from origin/vu1-native). Only a note: `docs/research/2026-12-14-install-time-recompile.md`.
Verify on Windows: nothing to run; the open spikes are listed in its section 6 (clang-cl with import libs made from `.def`
files, zig cc, timing on a 4-core PC). The Build Tools licence post and the LLVM licence text were not read.

## Board
Nothing changes (research, nothing measured).
Board (session summary): the artifact tools were not available in this cloud session, so the board was not edited. Lines the
local session may apply: Linux test count 579/579 (hook-api to native-review chain) and `vu1n_tests` 44 cases / 2172 checks
passing on Linux; the code-entry matcher bug fixed (task 39). Nothing seen in the game: no percentage changes.
