# Review of the hook menu (`namespace hookmod`) and the launcher's code entry, 2026-12-14, cloud

No game and no Windows: the logic read in `src/mksm_overrides.cpp` (`namespace hookmod`, about 650 lines) and
`launcher/src/code_entry.h`, `launcher/src/main.cpp` (`pollHookCode`). Addresses were not touched (they were mapped on
the PAL ELF). **Certain** = read in the code or shown by a test; **inferred** = depends on what the game does, for a
Windows run to confirm. Nothing in `hookmod` was changed.

## The launcher's code entry: one bug fixed, tests added

`code_entry::Matcher` restarted on a wrong input with `matched = token == sequence[0] ? 1 : 0`: it forgets that the
end of what was entered can still be the start of the code. For a code that begins with a copy of its own end it misses
a code that was entered correctly: with `1 2 1 3`, the input `1 2 1 2 1 3` is lost (after `1 2 1` the second `2` resets
to 0, and the `1 3` that follows starts from 1); with `1 1 2`, an extra `1` first (`1 1 1 2`) is lost. The hook's code
(`Down Forward Back Back Kick`) has no such overlap except a repeated first input, which the old rule handled
(`Down Down Forward ...` works both ways), so the shipped code was not affected; the fix keeps the longest end of the
entered inputs that is also a start of the sequence (the usual string-matching restart), identical for every case the
old rule got right. Certain: `tools/tests/code_entry_test.cpp` (standalone, `g++ -std=c++17 -I launcher/src ...`, 21
checks) fails 3 checks on the old header and passes on the new; the same cases are in `launcher/tests` (Windows).
Also pinned by tests: exactly the window is in time, a hair over is not; the window runs from the last input, a wrong
one included; a one-input code; a repeated input.

Read, no problem: `pollHookCode` feeds only edge presses (`IsKeyPressed`, `IsGamepadButtonPressed`), skips mouse codes
and text input, maps every other key to `kHookOther` (which breaks a code in progress, as a wrong key should), is called
from the Mods page only, and stops once `launcher.hook_unlocked` is set. Two inputs in one frame (a diagonal) are fed in
the table's order with the same time: the order between them is the table's, not the player's (certain, harmless: a
player entering the code does so one input at a time).

## The hook menu: findings (none changed, none a crash)

1. **Input is read once per call of the frame function, not once per pad poll (inferred).** `frameAfter` reads the pad's
   pressed word (`+0x28`) after each call of the frame function `0x1D7738`. If the game runs that function twice in one
   vertical blank (a catching-up frame), the same edge is seen twice: L3 opens and closes the menu in one frame (it
   looks as if L3 did nothing), and a Down press moves two rows. If the function does not run (loading, a movie) the
   menu is neither updated nor drawn, and `g_open` stays set, so it reappears afterwards: harmless. A fix, when a run
   shows the double call: act on the pad word only when the vertical blank tick differs from the last one acted on
   (`runtime.eeScheduler().currentVSyncTick()`); it needs a Windows run to see the double call (log the tick in
   `frameAfter` for a minute of play) before it is worth doing.
2. **Switching the free camera off clears the update flag (certain).** `setFreeCamera` writes `0x511648` = 1 when it is
   switched on and 0 when it is switched off, whatever the "Update Flag" row had set: a player who froze the world with
   that row (flag 1) and then toggles the free camera on and off finds it unfrozen. The hook does the same, so this
   is faithful; the Update Flag row is the way to freeze the world without the camera.
3. **The free camera starts from the last real camera (certain).** `frameAfter` copies position and rotation from the
   current camera each frame while the free camera is off (`g_cameraOn`), so switching it on starts where the game's
   camera is, and switching it off lets the game's own update run again (`cameraUpdate` calls the original), so nothing
   is left behind; with no current camera (`currentCamera` returns 0: the index out of its range, or a pointer outside
   RAM) the copy is skipped and the free camera would start from the last values (zeros at first, so the world's
   origin): inferred to happen only in a room without a camera, where the camera hook does nothing either (the write
   is guarded by the same check).
4. **Every guest pointer read from game memory is checked before use, and the constant addresses are not (certain).**
   `currentCamera` checks the manager and the camera with `guestPointer` (0x100000 up to the RAM's end minus the
   structure's size) and the index against `[+0x11C, +0x120]` and 64; the character select's cursor is checked against 7
   boxes; `gameText` checks the id against the table's count and the text pointer against RAM; text is copied with
   `strnlen`. The fixed addresses (the pad object, the FOV, the flags, the spawner's ids and amounts, the screen's
   boxes) are trusted after the first-word checks of `install` (`wordsMatch`), which leave a feature out with a
   `[mksm-hook]` line when the ELF is not the PAL one. Two small gaps: the pad words `0x6B4630 + port * 0x98` are read
   without a check of the object (it is static data); and `characterName` of a spawner id the game holds as a negative
   or large number goes through `gameText`, which returns an empty string (shown as `?`), so no out-of-range read.
5. **Ranges (certain).** The spawner's ids go 0 to 90 (wrapping both ways), as the hook; its amounts use the same
   0 to 90 range (the hook's own limit for amounts is not known here: a cap of 90 enemies is far above what the spawn
   function can use). The game's character text ids start at 1660, so `1660 + 90` is inside the text table
   (checked by `gameText` all the same). The select screen's box character wraps from 90 to 0 ("None") and back.
6. **Guest strings (certain).** The menu's text goes into one guest block of 40 slots of 96 bytes (`guestMalloc` at
   install; a failure turns the menu off); `drawText` stops at 40 strings a frame (a page of 11 rows with their
   shadows and a tip is 25) and truncates to 95 characters. The slots are reused each frame (`g_textUsed = 0`), which is
   safe because the game draws the strings in the call.
7. **The menu's state machine (certain).** Page -1 is the list of pages; Triangle goes back to it, Cross enters a page
   or activates a row (+1), Circle activates a row (-1: only the spawner's rows react); Up and Down wrap; a count of 0
   rows cannot happen (every page has at least the Freeze row or the camera's Update Flag). The row is re-clamped after
   every update, so a page that gets shorter (a feature turned off) cannot leave it out of range; the menu opens on the
   page and row it was left on. `playerControl` skips the player's control while the menu is open, by returning at once
   (`pc = ra`, without setting a result: inferred that the caller ignores it; the hook's own skip does the same).
8. **Hooks that are not installed leave the rest working (certain).** Each feature is behind its own `wordsMatch`, the
   rows of a missing feature are not built, and `install` returns early (menu off) only when the pad reads, the text
   function or the frame hook fail.

## For Windows

`scripts\build.cmd -Tests` (the launcher's tests include the new code entry cases). Nothing in the game changed. For
finding 1, a minute of play with `MKSM_HOOK=1` and a line in `frameAfter` logging `currentVSyncTick()` would show
whether the frame function ever runs twice in a blank.
