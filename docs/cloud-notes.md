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

## Board
Nothing changes.
