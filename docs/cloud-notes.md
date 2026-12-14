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

## Task 35: pad script and host pad into the runtime (branch `cloud/2026-12-14-pad-script`, on task 34's branch, `patches/0116`)
Tested on Linux (573/573, two parser tests). Windows check: `set MKSM_SKIP_MOVIES=1` and the script of `AGENTS.md`
(`MKSM_PAD_SCRIPT=6:cross,9:cross,16.5:start,...`), run `scripts\run.cmd 50`: `logs\run_err.log` must show
`[mksm-pad] N scripted press(es)` and one `[mksm-pad] t=... buttons` line per press, and the game must reach the level as
before; with `MKSM_HOST_PAD=0` the line `[mksm-pad] the real controller and keyboard are ignored (PS2X_HOST_PAD=0)`.
Moved: `startPadScript`, `hostPadDisabled`, the parser helpers out of `mksm_overrides.cpp`; `releasePad` stays there
(used by `holdGamePad`). The script clock starts a little earlier in the boot than before.

## Task 36: `MKSM_*` names out of the patches (branch `cloud/2026-12-14-patch-names`, on task 35's branch)
Renames (env): MKSM_CRASH_TRACE, MKSM_TRACE_LIBSD, MKSM_TRACE_AUDIO, MKSM_AUDIO_WAV, MKSM_TRACE_SPU2_VOICES -> `PS2X_` the
same. Tags: `[mksm-hd]`, `[mksm-audio]`, `[mksm-libsd]`, `[mksm-spu2]`, `[mksm-pad]` -> `[ps2x-...]`. Verified: every patch
applies in order, Linux tests pass. Windows check: after a build, `set MKSM_TRACE_AUDIO=1` (the old name) and run: the log
shows `[ps2x-audio]` lines (the alias in `z_settings.cpp` works); `PS2X_HD_TRACE=1` lines are tagged `[ps2x-hd]`.
`launcher/` and `tools/` do not parse these tags (grepped).

## Task 37: the settings system into the runtime (branch `cloud/2026-12-14-settings-runtime`, on task 36's branch, `patches/0117`)
Tested on Linux (576/576; `g++ -std=c++17 -I src -I PS2Recomp/ps2xRuntime/include tools/tests/settings_ini_test.cpp`
passes, and the file's text is byte for byte the old one). Not compiled: `src/z_settings.cpp` and `launcher/` (one
include directory added to `launcher/CMakeLists.txt`). Windows check: `scripts\build.cmd -Tests` (builds the launcher
and runs `launcher_tests`: the settings checks must pass), then run the game: `logs\run_err.log` shows the
`[mksm] settings: <path> (N changed from their defaults)` line as before; change a setting in the F2 menu or the
launcher, restart: it is kept, and `settings.ini` keeps its text and its order.

## Task 38: review of the native renderer (branch `cloud/2026-12-14-native-review`, on task 37's branch, `patches/0118`)
Research note `docs/research/2026-12-14-native-renderer-review.md`; code change small (rules moved to
`gs_native_rules.h`, `m_traceNow` atomic), 579/579 on Linux. Windows check: build, run with `PS2X_GS_BACKEND=native`:
the picture is as before (the moved rules are the same arithmetic; `glFactor` now goes through `GSNative::blendInput`).
Open for a Windows measure: finding 1 (GPU memory growth with the HD pack over a long session) and 2 (the frame time
with DATE draws at 2x).

Nothing changes.

## Task 39: review of the hook menu and the code entry (branch `cloud/2026-12-14-hookmod-review`, from `vu1-native`)
Verified on Linux: `g++ -std=c++17 -I launcher/src tools/tests/code_entry_test.cpp` (21 checks pass; 3 fail on the old
header). Windows: `scripts\build.cmd -LauncherOnly` runs `launcher_tests` with the new code entry cases. The hook menu
itself is unchanged; finding 1 (the double call of the frame function) is for a run with `MKSM_HOOK=1`.

## Task 41: the launcher as a template (branch `cloud/2026-12-14-launcher-template`, from `vu1-native`)
Stage 1 of the `GameProfile` is done and tested on Linux (391 checks, the command is in the research note);
`main.cpp` passes `-fsyntax-only` there. Windows check: `scripts\build.cmd -LauncherOnly` (builds the launcher and runs
`launcher_tests`), then start the launcher: nothing should look or behave differently (same title, same Steam shortcut, the
update check and the support report use the same names; the `.mksmslot` export and import still work). Stages 2 to 5 are
designed in the note, not done.

## Task 40: the VU translator into the fork's tree, design and first step (branch `cloud/2026-12-14-vu-translator`, from `vu1-native`)
Done on Linux: `cmake -S tools/vu1gen -B /tmp/vubuild -G Ninja && cmake --build /tmp/vubuild && /tmp/vubuild/vu1gen/vu1n_tests`
prints `44 cases, 2172 checks, 0 failed checks`. Windows check: `scripts\build.cmd` still builds (only a GCC/Clang branch
of `tools/vu1gen/cmake/targets.cmake` changed) and `scripts\build.cmd -Tests` still runs `vu1n_tests`. The move into the
fork is designed, not done (see the note's order of work).

# Cloud notes - 2026-12-14, task 42 (install-time recompile): done (research)

Branch `cloud/2026-12-14-install-recompile` (from origin/vu1-native). Only a note: `docs/research/2026-12-14-install-time-recompile.md`.
Verify on Windows: nothing to run; the open spikes are listed in its section 6 (clang-cl with import libs made from `.def`
files, zig cc, timing on a 4-core PC). The Build Tools licence post and the LLVM licence text were not read.

## Board
Nothing changes (research, nothing measured).
Board (session summary): the artifact tools were not available in this cloud session, so the board was not edited. Lines the
local session may apply: Linux test count 579/579 (hook-api to native-review chain) and `vu1n_tests` 44 cases / 2172 checks
passing on Linux; the code-entry matcher bug fixed (task 39). Nothing seen in the game: no percentage changes.
