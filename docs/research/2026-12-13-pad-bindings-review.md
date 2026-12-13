# Review of the pad bindings (patches 0096-0100), 2026-12-13 (cloud)

Read: `ps2xRuntime/include/runtime/ps2_pad_bindings.h`, `ps2xRuntime/src/lib/ps2_pad.cpp` (`PSPadBackend::readState`),
`ps2xTest/src/pad_input_tests.cpp`, and the callers (`Kernel/Stubs/Pad.cpp` `scePadRead`, `src/mksm_overrides.cpp`
`markMenuOpen`). Verified by tests on Linux (557/557 pass); the real keyboard and gamepad were not touched.

## What was done

`readState`'s button, stick and Esc logic moved, byte for byte, into `PS2PadBindings::compose` (header, a template on
a source with `keyDown`, `padDown`, `axis`), and the "which device was used last" rule into `deviceAfter`. The raylib
calls stay in `ps2_pad.cpp` (`RaylibSource`). Patch `0110` does this and the two fixes below; the new test
"pad read: keys, menu bindings, stick keys, Esc context and the device used last" drives both with a fake source.

## Findings

Fixed (patch 0110, certain from the code, tested):

1. **Player 2's gamepad changed the prompts' device.** `readState` ran the "device used last" update for every port,
   so in Ko-op/Versus player 2 pressing a button on the second gamepad made `lastInputDevice()` Gamepad (and
   `lastGamepadName()` that pad's name) for player 1, who plays on the keyboard. Now only port 0 decides.
2. **A gamepad that went away left the prompts on the gamepad.** The device only changed when a key or a gamepad
   input was used, so after the pad was unplugged the prompts kept showing it (and a different pad plugged in later
   kept the old name, which is refreshed only on a change of device). Now a read of port 0 with no gamepad available
   hands the prompts back to the keyboard; the next gamepad input names the new pad.
3. A gamepad button bound to a stick direction (`controls.lstick_up = PAD_NORTH`) pushed the stick but did not count
   as "gamepad used". It does now.

Checked, behaves as designed (covered by tests, nothing changed):

- A key bound to two actions presses both (also a stick key that is a button's key, in play).
- Esc is no binding's (`parse` drops it); it presses the button for the place where its press began and keeps it
  while held, also when a menu opens meanwhile; released, the context is forgotten. Port 1 never sees it.
- Opposite stick keys together leave the stick as the gamepad has it (centre without a gamepad).
- The "gamepad used" limit is a stick radius over 0.5 (exactly half is not used); a full deflection is byte 1 or 255,
  never 0, so the game sees no 0x00 end from a gamepad stick (the keys give 0x00/0xFF).
- Stick keys do not apply in menus; there W is the d-pad's Up.

Not fixed, for the owner (behaviour, needs the game to judge):

- **A key held across a menu change acts in the new context at once.** W held in play (stick up) when the pause menu
  opens is the d-pad's Up in the menu: one cursor move can follow. The reverse, closing a menu with W held, presses
  the d-pad's Up in play for up to 250 ms (the window still counts as menu): the d-pad in play is the fatality input
  and the minimap. A fix would latch keys that were down at the switch until released (as Esc's context does);
  untested in the game, so not done.
- **The 250 ms window is wall-clock** (`markMenu`, `steady_clock`) and the game marks a menu per drawn frame. Below
  4 frames a second (a long load with a menu up) the window runs out between two marks and the bindings flip to
  gameplay for a read. The same window exists twice (`ps2_pad.cpp` and `menuOpen()` in `mksm_overrides.cpp`).
- **Drift** below half a stick passes to the game unchanged (raylib applies no dead zone to `GetGamepadAxisMovement`);
  only the device switch ignores it. A stick resting above half keeps `lastInputDevice` on the gamepad whenever no key
  is down.
- **Threads.** `readState` is called from the game thread (`scePadRead`). The bindings are rebuilt in `currentBindings`
  on that thread only (`reloadBindings` just sets an atomic), so `g_bindings`, `g_escapeButton`, `g_player2FirstPad`
  and the function-local `escapeContext` have one reader/writer. The window thread only touches the atomics
  (`g_lastDevice`, `g_menuUntil`) and the name under its mutex. If a second thread ever read pads, those would race.
- `IsKeyDown` and `GetGamepadAxisMovement` are read from the game thread while the window thread polls events: raylib
  keeps plain arrays, a read can see a half-updated frame but not tear a value (checked by reading, not by a tool).

## Verify on Windows

Build and `scripts\build.cmd -Tests` (ps2xTest has the new test). In Ko-op press buttons on pad 2 and see that
player 1's prompts stay on the keyboard icons; unplug the gamepad and see them return to the keyboard's.
