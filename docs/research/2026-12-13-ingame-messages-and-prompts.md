# In-game message boxes and button prompts (2026-12-13)

Read-only reverse engineering from Ghidra's pseudo-C export, the disassembly of `game/SLES_535.24`
(`tools/ee_disasm.py`) and the ELF's data. Nothing was run. Addresses and behaviour only. Confidence per item:
**read** (seen in code or data), **inferred** (from structure or the text table), **open** (needs a run).

Word layout of the game's pad words (`0x6B4630`), as `src/mksm_overrides.cpp` already uses it (kButtonCross 0x40,
Triangle 0x10, Square 0x80, Up 0x1000, Right 0x2000, Down 0x4000, Left 0x8000): **Cross is 0x0040 in the game's own
words, not 0x4000** (0x4000 is Down there). The in-game code below confirms it (read).

## A. The in-game message manager

All of Raiden's / characters' tutorial and help boxes, the "has been unlocked" notices, the "Press = to continue"
style waits of play and the bottom-corner prompts ("R2 Activate") are **one component**: a message manager object at
`0x5D0E20` (vtable-style callbacks registered in a table around `0x4BAE..0x4BB5..`; the map object type
"messagetext" is registered by `0x17FA10`). It holds 15 request slots of 0x4C bytes starting at `0x5D14F8`
(object + 0x6D8). Only slot 0 is ever shown. It does **not** use `0x2FA260`, `0x319CB8` or `0x1981A8` (see A3).

### A1. The functions (all read)

| Address | End (next fn) | First word | Role |
|---|---|---|---|
| `0x17DE08` | `0x17E318` | `27BDFFB0` | **per-frame update**: fade in/out state machine, countdown, **the dismiss button read**, freezes or unfreezes the game (`0x1DB9C0` / `0x1DB9D8` set `*0x5E1960`) |
| `0x17FD58` | `0x17FD80` | `27BDFFF0` | thunk `0x17DE08(0x5D0E20)`; called every frame by the in-game tick `0x1D6B78` (its first call), and by the fade loops `0x191068` / `0x1911A0` |
| `0x17F3B8` | `0x17F5C8` | `27BDFF90` | **per-frame draw**: if the manager may run (`0x17DD88`) and slot 0 is active it looks the text up (`0x1E7158(id)`), draws it (`0x17EB60`, or `0x17F078` for kind 3), then the frame (`0x17F5C8`); else clears the sprites (`0x19A538`) |
| `0x17FD18` | `0x17FD58` | `3C020051` | thunk `0x17F3B8(0x5D0E20)` (skipped while `*0x51755C == 1`); called from the game display frames `0x1862E0` and `0x18E3B8` |
| `0x17EB60` | `0x17F078` | `27BDFF30` | text layout and drawing for every kind except 2 and 3 (also draws the "=" glyph prompt, see A2) |
| `0x17F078` | `0x17F3B8` | `27BDFF10` | kind 3 (the "Continue / Quit" style choice box) |
| `0x17F5C8` | `0x17FA10` | `27BDFF20` | the box frame / bars (sprite helpers `0x19A400`, `0x192040`, `0x196AA0`, `0x1973D8`, `0x197868`) |
| `0x17E318` | `0x17E968` | `27BDFF60` | **enqueue** a request (a 0x4C-byte record: +0x00 = 1, +0x14 kind, +0x18 text id; copies the kind's template `0x4BAA30 + kind*0x4C` into the first free slot, 15 slots) |
| `0x180668` | `0x1806D8` | `27BDFF80` | enqueue `(textId, kind)`; used by the script command 0x20A (inside `0x1ACA88`) and by the game-over tip (`0x11E698`, `0x11ED30`: kind 3, ids 239..289 = the tips) |
| `0x180798` | `0x18084C` | `27BDFFA0` | enqueue from a "messagetext" map object (id, kind, x, y, colour bytes from the object) |
| `0x17FD90` | `0x17FDD8` | `27BDFFA0` | enqueue kind 7, text id 0x2C (44, "TEST YOUR MIGHT ...") |
| `0x1B53F0`, `0x1B5C10`, `0x1C8B10` | | | pick-up object messages (kind 0, ids from the object), kind 13, and the "join in" prompts (kinds 10-12) |
| `0x1802F0` | `0x180438` | `27BDFFA0` | clear all slots, release the voice handle |
| `0x17DD88` | `0x17DE08` | `3C020063` | "the manager may run": not in a cutscene (`*0x62AF30 == 0`, `*0x71E7E4 < 1`), the fade overlay inactive (`0x2F7CC8`), `*0x4BAA1C != 1` |
| `0x1800C0` | `0x180120` | `27BDFFE0` | "dismiss pressed?" (same test as the update; only reachable through the table entry at `0x4BB300`) |

Every enqueue goes to `0x17E318`; the text is always fetched as `0x1E7158(id)` (string table `*0x5E3A68`, id < `*0x4D7D94`)
every frame the box is drawn, and `0x1E71B8(id)` gives its speech/voice handle.

**Best hook for "a box is up":** none of these is called only while a box is visible. Options, in order of preference:
1. Read memory (no hook; the game's own test `0x17FDD8` does the same for kinds 6/8/9): a modal box that waits for the
   button is `u32[0x5D14F8] == 1` (slot 0 active) and `u32[0x5D1524] == 1` (slot's wait-for-button flag) and
   `u32[0x5D14DC] == 0` (fully shown; 1 fading in, 2 fading out). Read (high confidence).
2. A `GuestHook` on `0x17F5C8` (the frame draw): reached once per frame only while slot 0 is drawn (all kinds), so a
   "box seen this frame" timestamp works as `startScreenSeen` does. `0x17EB60` is the same for the text kinds.
3. A `GuestHook` on `0x17DE08` itself (runs every frame; check the memory above in `before`).

### A2. Which button dismisses a box, and where it is read

- **Cross**, read from the merged **newly-pressed edge** word of both pads: `0x2C79A0(0x6B4630, mask, 2)` is true when
  `(u16[0x6B4642] & mask) == mask`. `0x6B4642` is `pad + 0x12`: the OR of both ports' edge words (`0x2C6B40` builds it:
  held at +0x10, pressed at +0x12); `0x2C7570(pad, 2)` returns the same word. Read.
- The mask is **`u32[0x5D14C0]` (object + 0x6A0), set to 0x40 (Cross) by `0x17FF50`** (init, called by `0x17FA10` and
  `0x17FB88`); nothing else writes it (the other `0x6A0` stores in the code belong to other objects). So the port can
  also change the dismiss button by writing that word (it is reset to 0x40 each time the manager is re-initialised).
- Call sites of the pad read inside `0x17DE08` (read): `0x17E214` (the normal wait: kinds other than 3),
  `0x17E130` (kind 3: Cross accepts), `0x17E158` (kind 3: Down, edge 0x4000, lowers the selection `*0x4BAA2C`),
  `0x17E190` (kind 3: Up, edge 0x1000, raises it to at most 1). `*0x4D8EF0 == 1` would also dismiss (never written: 0).
- Dismissal sets the slot state to 2 (fade out), clears `*0x6CC340` (below), and the next frames clear the slot via
  `0x1802F0`.
- Only the **edge** of the merged word matters, so the port's menu bindings must produce the Cross edge in that word
  while a modal box is up; held-state bindings do not matter for this component.
- The box also draws the dismiss icon itself: for a waiting box `0x17EB60` draws text id **391 = "="** (the Cross
  glyph alone, `0x1E7158(0x187)`) next to the message, with the font object at `object + 0x6A8` (`0x5D14C8`).

### A3. The existing hooks do not see these boxes (read)

- `0x2FA260` (message box rectangle) is only called by `0x2FAA70` (a wrapper, six callers at `0x2F9514`..`0x2F9744`
  inside `0x2F8F98`, the system dialog drawing) which the modal system dialog loop `0x2F9808` (25 callers) drives. That
  is the memory card / controller / save dialogs ("Press = to continue" ids 50, 68, 82 of the **[system]** table,
  "{} Move = Accept" footers). Not the in-game manager.
- `0x319CB8` (front-end frame) is called by those loops and by cutscene and fade loops (`0x191068` etc.), never by
  `0x17DE08` / `0x17F3B8`: the manager is updated inside the normal game tick.
- `0x1981A8` (menu list drawing) has three callers (`0x13F0D0`, `0x1A8D20`, `0x1AA6F8`: menus only).
- What the existing hooks do see of a box: its text goes through the font (`0x37E4B8`, so the wide-screen glyph hook) and its
  frame through the sprite code (`0x265F50`, `0x266B10` lists), nothing more.
- The footers of the pause menu are separate (Part B).

### A4. State and flags (all read; addresses = object `0x5D0E20` + offset)

| Address | Offset | Meaning |
|---|---|---|
| `0x5D14F8` | +0x6D8 | slot 0 active (1 = a box is queued/shown); slots follow at +0x4C |
| `0x5D150C` | +0x6EC | kind of the box being shown |
| `0x5D1524` | +0x704 | slot 0: waits for the dismiss button (template word at slot +0x2C) |
| `0x5D1528` | +0x708 | slot 0: freezes the game while shown (`0x1DB9C0` sets `*0x5E1960 = 1`, `0x1DB9D8` clears it) |
| `0x5D14DC` | +0x6BC | 1 fading in, 0 steady, 2 fading out |
| `0x5D14E8` | +0x6C8 | 1 in "bar" mode (kinds 6/8/9, the character-conversation style) |
| `0x5D1534` | +0x714 | countdown; set to 10 again when the same kind is re-sent (this is how a "R2 Activate" prompt stays while the player stands in its trigger and vanishes about 10 frames after) |
| `0x5D14C0` | +0x6A0 | the dismiss mask (0x40) |
| `0x5E1960` | | "game frozen" (also set by `0x161AC0`, i.e. not exclusive to messages) |
| `0x6CC340` | | set to 1 every frame while a modal box waits (not set for kind 3), cleared when dismissed; also set to 1 by the frozen-world render helpers `0x2F47C8`, `0x2F4900`, `0x2F4C78` (a "frozen update" marker, read by input/HUD code) |

Templates, `0x4BAA30 + kind*0x4C` (read; words: +0x0C x, +0x10 y, +0x2C wait, +0x30 freeze, +0x3C frames shown, 0 = until
dismissed): kind 0 (x 320, y 370) **waits and freezes**, kind 3 (320, 150) waits and freezes (choice box with Up/Down),
kind 13 (320, 370) waits and freezes, kind 6 (x 15, y 410, bar mode) waits and freezes, kinds 1/2/5/8 are timed (60, 160,
300, 120 frames), kinds 4 (right-aligned at 32 px from the right, y 410), 7, 9, 10-12 last as long as they are re-sent.
So the kinds that need the menu pad: **0, 3, 6, 13** (wait flag 1). The text id to kind assignment is in the level
scripts (script command 0x20A, in the WAD): **open**, not derivable statically.

## B. How button prompts are drawn

### B(a). Glyphs in font text (read)

- A button icon is an ordinary **character of the string** (`=` Cross, `~` Triangle, `*` Square, `|` Circle, `#` L2,
  `$` R1, `^` R2, `@` L1, `` ` `` right stick, `]` left stick, `{ }` up/down, `< >` left/right).
- Text path: `0x2F5778` / `0x2F6638` / `0x2F5188` / `0x2F53A0` / `0x2F5B68` (the DrawText family of
  `drawtext.cpp`) -> `0x37F930` (queue, one record per line) -> `0x37E878` -> `0x37EC80` -> **`0x37F138` builds the
  vertices** -> `0x37E4B8` packs them. Widths: `0x2F5F90` (GetTextWidth), `0x2F6A90` (MeasureTextBlock).
- **Character to glyph**: `0x37FE40` (fonts without flag 2: a-z and 0xE0.. are upper-cased first) and `0x37FEE0` (flag 2,
  the large font, no case folding) look the byte up in a 256-byte map: **`0x52D810`** and **`0x52D910`**. The maps are
  empty in the ELF (zero) and **filled at load** by `0x2F4CC8` (`ProcessFontKerning`, 256 entries of 0x104 bytes from
  the font's kerning file, `+0x1C`) through **`0x37FF50`** (`void(flags, glyph, char)`, 8 instructions, first word
  `30C600FF`): `map[char] = glyph`. The loader callback is `0x2F62C8` (`ProcessKerningData`, first word `27BDFFE0`).
- **Glyph cell**: the font object keeps `float glyphRect[256][4]` (u0, v0, u1, v1 in texels) at **object + 0x6EFC**,
  and widths/kerning in the tables `0x6E5888` (normal) / `0x6EDC88` (large), 0x84 bytes per glyph (byte 1 width, byte 3
  y offset, +4 kerning nibbles). Fonts: normal `0x6DD130` (flags 1), large `0x6CC350` (flags 2), `0x6D4A40` (flag 4,
  uses the normal maps); `0x37F6E0` (`Font_Init`) uploads the texture (`0x37DFC8`).
- **The texture** is one 256x256 PSMT8 page per font. In the HD pack's font page (`...-00002213.png`, checked in a
  rendering) the capitals, small capitals, digits, punctuation and accents fill the top rows; the **bottom two
  rows hold the pad icons**: L1, L2, R1, R2 (pill-shaped), then analog stick, arrows, Square, Triangle, Cross, Circle,
  and a green circle. They are drawn from the same page as the letters, so an icon is just a glyph cell.
- Cell indices of the icon characters: **open** (the map is only filled at run time; dump `0x52D810 + ord(c)` after boot
  to get them: `=`, `~`, `*`, `|`, `#`, `$`, `^`, `@`, `` ` ``, `]`, `{`, `}`, `<`, `>`).

What this allows (hook points):
1. **Remap a character to another glyph cell**: write `g_charMap[c]` (`0x52D810`, and `0x52D910` for the large font)
   after the kerning load finished (hook the end of `0x2F62C8`, or call `0x37FF50`). It changes every draw at once and
   keeps widths (the width/kerning tables are per glyph index). Good for swapping the Cross/Circle/Square/Triangle icons
   for the connected controller's (Xbox: A/B/X/Y cells in an extra page row) **if the replacement art sits in glyph
   cells**: the cell rectangles are the font object's own, so either use free glyph indices (check the 256 map for
   unused ones) or replace the font texture region (HD texture replacement already hashes this page).
2. **Replace an icon by text** (key names): a character cannot become several glyphs in the map. Rewrite the
   string instead. Two places: (a) the text table at load (what `mksm_overrides.cpp` already does for the 30 system
   strings and the text packs; strings are separately allocated, so a longer string needs a new buffer and the table
   pointer `*0x5E3A68` entry updated), (b) **`0x1E7158(id)`** (first word `3C03004D`, 8 instructions): every message
   draw fetches its text through it each frame, so a hook there can return a substituted buffer (cache per id; invalidate
   when the controller or the bindings change). Callers that copy the pointer once exist too (menus), so combine with (a)
   for fixed text. Width measure and drawing use the same pointer, so the box sizes itself.
3. Do it at the font level instead: hook **`0x37F930`** (the one queue every DrawText call funnels through, 5 callers;
   first word `3C02004F`) and **`0x2F5F90`** (width) to translate the string there. More work (widths are measured
   before and in other callers `0x2F6A90`, `0x2F6CD0`), so prefer 2(b).

### B(b). The HUD "R2 Activate" prompt (read + inferred)

It is **font text**, not a sprite: [text] id 60 = `^ Activate`, id 68 = `^ Interact`, id 1 = `^ Pick up`
(`^` = the R2 glyph; ids of the [text] section). It is a message-manager request (kind 4, the bottom-right corner: template x = 32 from the right
edge, y 410, no wait, shown while re-sent) put in by a map "messagetext" object (`0x180798`) or a script command
(`0x20A`), drawn by `0x17EB60` -> `0x1805C0` (the colour/alpha ramp) -> `0x2F5778` or `0x2F6638` -> glyph path above.
Which id/kind a given trigger uses is in the level data (inferred; the kind 4 layout is read, the id association
by the text table's wording). Hooks: B(a) 1 or 2(b); the `0x17EB60` call is the place to know "this is a prompt".

### B(c). Other hard-wired button pictures

- **Pause menu / Start screen footers** (read): whole strings of the text table with the glyph characters in them:
  ids 1418, 1419 "= Toggle Map  ~ Exit  </> Navigate", 1420-1421, 1423 "= Select  ~ Exit  {/} Navigate", 1422 "~ Exit
  {/} Navigate", 1424 "= Select  ~ Restart ...", 1425 "= Accept ~ Exit {/} Navigate </> Adjust". Drawn by `0x19DE68`
  (ids 1418, 1420), `0x1A2870` (same), `0x1A8D20` (1425), `0x1AA6F8` (1423, 1424), `0x1AAB90` (1422; also the
  conversation message in the pause), with `0x2F5778`. So the text path above covers them (2(a) or 2(b)).
- **Front-end footers** (the port already knows these): single-glyph strings ids 1458 "=", 1459 "~", 1460 "|", 1461 "*"
  drawn next to a word (1453 Accept, 1454 Cancel, 1465 Enter, 1466 Back ...) by the Options/Kontent code
  (`0x12E760`, `0x1306B0`, `0x135528`..`0x13E200` call `0x1E7158(0x5B2/0x5B3/0x5B5/0x5BA/0x5BB)`), through `0x2F5188`.
- **Sprites, not font** (read in the HD pack, code not traced): a 256x256 HUD texture of coloured PlayStation face-button
  icons (triangle green, square pink, cross blue, circle red, in dark discs), the L1 pill, arrows, key and ? icons and
  the red "FINISH HIM / HER" lettering; it is drawn as sprite objects (not by the font), so the fatality-input prompts
  and a few HUD marks cannot be changed by text hooks. Replace it as a texture (the port's HD replacement already
  matches textures by hash) or find the sprite object that draws it (**open**).
- The message kinds 2 and 3 draw their button pictures as **sprites** too (`0x17F5C8` cases 2 and 3 through
  `0x19A6C0`, `0x1973D8`, `0x197868`, ids `0x99`, `0x9B`, `0x9C`, `0x82 + language`): the "Test Your Might" mash icon and
  the "Continue / Quit" labels are pictures (the Up/Down/Cross handling stays as in A2).
- System dialogs (card, controller, save: [system] table) use the same glyph characters ("{}  Move  =  Accept",
  "Press = to continue") through the `0x2F8F98` draw; the same text-path hooks apply.

## Summary of the key addresses (confidence)

- Message manager object `0x5D0E20`; update `0x17DE08` (end `0x17E318`, first word `27BDFFB0`; thunk `0x17FD58`,
  called from the in-game tick `0x1D6B78`); draw `0x17F3B8` (end `0x17F5C8`, `27BDFF90`; thunk `0x17FD18`); enqueue
  `0x17E318` (high).
- Modal box up: `[0x5D14F8]==1 && [0x5D1524]==1 && [0x5D14DC]==0` (high); freeze flag `[0x5E1960]` (medium: shared).
- Dismiss: Cross, edge word `u16[0x6B4642]`, mask `u32[0x5D14C0] = 0x40` (high); kind 3 also Up/Down 0x1000/0x4000.
- Existing hooks (`0x2FA260`, `0x319CB8`, `0x1981A8`) do not see these boxes; they see the system dialogs (high).
- Font: `0x37F138` builds glyphs, `0x37E4B8` packs; char map `0x52D810` / `0x52D910` set by `0x37FF50` from the kerning
  load (`0x2F4CC8`); glyph rectangles at font + `0x6EFC`; icon cell indices open (needs a run).
- Text fetch `0x1E7158(id)` is the single point to substitute prompt text (high).

## Part C: in-game menus not caught (2026-12-13, follow-up)

Read-only, same sources. **One framework runs all of them**, so one hook is enough (high confidence).

Correction/complement to the pad layout: the game's words are `0xFFFF ^ (data[2] << 8 | data[3])` of the pad data:
Select 0x0100, L3 0x0200, R3 0x0400, Start 0x0800, Up 0x1000, Right 0x2000, Down 0x4000, Left 0x8000, L2 0x0001,
R2 0x0002, L1 0x0004, R1 0x0008, Triangle 0x0010, Circle 0x0020, Cross 0x0040, Square 0x0080 (read: `0x19EC40` opens
the Select pause on 0x100 and the Start menu on 0x800; `0x190588` below maps 0x10 to Back, 0x40 to Accept).

### C1. The common in-game menu framework (read)

An object at **`0x5D20E0`** (the "GameDisplay menu manager": +0x5C current screen, +0x6C close flag, +0x694 sound
mask, screens are data descriptors such as `0x4C6308`, `0x4C6168`, `0x4C74B0`, built by `0x18FAF8`) is driven by
**modal loops**, each of which runs the same three calls every frame until the close flag +0x6C is set:
`0x190AC0(obj)` (input), `0x19ACB0(obj, flag)` (draw all elements), `0x319CB8(0x6FA978)` (present a frame; also the
port's "dialog frame"). Only seven functions call `0x190AC0`, all in-game: `0x19F2B0`, `0x1A2D40`, `0x1A55E0`,
`0x1A76F0`, `0x1A9958`, `0x1A9CD0`, `0x1A9E18` (disassembly scan of every `jal`; no front-end caller).

| Address | End (next fn) | First word | Role | Confidence |
|---|---|---|---|---|
| **`0x190588`** | `0x190AC0` | `27BDFF90` | **the menu input read**: polls the pad (`0x2C6B40(0x6B4630)`), takes the newly-pressed word (`0x2C7570(pad, port)`; port 2 = both pads, else the port of `0x2C6F48`) and turns it into one event: Up 0x1000 -> 0, Down 0x4000 -> 1, Left 0x8000 -> 2, Right 0x2000 -> 3, **Cross 0x40 -> 4 (accept)**, **Triangle 0x10 -> 6 (back)**, Start 0x800 -> 7, Select 0x100 -> 8, R3 0x4 -> 0xB, 0x8 -> 0xC; plays the move/accept sounds. One caller (`0x190AC0`) | high |
| **`0x190AC0`** | `0x190CF8` | `27BDFFB0` | per-frame menu update: calls `0x190588`, runs the focused element's handler (`+0x54` of the screen, `+0x60` of the element), then moves the focus (`0x190350` up, `0x190118` down, `0x18FEE0` left, `0x18FCA8` right), Cross calls the element's `+0x5C` handler, Back (6) calls `0x19E098` or sets the close flag | high |
| `0x19ACB0` | `0x19ADF0` | `27BDFF90` | per-frame draw of the screen's elements (9 callers: the same loops plus `0x191298`, `0x191388`) | high |
| `0x1A2D30` | `0x1A2D40` | `3C03004C` | returns `*0x4C4C88`, "an in-game menu session is open" (see flags) | high |

**Recommended hook:** `GuestHook` before/after **`0x190588`** (it is where the pad is polled and read, once per frame,
only while one of these menus is open): set "menu bindings on" in `before`, off in `after`. Same effect with
`0x190AC0` (wraps `0x190588`). Nothing else reads the pad inside these loops (the only other pad readers in the area
are `0x19EC40`, which opens the menus, and `0x190588`).

### C2. The screens, each with its per-frame function (all end up in `0x190AC0`)

- **Statue "Save Game" screen**: script command 0x20C (inside `0x1ABF80`, the script command dispatcher, at
  `0x1AC510`) stores the player index in `*0x5D2798` and calls the thunk **`0x1A7918`** (end `0x1A7940`, first word
  `27BDFFF0`) = `0x1A55E0(0x5D20E0)`: **the Save Game loop `0x1A55E0`** (end `0x1A5888`, first word `27BDFF60`). Per
  frame it does `0x190AC0`, `0x19ACB0`, `0x319CB8`, `0x1DF360`; set-up `0x1A5888` (builds the nine slots: temp save
  buffers `0x1A7F68`, `0x1A63F0`, `0x1A6680`; title text 452 "Save Game", slot rows `0x1A4150` / `0x1A4C08` draw the
  character/level/%/time with `0x2F5778` / `0x2F6638` directly, which is why `0x1981A8` never sees it), tear-down
  `0x1A7940` (sets `*0x4B70F8`, `*0x4E5FC4` to 1). The same loop is also reached from the Select pause
  menu's save/load page (`0x1A9958` / `0x1A9748` -> `0x1A7918` when the page flag `obj+0x6B0` is 1).
  **`*0x4C4C88` is NOT set for the statue path** (only `0x19EC40`'s pause/Start entries and `0x1A2C90` set it), so use
  the `0x190588` hook, not that flag. No flag was found that is set for all menus (high for the loop, high that the
  flag does not cover the statue).
- **Yes/No confirmations in play**: one shared modal loop **`0x1A2D40`** (end `0x1A2EF0`, first word `27BDFF70`; 5
  callers), title text in `*0x5D2780`, result in `obj+0x70`: "Overwrite Save" `0x1A5C88` (id 453), "Load Game"
  `0x1A5DB0` (454), "Exit Game?" `0x1A8190` and `0x19BFB0` (424), "Upgrade" `0x19C138` (455). Its loop calls
  `0x190AC0`; so Cross/Triangle/Up/Down of these come through `0x190588` too. High.
- **Select pause menu** (the main list, 0x4C74B0 / 0x4C6168 descriptors): entered by `0x19EC40` (end `0x19EFA0`, first
  word `27BDFF90`, called every frame of play through `0x1A2A38` <- `0x1CCF10` <- `0x1D7A90`; not exclusive: it only
  tests Select 0x100 / Start 0x800 and opens the loop) -> modal loop **`0x1A9958`** (end `0x1A9CD0`, first word
  `27BDFF50`; the loop body is `0x190AC0` + `0x19ACB0` + `0x319CB8` + `0x1DF360`). It sets `*0x4C4C88 = 1` while open. Its
  sub-screens are their own loops that return to it: save/load = `0x1A55E0` (above), `obj+0x6AC` page = `0x1A9F58`
  (end `0x1AA220`, first word `27BDFF60`; uses `0x1AA220`), `obj+0x6B4` page = **`0x1A9E18`** (end `0x1A9F58`, first
  word `27BDFFB0`; the 0x578358 list, 0x319CB8 + `0x190AC0` each frame). The Options page of the pause menu draws its
  rows through `0x1981A8` (callers `0x1A8D20`, `0x1AA6F8`), so it is already seen there, but its input still comes
  through `0x190588`. Medium: which of `0x1A9F58` / `0x1A9E18` is Options vs Controls/Game Options was not traced.
- **Start "stats menu"** (moves, fatalities, abilities, collectables, upgrades; "Experience points ... upgrade your
  character's moves in the Pause menu" text, ids 425-460): `0x19EC40` -> **`0x19F2B0`** (end `0x19F650`, first word
  `27BDFF40`): set-up `0x19F650`, loop (`0x319CB8`, `0x379498`/`0x378D08`, page handling `0x19EFA0` or `0x19F120`,
  `0x190AC0`, `0x19ACB0`), exit `0x19FA78`. It also sets `*0x4C4C88 = 1` (`0x19EC40`). High. **The upgrade
  purchase is inside this menu** (Specials / Platform / Combos / Skill / Team pages, "Purchase", "Upgrade" rows;
  confirm dialog `0x19C138` -> `0x1A2D40`); no separate shop screen exists (inferred from the text table and the
  absence of another caller of `0x190AC0`).
- **Opened from an object, not a button**: `0x107BD0` (end `0x107CF0`, first word `27BDFFE0`, a handler in the
  `0x10xxxx` object code, reached by function pointer) wraps `0x1A9958`'s smaller sibling **`0x1A9CD0`** (end
  `0x1A9E18`, first word `27BDFFA0`, list `0x4C7A10`) with `0x1A2C90` / `0x1A2D00` (which set / clear `*0x4C4C88` and
  the world's freeze). Probably the pause forced by the game (e.g. a disconnected pad or a scripted pause); not traced
  further (low). It also reads input only through `0x190AC0`.
- **Game-over Continue/Quit**: not this framework; it is message kind 3 of the message manager (Part A: update
  `0x17DE08`; Up/Down/Cross at `0x17E190` / `0x17E158` / `0x17E130`). Same for every box of A.
- **Map select at statues**: none in the retail flow (no caller found; the "Map Select" list belongs to the debug menu
  `MKSM_DEBUG_MENU`, a separate module around `0x1A8110`+). **Warp Player** (id 422) is a row of the pause list
  (debug-style), same loop.

### C3. Hook points to use (summary)

1. **`0x190588`** (end `0x190AC0`, first word `27BDFF90`): the single menu input read for every in-game menu loop
   (statue Save Game, Select pause and all its pages, Start stats menu with upgrades, every Yes/No confirm,
   pause-from-object). Hook before/after to switch the pad to the menu bindings; high confidence. Equivalent: `0x190AC0`
   (end `0x190CF8`, `27BDFFB0`).
2. **`0x17DE08`** (Part A) for message boxes and the game-over choice (kind 3), or the memory test of A1.
3. Not usable alone: `*0x4C4C88` / `0x1A2D30` (misses the statue save), `0x319CB8` (many other callers, cutscenes).
4. For "which screen is open" if ever needed: `u32[0x5D20E0 + 0x5C]` is the index of the current screen and
   `u32[0x5D20E0 + 0x674 + 4*index]` its descriptor pointer (`0x191898` does this); the save screen's is `0x4C6308`
   (`0x1A5888`). Medium (not checked at run time).
