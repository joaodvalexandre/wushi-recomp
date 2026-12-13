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
