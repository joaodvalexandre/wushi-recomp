# Mouse in the game's menus (design, 2026-12-16)

Read-only research for docs/QOL.md section 3, "Mouse in the game's menus": hover highlights a row, left click
accepts it, right click goes back, the wheel moves up and down lists, the pointer shows only while the mouse moves,
and the mouse never fights the pad or keyboard. Nothing was built or run. Confidence tags: **[code]** read in the
code, **[inferred]** deduced from code or notes, **[open]** not settled. Line numbers are those of today's tree
(`src/`) or of the patch files (runtime); the submodule tree was in a half-patched state while this was read.

## 0. The design in one paragraph

The window thread samples the pointer once a frame and maps it to the picture (0..1 over the presented rectangle).
The game thread turns that into frame pixels of the game's 2D canvas, undoing the wide-2D squeeze, and hit-tests it
against row rectangles that the existing draw hooks record every frame. It never writes a menu's cursor itself.
It **presses pad buttons for the game** (a short, counted pulse on port 0): Up or Down, one step at a time, until
the highlight is on the hovered row; then Cross for a left click and Triangle for a right click. The wheel sends one
Up or Down per notch. Each menu's own input code then does the move, with its sounds and animations, and so does
the port's own row logic (Continue, Quit Game, PC Settings), which reads the same pad words. The mouse acts only on
its own events (a move to another row, a click, a notch): a key or pad press since then wins until the mouse moves
again.

## 1. Window pixel to game picture

**Presented rectangle** [code]. Both GPU renderers (paraLLEl-GS and the native renderer) and the CPU one go through
one blit. `PS2Recomp/ps2xRuntime/src/lib/ps2_runtime.cpp:3181-3189`:
`picture = ps2HostPictureRect(GetScreenWidth(), GetScreenHeight(), m_displayAspect)`, then `DrawTexturePro(g_gpuFrame
or frameTex, src = whole texture, dst = picture)`. `ps2HostPictureRect` is in `ps2xRuntime/include/ps2_host_aspect.h:17-31`
(patch 0018). It is the largest rectangle of the display aspect centred in the window (letterbox or pillarbox), or
the whole window when the aspect is <= 0. The aspect is 4/3 by default, `MKSM_ASPECT=16:9` etc. widens it,
`window` fills the window, Classic mode forces 4:3, and fullscreen is just a bigger window. The native renderer
only changes the texture's resolution (`NativeGSSetPictureSize`, `:3146-3160`), not the rectangle. The same
`picture` is handed to the host overlay (`ps2DrawHostOverlay`, `:3194`; `include/ps2_host_overlay.h`). There
`src/z_settings_menu.cpp:812-829` already hit-tests `GetMousePosition()` in window pixels. The window has no
`FLAG_WINDOW_HIGHDPI` (`ps2_runtime.cpp:1123`), so the mouse and `GetScreenWidth` use the same units [code].

**Picture to the game's canvas.** `u = (mx - picture.x) / picture.width`, `v = (my - picture.y) / picture.height`;
outside [0,1] means no hover.
- x [code + inferred]: the texture is the display's 640 columns. Flash shapes give `GS x = X*16/20 - 20 + 0x6C00`
  (`docs/research/2026-12-10-frontend-labels.md:74`). The font and the rectangles use
  `x*W/640 + 2048 - W/2` (`docs/research/2026-12-10-widescreen-2d.md:48,125`). The traced OFX is 27648 = 0x6C00
  (`docs/MKSM.md:3229`). So canvas `x = 640 u` at 4:3.
- Wide 2D [code]: every front-end and menu piece is drawn at `x' = a x + b`. With `MKSM_WIDE_2D=center`, the
  default (`g_wideCenter`, `src/mksm_overrides.cpp:1681`), that is `a = k`, `b = 320 (1 - k)` with
  `k = f32(0x4F4E08)` = (4/3)/aspect (`wideAnchor`, `:1686-1703`; `kAspectScaleAddress` `:1646`). Inverse:
  **`x43 = (640 u - 320 (1 - k)) / k`**. Read `k` from guest memory on the game thread, which is what the squeeze
  used. Backdrops and screen-change pictures are "covered" (stretched), but no rows live there.
- y [inferred, verify]: the 2D canvas is 640x480 (NTSC). Shapes give `GS y = (Y*16/20 - 20)/2 + 0x7880 + field`,
  rectangles give `y/2 + 0x788` (canvas line 0 at GS 1928). The traced OFY is 30976 = 1936, so canvas line `y` is
  display line `y - 16`, and the 448 displayed lines are canvas lines 16..464: **`y = 16 + 448 v`**. For PAL
  (`MKSM_VIDEO=pal`): `0x7800`, 512 lines; the PAL OFY was not traced [open], assume `y = 512 v` plus an offset
  to measure.
- Native renderer [inferred]: it also shifts each field by a quarter field line (`PS2X_NATIVE_FIELD_SHIFT`),
  under a pixel, so ignore it.
- Check [open]: one run with `MKSM_TRACE_MOUSE=1` logs `(u, v) -> (x43, y)` and the row under it. Hover the top and
  bottom rows of the main menu at 4:3 and at 16:9 and compare with `MKSM_TRACE_LABELS=3`'s boxes.

So **row rectangles are kept in the game's own 4:3 canvas** (as the game computed them, before the squeeze), and
only the pointer is converted. Exception: anything drawn edge-anchored (the HUD, the tutorial band) needs its
region's `(a, b)`; no menu row is edge-anchored in centre mode [code: `wideAnchor` returns centre for every box when
`g_wideCenter`].

## 2. Menu kinds

| Menu | (a) row rectangles, coordinates | (b) highlight read | (c) move | (d) accept / back |
|---|---|---|---|---|
| Front end: main menu, Options top page and sub-pages, PC Settings page, Continue / Quit Game rows | `drawLabelText` records `LabelMark{text, left, centre, height, alpha}` per non-title row (`:3061-3078`, struct `:2670`), canvas pixels from the shape box (pre-squeeze: the box is read before `g_wideA` is applied, `:3378-3400`) [code]. Missing: the right edge; add `right` (`shape.right`, or `left + width` measured) to the mark. Frame = `labelFrame()` at the backdrop render `0x1299E0` (`:2679`, `:2763-2766`); use `g_labelMarksLast` | Generic: the lead mark (the unique most opaque, `labelFrame` `:2681-2694`). Exact where known: main menu `0x5CA5AC` (+ the port's `g_mmOnContinue` / `g_mmOnQuit`, `:3941-3943`), Options `0x5CA5B8+0x34` (+ `g_fePcRow`, `g_fePcCursor`, `:3806+`) [code] | Pulse Up/Down; one step, then wait until the highlight changes (or 0.5 s, then give up). The main menu reads input only on idle pages (`player+0x2E4` 0 or 2) [code, notes] | Cross / Triangle pulse. The main menu has no Back [code, notes] |
| Front end: Load Game (and the Delete confirm) | Rows are font text drawn by `0x12EC00` (rows and footer) [notes]. Add a hook that records the strings queued (`g_fontQueueHook` `0x37E878`, `:4741`, x and y at cmd+0 and +4) while inside `0x12EC00` [inferred] | `0x5CA3BC` (0..8, wraps) [code] | Pulse; no wrap needed (direction by y) | Cross; Square deletes (the port's, `g_loadGameInputHook` `:1265`); Triangle back |
| Front end: No/Yes dialog `0x5CA3C8` (also Quit Game's, Delete's) | Option list `this+0x0C`, built at x 320, y 205 (`0x3771B8`) and drawn by `0x375D58` as font text [notes]. Record the strings queued inside `0x375D58` [inferred] | `*(this+0x0C)+0x0C` [notes] | Pulse | Cross on Yes stores the port read from the pad blocks (`0x378778` -> `0x2C75C0`). A pulse on port 0 is a real port-0 press, so this works [inferred] |
| Front end: Kontent, character select, title "Press START" | [open]: Kontent's rows are probably label pictures (its transition CRCs are known, `:2755-2756`); check that they reach `drawLabelText` (are they in `kMenuLabels`, `:2881`?) | lead mark | Pulse | Cross; Start on the title [open] |
| Play: lists drawn by `0x1981A8` (Select pause list `0x4C7368`, Game Options `0x4C7F28` with the PC rows) | Between `listDrawBefore` / `listDrawAfter` (`:2498`, `:2537`) record the font strings queued (rows drawn by `0x1988D8(mgr, rows, desc+0x64, desc+0x84, f12 x, f13 y)` at `0x198588`; dedupe the +2,+2 shadow by text). Horizontal extent from the panel `0x192040(…, x0 a2, x1 a3, y0 t0, y1 t1)`, already read by `panelBefore` (`:4684-4693`) [code]. Canvas pixels, pre-squeeze (the glyph hook squeezes later) [inferred] | `desc+0x6C` [code]. Option list: the port's window, `g_windowStart` + the shift logic (`g_cursorShifted`, `:2163-2185`); visible row j = list row `g_windowStart + j` [code] | Pulse: the input comes through `0x190588` -> events 0/1 -> the list's event callback `desc+0x60` [notes] | Cross (event 4) / Triangle (event 6) pulse |
| Play: framework screens (statue Save Game `0x1A55E0`, Yes/No `0x1A2D40`, Start stats menu `0x19F2B0`) | [open]: rows are elements of the menu manager `0x5D20E0`, drawn by `0x19ACB0`; the save slots are drawn by `0x1A4150` / `0x1A4C08` straight to the font. Record the font strings queued per element inside `0x19ACB0` | [open]: the focused element (moved by `0x190350` up, `0x190118` down; screen `+0x5C`, descriptor `0x5D20E0+0x674+4*i`) [notes] | Pulse | Pulse |
| Play: message manager boxes (hints, unlocks, "Press = to continue") | None needed: a waiting box (`0x5D14F8 == 1`, `0x5D1524 == 1`, `0x5D14DC != 2`, `messageUpdateBefore` `:5766`) takes Cross anywhere [code] | - | - | Left click anywhere = Cross pulse |
| Play: message kind 3 (Continue / Quit) | Strings queued inside `0x17F078` [inferred] | `*0x4BAA2C` (0..1) [notes] | Pulse Up/Down (`0x17E158`, `0x17E190`) | Cross |
| System dialog `0x2F8F98` (boot, card) | Option highlights drawn by `0x2FA260` (`g_boxRectHook` `:4556`) [notes]; mostly skipped by the port | [open] | Pulse | Pulse; low priority |

Why pulses and not cursor writes [code]: the front end's Up/Down also start the row's highlight animation (main
menu: state `row+1`, `0x374B28`). The port's virtual rows (Continue, Quit Game, PC Settings) keep their own state,
driven by the pad words in `mainUpdateBefore` (`:4242`) and `optionsUpdateBefore` (`:3806`). A written cursor would
skip both. A press goes through all of them, plays the sounds, and is dropped by a menu that is busy animating;
the closed loop above copes with a dropped press.

Front-end alternative [code]: the front end's pad words are `0x5C3F60` (repeat) and `0x5C3F64` (pressed), passed to
every screen update by the stack processor `0x377548` (notes). `feSetPad` (`:3778`) writes them. A before-hook on
`0x377548` could OR in the bits for exactly one update, which is frame-exact with no hold or release. But it misses
`0x2C75C0`'s port read and does nothing in play, so it is the fallback if pulses turn out unreliable.

## 3. The input side

**Today (patch 0111)** [code]: `PSPadBackend::windowFrame()` runs on the window thread after `EndDrawing`
(`ps2_runtime.cpp:3196`; patch `0111-mouse-camera.patch:194-282`). It runs `mouseCaptureStep` (`:106-144`):
F10, a click in play, a menu or the focus take or give back the mouse. It samples the buttons and the wheel
(held 100 ms) **only while captured or with the camera off** (`:225-236`), and the speed for the right stick.
Menus come from `markMenu()` within 250 ms (`g_menuUntil`). So in a menu with the camera on, the mouse's buttons
press nothing today. That suits us, and a click in a menu never takes the mouse. Caveat [code]: raylib's
`EnableCursor` warps the pointer to the window's centre (`raylib-src/src/platforms/rcore_desktop_glfw.c:1012-1017`).
Every menu that opens during play does that, and it must not count as a move.

**New runtime API (generic, a PS2Recomp patch, `ps2_host_pointer.h` plus `ps2_pad.cpp`):**
- `struct Ps2HostPointer { bool inside; float u, v; uint32_t moveSeq, clickSeq[3]; int wheelNotches; int64_t lastMoveMs; }`.
  `windowFrame` writes it every frame, from `GetMousePosition` and `ps2HostPictureRect`, only while not captured.
  A move counts only past 2 px from the last position, and never in the frame of a capture change (the warp).
  `ps2HostPointer()` returns a snapshot (a mutex or a seqlock) to the game thread.
- `PSPadBackend::pulse(int port, uint16_t buttons, int reads = 2)`: a small queue on port 0. The front buttons
  are held for N `readState` calls of that port, then released for N, then the next pulse. They are OR'ed into
  the composed buttons after the bindings, and they mark no input device. Counted in reads rather than ms, so a
  slow frame cannot swallow a press [inferred: one read per game frame; check the front end and `0x190588`].
- `PSPadBackend::lastHostInputMs()`: when a key or pad button last changed (the place where 0110 already sets
  `used.key` / `used.pad`).
- Cursor visibility, in menus only and while not captured: `ShowCursor` on a move, `HideCursor` after 2 s without
  one (`PS2X_MENU_POINTER_IDLE_MS`), and hidden at once on a key or pad input. Play is left to 0111's capture.
- Bound mouse codes in menus: with the camera off they still press their bindings (`:226`). While the menu
  pointer is on, clear `buttons` when `menu` is set, or a click would be both the pointer's Cross and the
  binding's.
- Setting `controls.menu_mouse` (`PS2X_MENU_MOUSE`, default 1; off in Classic mode? [open, ask the user]).

**Game side (src, a new `src/z_menu_mouse.cpp`, named after `sub_*` as AGENTS.md asks):**
- Run once per game frame on the game thread, from the existing menu hooks (the backdrop `0x1299E0` for the front
  end, `listDrawAfter`, `playMenuBefore`, `messageUpdateBefore`), only while `menuOpen()` (`:5729`).
- Map the pointer with section 1 and hit-test the frame's rows (`MenuRows {kind, rects[], highlight, count}`,
  filled by the adapters of section 2).
- State machine: `target = -1`.
  - On a new move whose hovered row differs from the last hovered: `target = row`.
  - On a click: if the pointer is over a row, `target = row` and `acceptWhenReached = true`; over nothing, do
    nothing, except a waiting message box (any click is Cross).
  - Right click: a Triangle pulse.
  - On a wheel notch: an Up or Down pulse, and `target = -1`.
  - Each frame, if `target >= 0` and no pulse is pending: if the highlight is on the target, send Cross when
    `acceptWhenReached` is set, then stop. Otherwise pulse Up or Down toward it (by the rows' y, so no wrap).
    Stop if the highlight did not change within 0.5 s, if it passed the target (greyed rows: Continue, Load Game
    without saves), or if `lastHostInputMs` is newer than the mouse event (the pad or keyboard wins).
- Hover is edge-triggered: a pointer at rest never pulls the highlight back after the keyboard moved it.
- Skip it all while the F2 overlay is open (`mksm_settings_menu` has the mouse) or while rows are moving (screen
  changes gather the rows into the side bar: act only when the marks have been in place for 3 frames).

## 4. Phased plan and risks

1. **Runtime patch (generic)**: the pointer snapshot, `pulse`, `lastHostInputMs`, the menu cursor auto-hide, the
   bound-mouse-codes rule. Tests in `ps2xTest`: the pulse queue (hold and release counts, OR with held keys), the
   pointer mapping (`u, v` for letterbox, pillarbox and window aspect), the move threshold and the warp skip.
2. **Phase 1 (src)**: the front end's label-mark screens (main menu with Continue and Quit Game, Options top page,
   its sub-pages, the PC Settings page). Hover, click-on-row accept, right-click back, wheel. Adds `right` to
   `LabelMark` and the lead-or-exact highlight read. Verify the y offset (`MKSM_TRACE_MOUSE=1`) at 4:3, 16:9 and
   `window`, windowed and fullscreen, and on the native renderer.
3. **Phase 2**: the front end's font lists: Load Game, the No/Yes dialogs, Kontent (after checking its rows), the
   title's Start.
4. **Phase 3**: play. The `0x1981A8` lists (pause, Game Options with the PC rows' window), the waiting message
   boxes (click = Cross), kind 3.
5. **Phase 4**: the framework screens (statue Save Game, Yes/No in play, the Start stats menu): first find the focus
   field and the elements' boxes (a read-only agent on `0x190350`, `0x190118`, `0x19ACB0`, `0x18FAF8`).

Generic (fork patch): pointer to picture, the pulse API, the cursor policy, the input timestamps. Game-specific
(src): canvas offsets (`16 + 448 v`, `k` at `0x4F4E08`), row rectangles, highlight reads, the per-menu adapters.

Risks:
- The y offset of 16 canvas lines comes from one traced OFY in a level. The front end may use another XYOFFSET,
  and PAL is unknown. Check it on the first run.
- Pulses held for 2 reads: a menu that needs a longer press, or one that auto-repeats sooner, would miss a step or
  take two. The closed loop catches a miss, and the "passed the target" stop limits an extra step. The pad script's
  0.08 s hold is the known-good reference (`include/runtime/ps2_pad_script.h:6-8`).
- The lead-mark highlight lags the fade of the highlight. Use the exact cursor where it is known (main menu,
  Options, Load Game).
- Greyed rows are skipped by the game's cursor, so the loop must stop when the highlight jumps past the target.
- Rows that slide (screen changes) or scroll windows (Game Options' PC rows, Load Game's nine rows): hit-test only
  stable frames, and map visible rows to list rows through the window start.
- The `EnableCursor` warp to the centre would hover the middle row as each pause menu opens; it is skipped by the
  capture-change rule.
- A mouse button bound to an action presses twice in menus with the camera off; the rule above clears them.
- Ko-op and Versus: pulses go to port 0, as the keyboard does. A dialog waiting for player 2 ("Player 2 press
  START") must not take a port-0 press as player 2's.
- Classic mode: the label pictures are not text (`MKSM_FONT_LABELS=0`), so there are no marks. Either record marks
  for the known label pictures in the shape hook too, or leave the menu mouse off in Classic mode [open].

## 5. Built (2026-12-17)

Decided: `controls.menu_mouse` on by default, off in Classic mode (no marks for the label pictures). Phase 1 and part of
phase 3 are built (`docs/MKSM.md`, "the mouse in the game's menus"); the toolkit part is a commit of ps2x-toolkit, not a
patch. Found in the runs: the rows are 1.4 capital heights apart (not 1.15), the highlight changes half way through a
step (a 150 ms settle after it), the front end's backdrop is drawn in play too (one driver for both). Left: the font
lists of phase 2 (Load Game, the No/Yes dialogs, Kontent), the hover of play's lists, phase 4. All three built the same
day (Load Game's rows and the dialogs, Kontent and the lists of play, the questions of play and the Start menu:
`docs/MKSM.md`).
