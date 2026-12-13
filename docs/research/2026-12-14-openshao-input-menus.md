# OpenShao: input, prompts, menus, text (2026-12-14)

Read-only study of OpenShao-main (GPL-2.0-or-later; a native PC port made by recompiling the Xbox version) as
inspiration only. Mechanisms are described in our own words; OpenShao files and functions are named as references,
nothing is copied. Its addresses are Xbox ones and are not repeated; routines are named by role. Our own facts come from
`docs/research/2026-12-13-ingame-messages-and-prompts.md`, `2026-12-13-prompt-icons.md`, `docs/QOL.md` and
`docs/MKSM.md`.

Confidence: **[read]** seen in OpenShao's code or docs, **[inferred]** deduced from structure or from our own research.

Files read: controller.cpp/.h, controller_compat.inl, controller_mode.inl, input_bindings.h, input_keys_sdl.h,
keyboard.cpp, mouse.cpp, mouse_state.cpp/.h, recomp_input.h, versus_input.cpp, camera_angle.cpp, camera_framing.h,
menu_renderer.cpp/.h, menu_text.cpp/.h, menu_frames.h, recomp_settings.cpp, recomp_settings_model.cpp/.h,
kontent_menu.cpp, system_text.cpp, language_archive.h, language_pack.cpp/.h, language_credits.cpp, voice_language.cpp,
pause_recomp.cpp/.h (plus `ed_nexus_hooks.inl` where the pause list is rebuilt), game_preferences.cpp, restart*.cpp,
survival_session.cpp (message boxes), docs/MENU_TEXT.md, LANGUAGE_PACKS.md, TRANSLATIONS.md, README.

## 0. One correction to our notes first

`docs/MKSM.md` (2026-12-13, patch 0100) says "Like OpenShao ..., which shows key names on the keyboard and the game's
icons on a controller". **That is not what OpenShao does** [read]: README ("The game shows Xbox buttons") and the code
have no device-following prompts at all. The pad it presents to the game is always an emulated Xbox pad, so the game's
own Xbox glyphs are always drawn, with a keyboard, a PlayStation pad or an Xbox pad alike. Key names (`KeyLabel`,
`key.*` captions) appear only in its settings pages, as the value of a binding row. Prompts that follow the device are
therefore **our own feature with no OpenShao counterpart**; there is nothing to copy there, only things to compare.
(The claim in `2026-12-13-openshao-ideas.md` row "Their prompt icon switching by device" is moot for the same reason.)

## 1. Button prompt icons per device

### What OpenShao does [read]

- Nothing per device. Icons are the Xbox version's glyphs in the game font, taken from the player's own game files at
  run time. The strings keep the game's glyph characters (`=` accept, `|` back, `*`, `~`, `#`, `$`, `@`, `^`, `]`, `` ` ``,
  `{/}`, `</>`): `ButtonAddress` and `NativeFooter` in `menu_renderer.cpp` build footers from those characters and
  draw them with the game's own text routine, measuring widths with the game's own width routine, then lay icon+caption
  groups out and shrink them together to fit the canvas.
- It documents the Xbox meaning of the shared characters: `*` X, `~` Y, `]`/`` ` `` the sticks, `#`/`$` the triggers,
  `@`/`^` the white and black buttons. Same characters as the PS2 strings (our `=`, `|`, `*`, `~` are the same), with
  different art and a different meaning for the shoulder characters. This confirms that the Xbox game's text tables share
  the glyph-character convention we already rewrite in `patches/0100` [read].
- Two tricks worth knowing, both on the font's glyph rectangle table (four floats per glyph, in the font object):
  `QuestionBounds` and `AcuteBounds` in `menu_renderer.cpp` write a corrected rectangle into a glyph cell for the
  duration of one draw and restore it afterwards (RAII), to cure bleeding from the next atlas row. Our font struct has
  the same layout (`font + 0x6EFC + glyph * 16`, `docs/research/2026-12-13-prompt-icons.md`) [read in both].
- Language-pack mods can carry translated font pages (`fonts/small.xpr`, `fonts/large.xpr`) that the loader swaps in
  memory (`ApplyFontResource`, `language_pack.cpp`) [read].
- The message "native button" text for system dialogs stays in the game's token language ("Press = to continue"):
  `system_text.cpp` feeds a serialized table of 12 system strings to the game's loader by temporarily pointing the
  resource at its own buffer; the glyph characters stay in the strings [read].

### Our plan (`2026-12-13-prompt-icons.md`) compared

| Aspect | OpenShao | Ours |
|---|---|---|
| Per-device prompts | none (always Xbox art) | text rewrite at the text fetch (`patches/0100`: key names, Xbox names), icon art planned |
| Icon art | the game's own Xbox glyphs | CC0 pack (Julio Cacko), texture overlays painted over font cells (runtime patch 0101..) |
| Where | game font cells | game font cells + HUD atlas (HD pack pictures) |
| Footers | rebuilt from tokens + captions, fitted with the game's measure | our strings carry tokens, rewritten per device |

Assessment: our design is a superset; nothing in OpenShao replaces it. Useful from OpenShao:

1. **Measure with the game's own width routine after substituting**, and shrink groups together (`NativeFooter`): when
   `patches/0100` writes "RIGHT-SHIFT Activate" in place of one glyph the string gets much wider than the 1-cell icon;
   boxes size themselves (width is measured from the same pointer, `2026-12-13-ingame-messages-and-prompts.md` A/B2),
   but the pause footers (ids 1418..1425) are single fixed-width strings drawn at fixed x. Check that they do not
   overflow in 4:3 with long key names. [inferred]
2. **A cheaper variant of the overlay**: if the overlays are per *style* (PlayStation, Xbox) and not per bound key, the
   art can be pre-composed into whole replacement font pages, shipped in the pack format we already read
   (`Packs/replacements`), switched by the existing live "Textures" switch. The normal-font page is missing from the pack:
   we would create its PNG ourselves (upscale of the original 256x256 page plus icons) under the name the miss log gives.
   Only the **keyboard keycaps** (key depends on the binding) need the dynamic overlay. This could ship an
   Xbox/PlayStation icon swap earlier than the overlay runtime patch. [inferred]
3. A glyph-rect rewrite (their RAII pattern) can also **move a prompt character to another cell** of a page that holds
   the extra icons without composing anything at runtime: write the cell's rectangle for `=`, `|`, ... to the Xbox
   version's cells of the same page for the duration of the draws that carry prompts. Needs the art in the page, so it is
   the same as 2 but with a page that has both sets side by side. [inferred]

PS2 side, first thing to find: the miss name (`texhash-cluthash`) of the **normal font page**, then the HUD atlas
button cells (`2026-12-13-prompt-icons.md` open items).

## 2. In-game settings menu built on the game's Options screen

### How OpenShao does it [read]

There are two separate mechanisms, one per place the game has options.

**Front end ("Konfigure Recompilation", `recomp_settings.cpp`, model in `recomp_settings_model.cpp`)**

- *Entry*: three extra rows are bolted onto the main menu (Konfigure Recompilation, Enhancements, Exit to Desktop) after
  the retail six, plus a Game Mode row. The main menu's per-frame update callback is wrapped (`MainInput`): when the
  highlight is on a synthetic row it takes over the input itself (moves a selector variable, plays the game's own cursor
  and accept sounds by calling the sound callbacks in the game's table), requests the game's own highlight animation
  states for the synthetic rows by writing the highlight index and calling the animation-state setter, and on Accept
  opens the settings scene. The synthetic rows have their label drawn as text (below).
- *Scene*: it does **not** build a new screen. It reuses the retail Options screen object and its animation clips
  (the Options <-> Audio page transition clips are started by calling the animation-state setter with the clip numbers,
  so pages slide like the retail ones). The retail screen's per-frame update is replaced by `Process` while the custom
  scene is active; its destructor/exit path is wrapped so leaving restores the main-menu state (stops music, commits,
  restarts the main track) as Back does natively.
- *Labels*: the retail label pictures are identified by a CRC of their texture (a table `graphics` in `menu_text.json`
  maps CRC -> caption key). The draw-queue hook (`Graphic`) rewinds the polygon queue count to the first record of the
  picture, which deletes it, and draws the caption as text instead at the picture's own position and fade (`NativeLabel`
  draws the string several times with offsets and low alpha to fake the red halo, then the white pass). Positions of rows
  come from the native quads (`options.brightness` quad = first row's origin, `options.audio` = second row's, so spacing
  follows the game's animation), the title from `options.title`.
  *We already do this*: `MKSM_FONT_LABELS` (done 2026-12-10, `docs/QOL.md`).
- *Ornament*: the retail frame's ornament pieces are identified by CRC too and shifted/stretched in the queue so the
  frame grows with the number of rows (extension = (rows - 4) * row pitch); the marker (gold selector) is moved to the
  selected row.
- *Model*: a pure class (`recomp::Model`) holds `initial` and `draft` copies of the launcher's `Settings` struct, a page
  enum, `Rows()` returning {key, value, action} triples, `Enter`, `Change(row, direction)`, `Back`, `Commit`,
  `Revert`, `Dirty`. The view (`Draw`) never touches settings directly. Rows are drawn 7 at a time (home 8) with a
  "n / total" indicator; value text for the selected adjustable row gets `<  value  >`; footers by state; a hint line
  under the footers (y 453) explains the selected row (Enhancements rows have a sentence each).
- *Apply*: every adjustable change calls `ApplyEdit` -> `launcher::ApplyInGame(draft)` (live), except display and language.
  **Display** changes start a 15 s trial: values apply, a countdown caption shows, Accept keeps, Back/timeout reverts
  (`PreviewDisplay`, `RevertTrial`). **Language** needs a confirmation and a restart (see 6).
- *Input*: the game's own pad words (pressed/held edges the update receives) drive navigation, plus a separate raw
  snapshot (`recomp_input.h`, `raw::`) that the host window/controller code fills: arrows/Enter/Space/Esc/Backspace/Delete
  are folded in as fixed navigation bits regardless of the player's bindings, and controller buttons are folded in too
  (with a one-frame de-duplication against the game's own edge so a press is not counted twice). Remapping capture runs on
  the raw layer: `Begin(device)` then the next valid key or controller source is returned by `Take()`; for a controller the
  physical B is special (tap = bind B, hold 500 ms = cancel the capture), 15 s timeout, conflicts rejected by
  `ControllerConflicts`/`KeyboardConflicts` with the conflicting action names as the notice.
- *Pages*: Display, Graphics, Controls (-> Controller, Keyboard primary, Keyboard alternate, Mouse), Audio, Language,
  Interface; Enhancements (-> Enhanced Camera). One row per action for bindings (25 actions), then "Defaults".

**Gameplay pause menu (`pause_recomp.cpp`, rows rebuilt in `ed_nexus_hooks.inl`)**

- The pause (Select) list is the game's generic text-menu object: a row table of {label id, handler} pairs with a count,
  selection, font scales, panel padding. OpenShao allocates its own table storage (root rows, a settings page region, the
  Exit confirmation) and **swaps the list's row pointer and count** (`ShowPausePage`, `RefreshSettingsPage`) to show a
  page, rewriting selection and recomputing font scale (`FitPauseList` measures every label with the game's width routine
  and shrinks both font scales together when the ornate panel would run into the canvas edge).
- Labels use **fake ids in a reserved range** (0xFFFFFF00 + n) that the game's text-fetch routine resolves to OpenShao's
  own buffers (`PauseText` rewrites all label buffers on each refresh; buffers are guest-allocated and reused so pointers
  the game keeps stay valid). Values are part of the label ("Name: < value >").
- The list's event callback is wrapped (`HandlePauseAction`): events accept, back, left, right, Select. Page changes
  are consumed (return 1) so the same Back does not also close Pause. Pages with more than 6 rows page by the shoulder
  triggers with a "Page 2 / 5" indicator (`UpdatePaging` polls the trigger analog values; hysteresis class `save_pages::Triggers`).
- Footer strings of the retail pause (they contain glyph characters) are rewritten (`BackFooter`) to say "Back" instead
  of "Exit" on inner pages and to add "<> Adjust" only when the row adjusts; cached in guest memory per distinct string.
- The pause-time settings are a **subset** (Display, Graphics, Controls, Audio, Interface), language only from the
  front end.

### Do we have the same need? [inferred, from our QOL]

Already done on our side: PC rows in Game Options (pause) and a PC Settings page in the front end, labels as text,
live application, `Save`/`Cancel`; the shared settings table (`src/settings_ini.h`). What OpenShao adds that we lack:

| Idea | Ours today | How it maps to the PS2 game |
|---|---|---|
| Hierarchical pages in the pause list (home -> Display/Graphics/Controls/Audio) with a Back that goes up one level | 8 PC rows after the 6 game rows, scrolling | Our pause list is the same kind of table (`{u32 text id, u32 handler}`; "Option List" 0x4C7F28, pause root 0x4C72C8; `2026-12-10-options-menu.md`). Swap row pointer + count and refresh the label buffers per page, as `RefreshSettingsPage` does. Needs: the row pointer/count/selection offsets of our list object (manager 0x5D20E0), a fake-id range in `0x1E7158`'s hook (we already wrap it), and the list's event callback. QOL says "Next: ... the Select pause menu entry (OpenShao's root rows design)" |
| Controls page in the game's own menus (QOL, "Left") | only the launcher | Rows per PS2 button; capture on our pad backend. We own the pad read (`PSPadBackend::readState`), so a capture mode is easier than OpenShao's: "next key or gamepad button seen" is one flag in `ps2_pad.cpp` returning a name for `ps2_pad_bindings.h` (names already exist: `PAD_SOUTH`, key names) |
| Capture UX | none | tap-to-bind/hold-to-cancel on the physical B for pads; Esc cancels on keyboard (our Esc is reserved by `patches/0099`: it is the game's Back, which matches OpenShao's choice of Esc = cancel) |
| Display trial with 15 s revert | none (fullscreen toggles at once) | cheap safety for resolution/fullscreen/aspect rows; low value in windowed |
| Per-row hint line under the footer | none | needs a free text line in the pause/front-end layout (y ~453 of the 640x480 canvas in theirs) |
| Draft/Commit/Revert model object | `z_settings.cpp` + `settings_live.h` | a pure model is easy to unit-test (`ps2xTest`/`launcher_tests`); consider moving page logic into `src/` header without Windows deps like `text_pack.h` |
| Pages for Enhancements and Enhanced Camera | none | follows from section 4 |

PS2 side, first things to find: the row-table pointer/count/selection fields of the pause list object (read already for
`0x4C7EF0` family in `2026-12-10-options-menu.md`), whether the list's event callback distinguishes left/right/accept/back
(OpenShao's numbering 2/3/4/6/8 is Xbox-side; read our own), and the sound callbacks table used for cursor/accept sounds.

## 3. In-game message boxes answered with menu controls

### What OpenShao does [read]

- It has **no split between menu and gameplay bindings**: accept is the same action everywhere (its default A). So the
  problem we describe ("hints take Accept from the menu controls, not Jump") does not exist there. What it does have:
  - `NativeEnterAccept`: a flag set while a game-mode medallion page is open that turns Enter from Start into Accept on
    the keyboard (`keyboard.cpp` `Poll`; flag in `recomp_input.h`; set from `MainInput`). A per-context remap of one key.
  - Fixed navigation keys in menus (`raw::Key`, `navigation` bits) independent of bindings, only while a custom menu is
    open (`raw::Active(true)`), so a player who unbinds Enter can still navigate.
- **It enqueues and dismisses native message boxes itself** (`Message`, `ShowRules`, `ShowStoryNotice` in
  `survival_session.cpp`): it fills a 64-byte request (flag, kind, text id; x/y overridden for a centered box; wait/freeze
  flags copied from the game's template for kind 0, "native framed, A-confirmed message") and calls the manager's enqueue
  routine, then **writes the manager's dismiss-button mask word to the Accept bit** and sets the "world paused" flag. It
  also reads the queue (15 slots, 0x40 apart there) to ask "is text N still queued". Text ids above the table size are
  "host text ids" resolved by the same text-fetch routine as for the pause list. So the message manager of the Xbox build
  has the same shape as ours (slot array, a request kind, a text id, a dismiss mask word, a world-paused word).
- It also uses the manager as a **state source**: `dialogue_restore.cpp` reads "caption active", the current text id and
  voice handle to time restored dialogue, and one prompt is recognised by its text id (the Wu Shi totem prompt).

### For us

- The problem of the QOL item is solvable the two ways we already found (`2026-12-13-ingame-messages-and-prompts.md`):
  mark a menu while slot 0 waits (done in the override module) **or** write the dismiss mask (`0x5D14C0`, 0x40) to
  whatever pad word the menu-bound Accept produces. OpenShao confirms the second is a normal way to talk to this
  component (it writes the mask itself), though it only needs it to force Accept. Neither needs more than we have. Not
  yet seen on screen (our note: the test save starts past the tutorial).
- The raw "fixed navigation keys" idea is worth adding if menu bindings can be cleared: guarantee Esc/Enter/arrows always
  navigate the game's menus whatever the bindings say (the pad backend already reserves Esc).
- Their `Message` helper suggests a use for us: **port-owned notices through the native box** (a PC notice such as "the
  save was restored", mod/pack notices) by enqueueing a record with a host text id (kind 0 = framed, waits for Cross),
  instead of a host overlay. Our enqueue is `0x180668(textId, kind)` / `0x17E318`. [inferred]

PS2 side, first thing to find: a run that raises kind 0/3/6/13 (a Raiden hint or unlock notice) to confirm the wait flag
and the edge-word read with menu bindings active.

## 4. Mouse in menus, mouse camera, enhanced camera

### Mouse [read]

- **There is no mouse in OpenShao's game menus** (no hover, no click on rows; the only hover code is the launcher's).
  A mouse pointer in the game's menus would be new work for us (QOL item "Mouse in the game's menus").
- Its mouse is a **relative device that becomes pad input** (`mouse.cpp`, `mouse_state.cpp`):
  - Capture: the first click inside the window (or a mapped key press) grabs the pointer: hide cursor, clip it to the
    client rectangle, register raw input for relative motion. F10 releases/recaptures. It releases on focus loss,
    window move/size, minimise, the secure desktop, or when no keyboard slot is active (two controllers in Ko-op).
  - Motion: raw dx/dy accumulated, sampled at most every 1/120 s, converted to a **stick deflection proportional to
    velocity** (`dx * 20 * sensitivity% / seconds`, clamped to the stick range); zeroed 50 ms after the last motion; invert
    X/Y; the target stick is a setting (`right_stick`, `left_stick`, `none`).
  - Buttons: seven sources (left, right, middle, two side buttons, wheel up, wheel down). Each is bound to any action of
    the same 25-action list used by the keyboard (`mouse::actions`); the wheel gives an 80 ms press pulse.
  - It is merged into the keyboard's pad each poll: per axis the larger magnitude wins, buttons are OR-ed
    (`mouse::Poll`), so the mouse only exists where the keyboard port is.
  - Default mouse bindings: left = X, right = B, middle = Y, side buttons = black/white; camera = mouse motion.
- Net effect for gameplay: **mouse camera = the right stick** and the game's own camera does the rest. No camera internals
  are involved.

### Enhanced camera [read] (`camera_angle.cpp`, `camera_framing.h`)

All three features hook the game's per-frame camera code at specific call sites (identified by the caller's return address
on the stack, because the hooked routines are shared helpers):

1. **Angle hold** (setting `hold_camera_angle`, speed `camera_speed` %): after the camera has decoded the right-stick axes
   into two float samples (kept on the stack frame at fixed offsets; the retail code applies a dead zone `D` and
   clamps to roughly -128..127), the hook turns the stick from a *position* into a *rate*: the offset advances by
   `(|sample| - D) * speed / 24` per tick (so about 24 ticks to the limit at 100%), clamps to ±(127 - D), and the sample
   handed back to the camera is `offset + D` with the sign, so the camera keeps its own limits, inversion and easing and
   simply never springs back. State is per world/room; it resets when the world or room changes or when a cinematic or
   non-solo scene runs.
2. **Recenter** (action 25, bindable key/button; default left-stick click or the key under Esc): zeroes both offsets and
   waits until the stick is neutral so the retail easing reaches centre without fighting a deflected stick. Conflict:
   the retail game uses the right-stick click to cycle camera modes; if recenter and the click share the button,
   `RightStickShouldRecenter` asks the retail "camera allows manual panning in this mode" routine (the **camera gate**),
   and if yes it swallows the mode switch.
3. **Smooth framing** (`smooth_camera_framing`): the base yaw/pitch pair that the camera consumes each update is passed
   through a lag filter (`Framing::Update`: `filtered = target - delta * 0.74`, delta wrapped to ±π); a jump above 0.35 rad,
   or a different world, room or camera object, resets the filter so cuts do not swim.
- Gate for all: solo only (the game-mode word of the preferences object is 0), not loading, no screen on the menu stack, no
  cinematic, world not paused, and the camera gate true.

### For us [inferred]

- **Mouse camera and mouse buttons**: gain high, cost low. We own the pad backend (`ps2_pad.cpp`, `ps2_pad_bindings.h`):
  raw mouse deltas -> right-stick bytes (PS2 sticks are 0..255 around 128: velocity-to-deflection with the same
  sampling/timeout), buttons and wheel pulses -> any `PS2PadBindings::Button`, capture toggle (F10 is free in our build,
  F2/F3/F4/F11 are used), and the merge rule "larger magnitude wins". Cursor capture/clip needs the window code (raylib:
  `DisableCursor`/`EnableCursor` give relative mode). No game code needed. Item "Mouse camera" in QOL says it "needs the
  game's camera"; with the stick approach it does not.
- **Mouse in menus** (hover/click): original work. Cheap tier first: wheel = Up/Down pulses and left/right click =
  Cross/Circle while a menu is marked (we already mark menus: `[mksm-menu]`, `markMenu`). Pointer hover needs menu row
  rectangles: the pause/list framework draws rows at positions computed from the list object (row pitch, origin,
  count), so rectangles are derivable for **list menus**; the front end's Flash-driven screens have no row table
  (`2026-12-10-options-menu.md`: "the code has no row table"), only a cursor index and animation states, so hover there
  means hand-measured rectangles per screen. Rank accordingly (see table).
- **Enhanced camera**: gain medium (angle hold is what players ask for), cost medium. Need in the PS2 code: (a) where the
  right-stick bytes become the camera's two float samples and where the dead zone constant lives; (b) the routine that
  says whether manual panning is allowed (OpenShao's gate; the MKSMHook free camera knowledge in QOL may already know the
  camera object: "PAL addresses are its US ones moved, the code 0x2D0 higher"); (c) the yaw/pitch pair the camera
  consumes per update, for smoothing; (d) the camera-mode cycle on R3. Mark smoothing optional.

## 5. Ko-op and Versus input for two players

### How OpenShao does it [read] (`controller.cpp`, `controller_mode.inl`, `controller_compat.inl`, `keyboard.cpp`, `versus_input.cpp`)

- The game sees up to four pad ports (an XInput emulation: handles, capabilities, get-state). `controller::Update` runs on
  the window thread and caches a snapshot per slot; game threads only read caches (`Poll(port)`), so no device API is
  called from game threads.
- **Slots are assigned by SDL gamepad arrival**, with a rule for Ko-op: `SetMultiplayer(bool)` is called from the game's
  own mode callbacks; on entering multiplayer with **one** controller the controller **moves to port 1** (player 2) and
  the keyboard (+mouse) becomes player 1 on port 0; with **two** controllers each takes a port and the keyboard drops
  out (`UpdateKeyboardPort` -> `KeyboardPort()` = -1). Leaving multiplayer re-packs controllers from port 0. A device added
  during a Ko-op session fills the empty slot, and a first controller after a keyboard-only start goes to P2. If P1's
  controller disconnects mid-Ko-op the keyboard takes P1 again.
- **Mode source**: the game's mode setter is wrapped (mode 0 solo, 1 Ko-op, 2 Versus -> `SetMultiplayer(mode != 0)`) and
  the front-end screen stack is read (`SyncRetailFrontendMode`: top screen is the main menu with row Ko-op/Versus
  highlighted, the character select, the save list for a Ko-op save), so the assignment is right **before** the mode is
  confirmed: at the roster, port 1 already exists. The same function writes the rumble-enable mask word.
- **Port 1 is advertised as connected only in multiplayer** ("standby"): the game caches capabilities when a port appears,
  and P1's input is never copied to P2 ("Ko-op requires two advertised sources"). Rumble is per slot, game vibration
  forwarded to the slot's motors, and motors advertised from P1's controller while P2 is on standby.
- **Versus**: the game's Start press both pauses and skips the round intro; `versus_input.cpp` wraps the pause-input read
  and the intro skip so Start during the intro is consumed (the merged pressed-edge word and each port's own edge words
  are cleared of the Start bit) and only Back pauses. The Versus roster entry needs two devices, so one query is relaxed in
  solo "shared selection" mode.
- Ports keep separate 25-action bindings per device but the **same bindings for both players** (one table).

### Ours today [read in docs]

`patches/0096`: the keyboard and the first gamepad together on port 0; port 1 reads the second gamepad (`PS2X_PAD_PLAYER2=pad1`
puts the first gamepad on P2 with P1 on the keyboard alone). Patch `0110` stops P2's gamepad changing P1's prompt device.
Not yet checked by hand: Ko-op with two devices (QOL: "second pad port of the runtime needs checking").

### Gaps and ideas [inferred]

1. **Automatic assignment from the game mode** instead of a setting: read our mode word (the preferences object field at
   `+0x88`: 0 solo, 1 Ko-op, 2 Versus; the same field appears in OpenShao and in our Ko-op test-save note "Ko-op word `+0x88` = 1") and
   re-pack: Ko-op + one gamepad -> gamepad = P2, keyboard = P1; two gamepads -> pads P1/P2, keyboard idle; solo -> all on P1.
   Gain: high for "keyboard + one pad" Ko-op, which is the common PC case; cost low-medium (state read each frame in the
   pad backend, no game hook). Needs the mode at the time of the character select: read the front-end state, as they do.
2. **"Port 1 present" gating**: our game presumably queries pad state/info through libpad; verify the second port reports
   disconnected in solo (the Ko-op join prompts "Player 2 press START" depend on it) [inferred].
3. **Start skipping the Versus intro**: probably no equivalent need if the PS2 game behaves the same; check Versus on PS2
   with Start (the merged edge word at `0x6B4642` and per-port words).
4. **Rumble per slot**: not in our scope yet (no PS2 rumble path noted).

## 6. Text, language packs, separate voice language

### How OpenShao does it [read]

- **Catalog** (`menu_text.json`, embedded at build; `menu_text.cpp`): version 1, `languages -> locale -> key -> UTF-8
  string`, English mandatory fallback, plus a `graphics` table mapping texture CRC -> caption key. Keys are semantic
  (`main.*`, `settings.*`, `binding.*`, `system.*`, `pause.*`, `key.*`, `value.*`, `language.*`). At parse time every
  string is test-encoded: `EncodeNative` maps UTF-8 to the game's byte codes (Latin-1 only; control and 0x80..0x9F
  rejected; per-string byte limits 95 for menu text, 127 multiline, 255 system) so a bad translation fails at build, not at
  run time. The Portuguese pack's font reuses a/o-umlaut codes for nasal vowels, so strings are remapped when that pack is
  active (`translated_font`). Six locales (en, fr, de, es, it, pt-BR).
- **Where text enters the game**: (a) menu captions drawn as text on their own coordinates (section 2); (b) the game's
  text-fetch routine accepts host ids and maps them to catalog strings, and strings the game keeps (pause rows, footers)
  live in guest memory the port allocated; (c) system messages: the game's loader is given a serialized table built from the
  catalog by redirecting the resource pointer for the duration of the load; (d) a wrapped text draw swaps one "wait" string.
- **Language packs as mods** (`language_pack.cpp`, `language_archive.cpp`, docs/LANGUAGE_PACKS.md): a pack is a folder
  of replacement resources keyed by the original archive's record number (compressed or raw), translated font pages,
  voice files by original file name, movie audio, editing-source JSON for 1,751 text entries and 12 system entries. The
  runtime **overlays virtual files** over the game's archive reads: first read of a resource asks the active packs, else
  the original; fonts are patched in guest memory at load; movie audio is spliced into the original movie stream by a
  planned list of byte ranges (`PlanMovie`: parse MPEG program stream, replace audio packets, keep the video untouched).
  Installation checks SHA-256 of the original and of every patched result (xdelta patches). `PackSelection {text, voices}`
  lets one pack contribute **text and voices independently**.
- **Text vs voice language** (`voice_language.cpp`): the game reads one "console language" getter in several places. The
  port hooks that getter and **branches on the return address** of the caller: the shared voice-bank loader, the voice-bank
  remapper and the movie-audio selector get the *voice* language index, every other caller (text, fonts, tables) the *text*
  language index. So two settings, two languages, with no change to the game's tables. Changing either language saves
  and **restarts the process straight into the main menu** (`restart.cpp`, `restart_boot.cpp`): a prepared child process
  is started with the new language and `--resume-main-menu`, waits for the parent to release its data and save locks, the
  parent is then closed; the child skips the two start-up movies and the title screen, runs only the profile setup, so
  the player lands where they were. A failure before the commit keeps the current session.
- **Credits**: translated credits are enabled only after the pack validated; a pair of hooks lets a leading marker in a
  credits line select a font style (`language_credits.cpp`). Contributors: `docs/TRANSLATION_CREDITS.md`.
- **Process for translators** (`docs/TRANSLATIONS.md`): issue form to offer a language, maintainer provides sources;
  launcher text separate, one JSON per language, a test checks keys and placeholders.

### Compared with ours [read in our docs]

| Topic | OpenShao | Ours |
|---|---|---|
| Menu/PC strings | JSON catalog with fallback to English, encoded and length-checked at build | `label_*` port strings in code, a text pack of `<number> = <text>` over a disc set (`src/text_pack.h`), `tools/text_pack.py check` |
| Game text | replacement resources (record-level) | text pack applied to the text tables at load (any length, new buffers) |
| Languages | six; Portuguese as a mod that also carries font pages and a dub | five disc sets + packs in `Packs/lang`, language row in launcher and PC rows; pt-PT planned |
| Voices | separate voice language | none: "the game always runs its English set (voices stay English)"; PAL disc has no per-language voice file (`2026-12-11-sound-options-and-language.md` B3) |
| Applying a language change | restart straight into the main menu | "waits for the next start"; live switch listed as next |
| Font for other alphabets | translated font pages | one font; accents covered, others not |

### Ideas [inferred]

- **Restart-into-main-menu for settings that cannot be live** (language now; maybe resolution scale or HD-pack style
  later). Gain medium (finishes the "language live" item without finding every reader of the language word), cost
  medium: launcher/runner relaunch with `--resume` flag, a boot path that skips the logos and the title (we already skip
  movies with `MKSM_SKIP_MOVIES` and have Continue). Risk: the relaunch handshake (save locks, the single-instance rule).
  Their Prepare/Commit/Cancel split (start the child first, close the parent only after the child is ready) is the part
  worth reusing.
- **A string catalog check at build time** like `Catalog::Parse`'s test-encode: our `tools/text_pack.py check` covers
  packs; the port's own `label_*` and PC strings in other languages could be checked the same way if we translate them.
- **Voice language**: only possible if the PAL archive holds more than English speech. Our note (inferred): the asset
  table at `0x4E1678` indexed `base + language` by `0x169DF0`, `0x169E08`, `0x16A338`, `0x17F228`, `0x17F768` might be
  per-language speech banks or spoken-line data, not confirmed. If it is speech, an OpenShao-style split is cheap: our
  `pickLanguage 0x227378` is a **single function** returning the disc set; the text path is already isolated by wrapping the
  boot text queue (`0x1CFB98`), so a second value could be returned to the asset-index callers by their return address.
  If those assets are not speech, a voice language means replacing audio resources, which is a mod format (their packs
  are the model: overlay by resource id, SHA-checked) and a big job. Gain low (English voices are the game's character),
  so keep it last. First find out what `0x4E1678` holds (trace `0x1E4E90`, already in `2026-12-11` next steps).
- **Mod-style text/font packs with credits**: our `Packs/lang` is the right size; the one extra thing in their approach is
  translated **font pages** for non-Latin text, which in our case is just another replacement texture
  (HD pack mechanism) plus glyph-cell widths. Not needed for fr/it/de/es/pt-PT.

## 7. Ranked table

Gain = how much a player notices; cost = work; risk = chance of breaking something; "find first" = what to locate in the
PS2 code (or run) before starting. Confidence of the OpenShao mechanism in the first column: R read, I inferred.

| # | Idea (OpenShao ref) | Gain | Cost | Risk | Find first in the PS2 code |
|---|---|---|---|---|---|
| 1 | **Mouse as right stick + buttons + wheel, capture toggle** (`mouse.cpp`, `mouse_state.cpp`; R) gives mouse camera with no game code | high (mouse camera is requested, QOL) | low (pad backend + raylib cursor modes) | low (only active when captured) | whether the camera consumes the right stick with a dead zone and returns on release (read the camera's stick decode); F-key for the toggle |
| 2 | **Automatic Ko-op assignment from the mode word** (`SetMultiplayer`, `SyncRetailFrontendMode`; R) so keyboard + one pad = P1 + P2 | high | low-medium | low-medium (a bad mode read leaves P2 dead) | the mode word (preferences `+0x88`) address and the front-end screen/selection state at the character select; whether libpad reports port 1 connected in solo |
| 3 | **Pre-composed icon pages per style** (their glyph-rect RAII, translated font pages; I) as a first Xbox/PlayStation icon swap, overlays only for keycaps | high | medium-low | low | miss name of the normal font page; HUD atlas button cells; extra icon art cells on the pages |
| 4 | **Hierarchical PC pages in the pause list by swapping the row table + fake label ids** (`ed_nexus_hooks.inl`, `pause_recomp.cpp`; R) | medium-high | medium | medium (list object fields, selection reset, Back handling) | the list object's row pointer / count / selection / font-scale / padding offsets, its event callback numbering, a free fake-id range in `0x1E7158` |
| 5 | **Controls page in the game's own menus with capture** (`recomp_input.h`, `Process`; R) | medium-high (QOL "left") | medium | medium | capture flag in the pad backend; 16 rows x primary/alt layout fitting the list (3-4 rows per page with shoulder paging, as `UpdatePaging`) |
| 6 | **Enhanced camera: angle hold + recenter** (`camera_angle.cpp`; R) | medium | medium | medium (camera modes, rooms, R3 conflict) | where stick samples become camera inputs and the camera gate; per-room reset points; the R3 mode cycle |
| 7 | **Restart-into-main-menu for language** (`restart*.cpp`; R) | medium (closes the "language live" item) | medium | medium (process handoff) | boot path that skips logos/title; what state the profile needs; launcher relaunch flags |
| 8 | **Mouse buttons/wheel as menu pulses** in list menus (our `markMenu`; I) then hover on list menus | medium | low (pulses) / high (hover on Flash front end) | low / medium | row origin and pitch of the list object; front end has no row table |
| 9 | **Menu input independent of bindings** (`raw::Navigation`; R) arrows/Enter/Esc always navigate | low-medium | low | low | none (pad backend) |
| 10 | **Native message box for port notices** with a host text id (`Message` in `survival_session.cpp`; R) | low | low | low | `0x180668` argument convention; a kind that waits and freezes |
| 11 | **Display change trial with 15 s revert** (`PreviewDisplay`; R) | low | low | low | none |
| 12 | **Footer fitting with the game's measure** (`NativeFooter`; R) | low-medium (long key names) | low | low | the width routine's call convention; footers 1418..1425 |
| 13 | **Enhanced camera smoothing** (`Framing`; R) | low-medium | medium | medium | yaw/pitch pair per update; cut detection |
| 14 | **Per-row hint line** under a settings page (`Draw`; R) | low | low | low | a free text position in the page layouts |
| 15 | **Separate voice language** (`voice_language.cpp`; R) | low | medium if banks exist, high if not | medium | what the `0x4E1678` per-language assets are (trace `0x1E4E90`) |
| 16 | **Pointer hover in front-end screens** (original; not in OpenShao) | low-medium | high | medium | per-screen row rectangles of the Flash-driven screens |

Not worth copying: device-following prompts (they have none), per-slot rumble (no PS2 rumble path yet), the Xbox
XInput capability emulation (our pad path is not XInput), the SDL controller database file (raylib/SDL mapping already
covers gamepads; revisit if a pad is reported unmapped).

## 8. What to run or read first (shortest path)

1. Mouse: nothing in the game code; a pad-backend change plus a cursor toggle. Check by hand that the camera's right-stick
   behaviour is acceptable with velocity input.
2. Ko-op mode word: log it from a run through the main menu, the Ko-op roster, a Ko-op save load and a Versus start, to see
   when it takes its value (`[mksm-...]` diagnostic, removed afterwards).
3. Normal font page miss name (`PS2X_HD_TRACE=1` in a menu with normal-font prompts).
4. Pause list object layout (static read, `2026-12-10-options-menu.md` has the pause list; add the object fields).
5. Camera stick decode and the manual-camera gate (static read, around the camera update; MKSMHook's US addresses moved by
   `+0x2D0` for code).
