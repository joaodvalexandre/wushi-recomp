# Cloud notes - 2026-12-14 session

## Task 34: function hook API (branch `cloud/2026-12-14-hook-api`, `patches/0115`)
Done and tested on Linux (571/571). The override module is moved but could not be compiled or run here.
Windows check: `scripts\build.cmd -Tests`, then a build and a run to the main menu and a level; the log must show no
`[ps2x-hook] ... not found` line (the old `[mksm] ... not found` lines no longer exist).
Hooks moved to `installGuestHook(runtime, hook, before, after)` (address/end/first word unchanged): all 47 former
`hookedCall` installs: Load Game input/dialog input/footer; Game Options events/drawing/description, menu list drawing;
clip shape drawing; front-end screen render; main menu update, slot load, slot save; display set-up, projection, screen
copy, rotated copy, text flush; character select setup; glyph, font queue, font flush, font entry; HUD text 1-4, HUD bar,
message text; sprite, panel, sprite alloc, sprite list, sprite layer, rect, scissor, movie frame, GIF AD, box rect,
centre sprite; text get, message update, play menu; hook menu frame and select. Not moved (own wrappers): dialog frame,
options overlay, hook menu player and camera.
Also fixed in `0115`: the CPU-backend Linux build broke on `NativeGS*` calls in `run()` (since `0102`).

## Board
Nothing changes yet (unverified on Windows).
