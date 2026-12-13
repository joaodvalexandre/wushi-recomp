# OpenShao's aspect-ratio logic mapped onto the PS2 port (2026-12-13)

Read-only study: OpenShao (`D:\Projects\Recomps\OpenShao`, GPL-2.0-or-later, static recompilation of the Xbox
release) `src/aspect_ratio.h`, `src/aspect_ratio.cpp`, `src/aspect_hooks.inl`, `tests/recomp_aspect_hooks_test.cpp`,
against the PAL ELF (`SLES_535.24`), the Ghidra export (`..\mksm-decomp`) and this port's
`src/mksm_overrides.cpp` / `docs/research/2026-12-10-widescreen-2d.md`. Nothing was built or run. No code is copied:
the rules are restated as formulas. Confidence: **high** (read in code on both sides), **medium** (matched by role,
strings or structure), **low** (guess, needs a trace).

The Xbox code calls the D3D-side helpers (`CorrectUiVertices`, `ExpandViewportTint`, `WithCanvasClip`) from the
adapted XboxXBERecomp SDK generated in its build folder; those call sites are not in the repository. Xbox addresses
below 0x20000 (`sub_00011DD4` ... `sub_00016866`) are MSVC incremental-link thunks: the HUD sprites store them as
their callbacks (`sprite+0x1FC`), which is why OpenShao can identify a widget by the value.

## 1. What OpenShao does

### 1.0 Model (the base every rule builds on)

- Ratio `r` = setting (`original` 4:3, `auto` = window, 16:9, 16:10, 21:9, 32:9). The 3D projection is widened; the
  2D canvas (640x480, centre 320,240) is drawn **fitted**: `CanvasScale(r) = (sx, sy) = (min(1, (4/3)/r), min(1, r/(4/3)))`,
  so wide outputs squeeze x (sx = 0.75 at 16:9) and tall outputs squeeze y (portrait/tall windows are supported).
- Default for any 2D draw inside a "canvas scope": `x' = (x + .5 - 320) sx + 320 - .5`, `y' = (y + .5 - 240) sy + 240 - .5`
  (= this port's "box" mode, plus the y axis), and the scissor is narrowed to the fitted box
  `[320(1-sx), 640-320(1-sx)] x [240(1-sy), 480-240(1-sy)]` (`WithCanvasClip`: existing scissors are mapped into it
  and restored after the draw).
- Everything else is an **exception** to the box: things that must fill the viewport (tints, backdrops, letterbox
  bars, modal veils) and HUD pieces that must sit at the viewport's corners (anchors).
- Anchors are pre-projection offsets: `dx = +/-320 (1/sx - 1)`, `dy = +/-240 (1/sy - 1)`; after the canvas squeeze they
  land the piece at the same distance from the output's edge as on 4:3 (at 16:9: dx = +/-106.67).

### 1.1 Table of behaviours

| # | behaviour | Xbox hook (what it is) | rule |
|---|---|---|---|
| C1 | 3D aspect | `UpdateCamera`: `*(0x639224)` = world (m_pWorldCamera owner) `+0x308` = camera; writes `camera+0x20` = r. The field is width/height, 640/480 set by the camera constructor `0x124450`; the projection `0x100900` divides x by it. Called after `0x11B290` (a per-frame routine that also caches XGetGameRegion) and `0x15AFA0` (guest input poll), so window resizes and camera replacement are caught | `aspect = r`; horizontal FOV widens, vertical FOV and viewport unchanged (Hor+) |
| C2 | screen-space ortho | `0x100B44` (matrix builder); only when called from `0x11C9D3` or `0x12F8E1` (the two centred screen-space projections of the sprite pass) | `m[0] *= sx`, `m[5] *= sy` (the sprite pass is squeezed by its matrix, not per vertex) |
| S1 | canvas scope for sprites | `0x11D140` (screen sprite pass) and `0x12F930` (second 2D pass: rectangles, loading) | sets `canvas_depth`: their D3D draws get the canvas scissor |
| S2 | screen sprite draw | `0x11D000(entry)`: entry `+0` definition, `+8` sprite. Classifies the sprite, then `SpriteScope` | see S3-S7 and the anchors |
| S3 | solid fill → viewport | in S2: definition's UVs (`+0x2C,+0x30,+0x44,+0x48`) = atlas white tile (0.83203125, 0.55078125, 0.85546875, 0.57421875) | a 4-vertex axis-aligned quad of one colour, black or solid-fill, covering the whole 640x480 canvas (`x0 <= -320.5`, `x1 >= 319.5`, ...) is un-squeezed: `x' = (x + .5)/sx - .5` (covers the output). Coloured fills only when solid-fill (Game Over's red veil) |
| S4 | cinematic bars | in S2: sprite == `*(0x6CE8A0)` or `*(0x6CE8A4)` (the two letterbox mask sprites) | stretched to the output's full width (keep slide/fade), y un-squeezed; option `cinematic_bars` off = not drawn |
| S5 | artwork fit | in S2: sprite == `*(0x5984B0)` while the Kontent artwork viewer is open (`*(0x59847C)` scene, `scene+0x2E4 == 16`, `*(0x5985E4) < 2`) | fit the image's authored rect (`definition+4` size times `sprite+0xB0/0xB4` scale) into `(640/sx) x (480/sy - 64)` (64-px footer), centred; its title (`0x152CE0` from `0x4C8BE`) and footer (`0x152AE0` from `0x4C822/57/942/973`) are moved/scaled into the same space and drawn unclipped |
| S6 | tutorial message | `0x16866` (GUI image factory) on manager `0x4E6E20` with kind 0xE: image 0xA9 = band (Panel), 0x9D/0x9E = portrait; `0x165C3` (clear images) and `0x152A9` (pause destroys) reset; text via `0x123BA` when `*(0x4E6E20+0x6D4)` is 6, 8 or 9; the confirm glyph via `0x152AE0` from `0x86714` | band: left edge to the output's left, the rest moved right by `320(1/sx-1)`; portrait: moved right by the same minus `inset` (`inset = max(0, x + w/2 - 639.5)`, the portrait's overhang past 640); all moved down by `240(1/sy-1)`. Text of the message: BottomLeft; its confirm glyph: TutorialPrompt |
| A1 | TopLeft / TopRight | HUD sprite callbacks `0x12EF5, 0x14A2A, 0x12C89, 0x1534E` (solo health orb, bar, portrait pieces); text in `0x14A2A` (Health: left or right by `x < 320`), combos `0x133A0`, `0x149FD`, `0x16267` (solo), danger warning `0x124C3(player)` (player 1 TopLeft, 2 TopRight) | `dx = -/+320(1/sx-1)`, `dy = -240(1/sy-1)` |
| A2 | BottomLeft / BottomRight | tutorial text (`0x123BA`); BottomRight defined, unused in hooks | `dx = -/+320(1/sx-1)`, `dy = +240(1/sy-1)` |
| A3 | TutorialPrompt | the confirm glyph (S6) | BottomRight minus the portrait inset |
| A4 | EnemyLeft / EnemyRight | enemy health bars: sprite callbacks `0x15321` (left), `0x13DB4` (right); Test Your Might pieces `0x11244, 0x12E6E, 0x166BD, 0x12FA4, 0x12789` (left), `0x158A8, 0x11D93, 0x15CE5` (right); text scopes in `0x15321` / `0x13DB4`; TYM timer text (`0x152CE0` from `0x8A810`) by its x < 320 | horizontal only: `dx = -/+320(1/sx-1)`, `dy = 0` |
| A5 | TopSplit | Ko-op only (`*(0x5ACEBC)+0x88 == 1`; 0 solo, 2 Versus): callbacks `0x12FFE, 0x15AFB, 0x11AB4, 0x13ED6, 0x127E3` | per vertex: `dx = x<0 ? -s : +s` with `s = 320(1/sx-1)`; `dy = -240(1/sy-1)` (each player's half goes to its corner) |
| A6 | TopStretch | Ko-op shared bar, callback `0x12E14` (bar x 107.5..533.5, half width 213) | per vertex `dx = s * clamp(x/213, -1, 1)`; `dy` as TopSplit (bar widens between the corners) |
| A7 | KoopComboRight | Ko-op combos (`0x133A0`, `0x149FD`, `0x16267`, P2's `0x11DD4`): text at x>320 | TopRight minus 78 (mirrors P1's inset); x == 320 left alone |
| A8 | Versus | mode 2 | nothing anchored (native HUD composition) |
| T1 | font anchors | queue `0x1EE580` (add command; tags slot with the current text layout), copy `0x1EEC70` (index → command), render `0x1EF210` (draw one command) | the tagged command is drawn with `FontScope(anchor)` and outside the canvas clip; the glyph quads get the anchor offset after the font's own x clamp |
| T2 | centred text exceptions | `0x152CE0` (centred string draw): combo's experience reward at (320,240) from `0x7C480` kept in place | — |
| F1 | Flash polygons squeezed | `0x13FFB0` (Object2DDraw: queues triangles into `0x63F5E4`, 0x6C-byte records, count `0x63F5E0`, max 512; vertex xy at `+0x10 + 16 v`, UV `+0x40..`, colours `+0x58`); drawn later by `0x13FD70` (flush) / `0x13F980` (one record) | every queued vertex `x' = (x+.5-320)sx+319.5` (canvas); polygons are marked so the deferred draw gets the canvas clip |
| F2 | backdrop clips cover | `0x1B2C40` (draw one animation scene / clip instance, `ecx` = scene): a fixed list of 11 background scenes (`0x593A40, 0x58E838, 0x5912E0, 0x58F558, 0x593068, 0x5929D8, 0x591970, 0x58E4F0, 0x591628, 0x58F210, 0x5936F8`) and transition scenery (texture keys) | **cover** instead of fit: scale `(1/sy, 1/sx)` about the centre, i.e. at 16:9 `x` unchanged (full output width) and `y' = (y+.5-240)(4/3)+239.5`: a background keeps its proportions and fills the output, cropped top and bottom |
| F3 | gallery / level-select wall | `0x13FFB0` for the gallery (`0x58F210`, key `0x3BF25039`) and Level Select (`0x5936F8`, control `0x598C90`) | the fitted wall plus mirrored copies of its outer 64-px border, tiled out to the viewport edges |
| F4 | modal veil | after `0x1B2C40` of a non-backdrop scene | black uniform-alpha triangles that reach the fitted box's edges are pushed to the viewport edges (-0.5 / 639.5) |
| R1 | rectangles | `0x12FDE0` (draw a queued rectangle, `ecx+4..+0x10` = x0, x1, y0, y1) | a full-viewport rectangle (0,640,0,480) stays; any other is squeezed about (320,240) and clipped to the canvas, then restored |
| M1 | movie rect | `0x141BF0(quad, w, h)` (movie system's textured screen quad, 4 XYZRHW/UV vertices of 24 bytes); canvas size at `0x50FB04/08` | `w' = W min(1, (mw/mh)/r)`, `h' = H min(1, r/(mw/mh))`, centred: the movie keeps its own aspect (pillarbox / letterbox), not the 4:3 box |
| X1 | menu cosmetics | `0x1B2C40` and others: Survival sparkle, roster halves meeting at 320, locked portraits, selector y | OpenShao's own menu rework, not aspect logic |

## 2. The PS2 counterparts

Bounds are `start .. end` (end = the next function in `..\mksm-decomp\inventory\classified.tsv`), first word read from
the ELF. The two ports share the engine's data layouts, which makes most matches structural, not guesses:

- **Sprite object** (pool `0x642AE8`, alloc `0x30F948`, setup `0x30FDD0`): PS2 `+0x78` flags (same alignment bits as
  the Xbox's: 0x8 `y -= h`, 0x20 `y -= h/2`), `+0xB0/+0xB4` scale, `+0xC0/+0xC4` x, y in 640 frame pixels, and the
  **per-sprite callback at `+0x204`** (Xbox `+0x1FC`: the PS2 object is 8 bytes longer before it; Xbox `+0x1D8`
  definition = PS2 `+0x1E0`). Called each frame by the sprite update `0x30FD10` (`if (cb) cb(sprite)`). High.
- **GUI image cache** of a GameDisplay manager: `mgr+0x74 .. +0x674`, 128 records `{used, image id, sprite}` of 12
  bytes (OpenShao's `tutorial_images[128]` mirrors the same table). High.
- **Clip player** (Xbox "animation scene"): `+0x2A0` current clip, `+0x2A4` shapes, `+0x2E8` library (`+8` count,
  `+0xC` 16-byte entries `{data, size, texture slot, CRC}`): identical to the Xbox's `scene+0x2E8` library whose
  entry `+0xC` OpenShao reads as the "texture key". Whether the Xbox keys equal the PS2 CRCs is not checked. High
  (layout), open (key values).
- **Game mode**: PS2 `0x1666F8()` (0 solo, 1 Ko-op, 2 Versus; used that way by the HUD builder `0x1850B8`) = Xbox
  `*(*(0x5ACEBC)+0x88)`. High.

### 2.1 Table

| # | PS2 counterpart (bounds, first word) | confidence | what the port does today |
|---|---|---|---|
| C1 | projection scale `0x4F4E08` = (4/3)/r, read where the projection is set (`0x236B08 .. 0x236E30`, `27BDFF50`, at 0x236D70, calling `0x22C258` with 640/scale; `0x24A0C8 .. 0x24A990`, `27BDFEE0`, at 0x24A178); getter/setter `0x2268A0`/`0x2268B0` (`3C02004F`); 16:9 tuning test `0x36FB20 .. 0x36FBA8` (`27BDFFE0`). No per-camera aspect field on PS2 (no 640/480 or 4/3 constant stored in a camera; the only 4/3 literal is in the movie draw) | high | **done**: `aspectLoop` keeps `0x4F4E08` in step with the shown aspect, `widescreenTest` replaces 0x36FB20. Same Hor+ result as OpenShao (vertical FOV kept). Tall windows: PS2 only scales x (OpenShao also handles portrait) |
| C2 | none: PS2 sprites are converted to GS pixels by `0x265F50` itself (no screen-space matrix) | high | the squeeze is applied after `0x265F50` on the packet's XYZ2 (`g_spriteHook`) |
| S1 | sprite passes `0x266B10 .. 0x266FD0` (`27BDFF90`, list) and `0x266FD0 .. 0x267358` (`27BDFF60`, layer) | high | hooked (`g_spriteListHook`, `g_spriteLayerHook`) for grouping; **no scissor narrowing** (see S8) |
| S2 | sprite draw `0x265F50 .. 0x266B10` (`27BDFF20`), sprite in `$a1` | high | hooked; anchor by bounding-box heuristics (`wideAnchor`, list groups, `g_panelObjects`) or plain centre squeeze in "box" mode |
| S3 | full-screen fills: the fade/wipe sprites `*(0x51354C)` (callback `0x2F77C8 .. 0x2F7950`, `27BDFFB0`; created by `0x2F7950`, `0x2F7A50`, `0x2F7F10`; centred at (320, 256), flags 0x830, black) and `*(0x513550)` (callback `0x2F7E28 .. 0x2F7F10`, `27BDFFD0`; `0x2F8028`); rect fills `0x24BC60 .. 0x24BF60` (`44842000`), boot/system dim `0x2FA260 .. 0x2FA428` (`27BDFFA0`, the `(0,0,W,480)` black 0x45 veil) | medium (fade role from the callback and fields, not run) | anchor mode keeps boxes >= 95 % wide and untextured; **box mode (the default) squeezes the fades too**, so a fade to black leaves the side bars showing the 3D |
| S4 | cinematic letterbox bars: **not found** statically (no pair of global sprites as on the Xbox; no caller of the rect/sprite helpers in the camera module) | open | nothing; the cutscenes' bars, if drawn as 2D, are squeezed like the rest. A GS dump of a cutscene (`MKSM_GS_DUMP`) shows how they are drawn |
| S5 | Kontent artwork viewer: `fe_Gallery.cpp` (0x131E78 .. 0x137B48); picture sprite loaded by `0x132208 .. 0x132448` (`27BDFF50`; texture from a file, flag 0x800) | medium | squeezed with everything (right for a 4:3 picture); OpenShao's fit also enlarges the picture to the free height (64-px footer) |
| S6 | message manager `0x5D0E20` (Xbox `0x4E6E20`): draw `0x17F3B8 .. 0x17F5C8` (`27BDFF90`), frame `0x17F5C8 .. 0x17FA10` (`27BDFF20`: kinds 6, 8, 9 call `0x196AA0(mgr, 0x86, 0, 640, y0, y1, ..)`), text `0x17EB60 .. 0x17F078` (`27BDFF30`; the "=" confirm glyph is text id 0x187 with the font at `mgr+0x6A8`). The band and portrait are built in **`0x196AA0 .. 0x1973D8`** (`27BDFF30`) with the **same image ids as the Xbox**: 0xA9 band (set 0xE), 0x9D and 0x9E portrait layers, the portrait placed at `x1 - w/2 + 30`, i.e. past 640 as OpenShao notes; size of 0x9D via `0x19A6C0`. Cache clear `0x19A538 .. 0x19A6C0` (`27BDFFB0`) = Xbox `0x165C3`; slot clear `0x1802F0` (`27BDFFA0`) ~ Xbox `0x152A9` (medium). Bar mode flag `0x5D14E8`, kind `0x5D150C` | high (ids, layout), medium (clear/pause) | squeezed (box) or anchored by its box (anchor); band does not reach the screen edges, portrait overhang visible in the side bar |
| A1-A8 | **HUD layout tables** (0x38-byte entries `{image, set?, x, y, scale, .., rgba, .., z, callback +0x30}`, ended by a zero callback) turned into sprites by **`0x185608 .. 0x1858F8`** (`27BDFF40`; stores the entry's callback in `sprite+0x204`), chosen per mode by **`0x1850B8 .. 0x185608`** (`27BDFFA0`). See 2.2 | high (mechanism), medium-low (each piece's role) | anchored by box heuristics (anchor mode, "still in work"), centre squeeze (box mode) |
| T1 | font queue `0x37F930 .. 0x37FBB0` (`3C02004F`) -> `0x37E878 .. 0x37EA18` (`27BDFFB0`; entries 0x60 bytes at `inst+0x10`, count `inst+0`, max 0x7F) = Xbox `0x1EE580`; copy `0x37FCF8 .. 0x37FD40` (`24020060`, `$a2` = index) = Xbox `0x1EEC70`; draw `0x37EA18 .. 0x37EC80` (`27BDFED0`, sets SCISSOR from the entry) -> `0x37FC80` (`27BDFFD0`) -> `0x37EC80 .. 0x37EF68` (`27BDFF80`) -> glyph packer `0x37E4B8 .. 0x37E878` (`27BDFED0`) = Xbox `0x1EF210` | high | `g_glyphHook` on `0x37E4B8`: anchor per string by its box (no producer tag) |
| T2 | centred text `0x2F5778 .. 0x2F5B68` (`27BDFF20`, drawtext.cpp) = Xbox `0x152CE0`; left text `0x2F6638 .. 0x2F6840` (`27BDFF90`) ~ Xbox `0x152AE0` (medium); width `0x2F5F90` | high / medium | not hooked for aspect |
| F1 | clip shapes drawn at once (no queue): `0x22F510 .. 0x22FF50` (`27BDFF00`), matrix `0x230D90 .. 0x230E60` (`27BDFFB0`, 6 floats at `0x4F45D0`), element `0x373BA8 .. 0x373DD0` (`27BDFF50`) = Xbox `0x13FFB0` + `0x13FD70` + `0x13F980` | high | `g_shapeDrawHook` squeezes each shape (per element anchors in anchor mode) |
| F2 | clip draw `0x373DD0 .. 0x374190` (`27BDFF70`) = Xbox `0x1B2C40`. Its callers sort the backdrop question: **`0x1299E0 .. 0x12A338`** (`3C020053`; the front end's background layers, clips loaded by `0x1287D0 .. 0x128EA0`: "castle", "option bg", "kontent bg", "main bg") = Xbox's 11-scene backdrop list; `0x377EB8 .. 0x377F80` (`27BDFFC0`, screens: titles, selectors = the fitted canvas); `0x378440`, `0x3785D8` (dialog and loading animations) | high (callers), medium (that 0x1299E0 draws only backdrops) | backgrounds squeezed (box) or kept whole by "clip spans the screen" (anchor) |
| F3 | gallery wall / Level Select: Kontent and arena-select clips (`fe_Gallery.cpp`, `fe_MainOptionKotentMenu.cpp`); the wall bitmap must be found by CRC (`MKSM_TRACE_LABELS` logs clip, bitmap, CRC) | low | squeezed |
| F4 | modal veils: the dialog clip 0x5D's dim layer (screen `0x5CA3C8`, drawn through `0x377EB8`), the boot box's dim rect (`0x2FA260`) | medium | anchor mode: the dialog logic in `wideElementAnchor` stretches edge pieces to the box; box mode: squeezed |
| R1 | `0x24BC60` (panel borders, bars: callers 0x192040, 0x196AA0, 0x1973D8, 0x197868, 0x199ED8) and `0x2FA260` = Xbox `0x12FDE0` | high | `g_rectHook`, `g_boxRectHook` |
| M1 | movie frame: **`0x272740 .. 0x272A68`** (`3C030050`) from `0x272E60 .. 0x272FC8` (`27BDFF80`; Sofdec, `movie.cpp` loop `0x270038`): one textured GS SPRITE centred at 2048, width `min(W, srcW)`, height scaled from 448 (x 4/3 when `*(0x4FC088)`), built with `sceGifPkAddGsAD` (`0x384FE0`) and sent at the end | medium-high | **not hooked: movies are stretched** to the wide picture |
| S8 | canvas scissor: font SCISSOR from each entry's clip box in `0x37EA18`; clip player SCISSOR by `0x230510 .. 0x230718` (`27BDFFA0`, also used by `0x2FA260`'s caller with `(0, 0, 640, 224/256)`) | medium | none: pieces placed outside 0..640 (HUD slide-ins from x -600/+600, the message portrait past 640) show in the side bars |

### 2.2 The HUD tables (A1-A8 on the PS2)

The PS2 HUD is data: `0x1850B8` builds, by game mode, a set of layout tables with `0x185608`; each sprite keeps its
entry's callback in `+0x204`, so **a sprite is identified exactly as OpenShao identifies the Xbox's** (by callback)
when the sprite hook sees it (`g_spriteObj + 0x204`). Authored positions (640x480 frame pixels):

| table | mode | callbacks (x, y) | side, likely role (confidence) | OpenShao anchor to use |
|---|---|---|---|---|
| `0x4BE088` | solo | `0x18E508` (set 6, img 1); `0x18EBE0 .. 0x18ECB8` frame pieces (84, 8..45); `0x1882B8 .. 0x188830` bar fills img 0xC-0xF (84, 23; also draws text); `0x18F3A8` img 0x10/0x11 (84, 41); `0x18ABD8 .. 0x18AE00` (320, 110; text id 0x18A) | top-left player health/orb/name (medium); the (320,110) pair centred (low: a boss or target bar) | TopLeft (A1); the (320,110) pair: none |
| `0x4BE600` | Ko-op | `0x186D50 .. 0x186F90` (pieces placed at x 95, 244, 395, 545 by the code); `0x188830` img 0xC-0xE (84, 23); `0x18F410`, `0x18F4D0` (84, 41); `0x18ABD8` | the shared top bar spanning 95..545 (medium, cf. Xbox 107.5..533.5) and each player's pieces | TopStretch for `0x186D50` (half width ~225, to measure), TopSplit for the others (A5, A6) |
| `0x4BF240` | Versus | `0x1872D0 .. 0x187860` (P1: 84, and 68..232 y 33/45) and `0x187860 .. 0x187E80` (P2: mirrored 373..529) | the two fighters' bars (medium) | none (OpenShao keeps Versus native, A8); with the port's rule: left/right |
| `0x4BDE20`, `0x4BEDA8`, `0x4BFDA0` | solo / Ko-op / Versus | `0x17C8C8`, `0x17C930`, `0x17C998`, `0x17CA00`, `0x17CA68` (images 0x15-0x1F at offsets 0, +/-15..32 from a point set by the code, via `0x179FF8`) | pieces placed at a point computed each frame, possibly over a character (low) | if projected from 3D: **no** 2D squeeze (would be squeezed twice); check with a trace |
| `0x4C02A8` / `0x4C03F8` | (built elsewhere) | `0x179630 .. 0x179878` (26, 26), `0x179878 .. 0x179AC0` (486, 26), image 0x2E in 5 scaled layers | a left and a right top bar (low: enemy bars, Xbox EnemyLeft/Right `0x15321`/`0x13DB4`) | EnemyLeft / EnemyRight (dx only) |
| `0x4C0CF0` | all | `0x18C430 .. 0x18C788` (486, 26) img 0x68, 5 pieces | top-right (low) | TopRight |
| `0x4C00E8` | all | `0x189A80 .. 0x18A010` (320, 420), `0x18A010 .. 0x18A5C0` (28, 420), `0x18A5C0 .. 0x18ABD8` (600, 420) | bottom bar centre / left / right (low; reads the player's `+0x398/+0x3A0`) | centre: none; left/right: BottomLeft / BottomRight |
| `0x4C0548` | all | `0x181F58`, `0x1814C0`, `0x182020`, `0x182048`, `0x181630` (54, 384) | bottom-left (low) | BottomLeft |
| `0x4C0698` | all | `0x178FE8 .. 0x179630` (320, 150); `0x17C218`, `0x17C2F8` rows (195..395, y 300/350) | centred banners and button rows (TYM / sequences, low) | none (box) |
| `0x4C0C10` / `0x4C0C80` | built by `0x169EB0 .. 0x169FC8` (`27BDFFC0`, script command) | `0x177780`, `0x177A58` (320, 240, scale 1.5, img 0x4D; tied to the P1 / P2 combo descriptors) | centred per-player effect (low) | none |
| `0x4BDD08` | solo, Ko-op | `0x185F80 .. 0x1862E0` (570, 240, reads the pads) | right-middle (low: a join/prompt icon) | dx only, right |
| `0x4BE440`, `0x4BE590`, `0x4BEA98`, `0x4BED00` | solo, Ko-op | `0x18F558`, `0x18F590`, `0x18F5C8`, `0x18F668` (45, 240) / `0x18F708`, `0x18F7A8` (580, 240) | left / right middle (low) | dx only, by side |
| minimap | solo, Ko-op | `0x1858F8 .. 0x185CA0` (`27BDFF60`; (45, 240) solo, (580, 240) Ko-op; MiniMapDisplay.cpp callbacks `0x1819E0`, `0x180B38`, `0x180F50`) | the minimap | dx only, by side |

HUD **text** is drawn by the OSD frame `0x18E3B8 .. 0x18E508` (`27BDFF90`): for each player group of `0x4C10C0`
(`{1, 75, 135, player 1, 0x4C0E40}`, `{1, 565, 135, player 2, 0x4C0F80}`) it calls each widget `cb(player, desc, x, y)`:
`0x170AA8 .. 0x172038` (P1) / `0x172038 .. 0x173700` (P2) (experience text, "%s %d"), `0x173700 .. 0x173D68`
and `0x173D68 .. 0x174308` (combos: "%d X ", "%d"); widget descriptors slide in from `+0x10` = -600/-300 (P1) or
+600/+300 (P2). Then `0x184C58` and the message draw thunk `0x17FD18`. So OpenShao's text scopes map to: Health and
Combo = a hook on these four callbacks with the side from the group (`$a2` x < 320, or the descriptor address range
0x4C0E40.. vs 0x4C0F80..) (high for the mechanism; which text is which: medium). Danger warning (Xbox `0x124C3`) and
the TYM timer: not found (low; candidates `0x174ED0`, `0x174FA0`, centred text of the HUD module).

## 3. Plan for the port

### 3.1 The model to adopt

OpenShao's model is the port's "box" mode (`MKSM_WIDE_2D=center`, the default) **plus a short list of exceptions
chosen by identity** (which function, which sprite callback, which clip), where the port's "anchor" mode chooses by
geometry (box widths, thresholds, time windows). Adopting it means: keep `wideAnchor`'s centre squeeze as the base for
every 2D hook, and replace the geometric heuristics with identity tags set in scopes (a host-side "current anchor"
set by a `GuestHook` before/after a producer, read by the drawing hooks), as OpenShao's `SpriteScope`, `TextScope`,
`FontScope` and `CanvasScope` do. In frame pixels of the PS2 port (W = 640, k = (4/3)/r, the picture already
stretched to the output), OpenShao's rules become:

| rule | x' in the port's frame pixels |
|---|---|
| box (default) | `x' = 320 + k (x - 320)` (what `wideAnchor` returns in centre mode) |
| left / right edge (TopLeft, BottomLeft, EnemyLeft; the Right ones) | `x' = k x` / `x' = k x + 640 (1 - k)` (= `wideAnchor`'s edge anchors) |
| cover the output (fills, veils, cinematic bars) | `x' = x` (no squeeze; for a box that spans the 4:3 frame) |
| backdrop "cover" | `x' = x`, and `y' = 240 + (y - 240) / k` (crop top and bottom, keep proportions); the port today keeps x and stretches instead (anchor mode) |
| TopStretch (Ko-op bar) | `x' = 320 + k (x - 320) + 320 (1 - k) clamp((x - 320) / h, -1, 1)`, h = the bar's half width (Xbox 213; PS2 ~225, measure) |
| TopSplit | per vertex: the left or right edge rule by `x < 320` |
| KoopComboRight | right edge rule, then `- 78 k` (OpenShao's inset, scaled; check on PS2) |
| tutorial band (0xA9) | left vertices `x' = 0`, the others `x' = k x + 640 (1 - k)` |
| tutorial portrait (0x9D, 0x9E) and its "=" glyph | right edge rule minus `inset`, `inset = max(0, right - 639.5)` measured on the authored portrait (30 px on PS2) |
| movie | `x' = 320 + k (x - 320)` with the movie's display aspect taken as 4:3 (PS2 frame sizes are not square-pixel; OpenShao uses the frame's own w/h) |
| scissor | 2D draws in box mode clip to `[320 (1 - k), 640 - 320 (1 - k)]`; existing scissors mapped with the box rule |

Only x changes: the port widens; it does not support tall pictures (OpenShao's y terms are 0 for r >= 4/3).

### 3.2 Order (most visible first)

1. **Full-screen fills and veils cover the picture** (S3, F4). Today, in box mode, every fade to black, the boot
   dim and the dialog dim stop at the 4:3 box, so the 3D shows in the side bars during fades and dialogs. In the
   sprite hook, leave untransformed a sprite whose callback is `0x2F77C8` / `0x2F7E28` (or whose object is
   `*(0x51354C)` / `*(0x513550)`); in `g_boxRectHook` and `g_rectHook` leave a rectangle that spans the 640 frame;
   in the shape hook push the dim layer's outer vertices to 0 / 640 (OpenShao's ExpandModalShade: only vertices on
   the box's edge move, the opening stays with the dialog). Medium effort, high gain. Confidence of the hook points:
   medium (fade sprites), high (rects).
2. **Movies at 4:3** (M1): a scope around `0x272740` and, inside it, the XYZ2 writes through `sceGifPkAddGsAD`
   (`0x384FE0`, register 5) mapped `X' = 32768 + (X - 32768) k`; or rewrite the two XYZ2 qwords of the packet before
   the send at the end of `0x272740`. Small effort, very visible (every FMV is stretched today). Medium-high.
3. **HUD by identity** (A1-A8): in the sprite hook read `readU32(obj + 0x204)` and look the callback up in a table
   built from section 2.2 (callback -> anchor). Before that, one diagnostic run (`MKSM_TRACE_WIDE=1`: log each new
   callback with its box and list once) in solo, Ko-op and Versus to settle the roles marked low. This replaces the
   list/band/two-sided heuristics of the anchor mode with fixed rules, and the Ko-op shared bar (`0x186D50`) gets
   TopStretch.
4. **HUD text by producer**: `GuestHook`s on `0x170AA8`, `0x172038`, `0x173700`, `0x173D68` (and later the
   solo/Ko-op bar callbacks that draw text, `0x1882B8`, `0x18ABD8`) set a host "text anchor" (side from the group:
   `$a2` < 320 left); `0x37E878` (queue) tags the entry index `inst+0` with it; the glyph hook gets the index from
   `0x37FCF8`'s `$a2` (copy) and applies that anchor instead of the box heuristic. This is OpenShao's T1 chain
   (`0x1EE580` / `0x1EEC70` / `0x1EF210`) one to one. Strings without a tag keep the box rule. Medium effort.
5. **Message band and portrait** (S6): a `GuestHook` on `0x196AA0` while the manager is in bar mode
   (`[0x5D14E8] == 1`) marks the sprites it creates or reuses (image ids 0xA9 / 0x9D / 0x9E, the cache at
   `mgr+0x74`); the sprite hook applies the band / portrait rules; `0x17EB60` sets the text anchor (body BottomLeft,
   the "=" glyph TutorialPrompt). Clear the marks in `0x19A538`. Medium.
6. **Canvas scissor** (S8): clip 2D in box mode to the 4:3 box (font entries' clip box in the `0x37FCF8` copy;
   `0x230510`'s rectangle for the clips), so HUD slide-ins and the portrait overhang stop showing in the side bars;
   entries anchored at the edges are exempt (OpenShao's `viewport_text_depth`). Medium.
7. **Front-end backdrops cover** (F2): a scope around the background-layer draw `0x1299E0` (its `0x373DD0` calls);
   the shape hook applies "cover" (x kept, y stretched by 1/k about 240) instead of the box. Then the transition
   bitmaps: log their CRCs with `MKSM_TRACE_LABELS` and compare with OpenShao's keys (`0x6280E35F`, `0xAB8EFAE9`,
   ...) before copying any list. Low-medium.
8. Last, after a trace: gallery / Level Select walls mirrored to the edges (F3: PS2 draws shapes at once, so the
   extra tiles are extra calls of the shape draw with shifted matrices, not queue edits), artwork fit (S5), the
   cinematic bars option (S4, first find how the PS2 draws them).

### 3.3 What does not carry over

- **C2** (scaling the sprite pass's matrix): the PS2 has no such matrix; the port's after-hook on `0x265F50` is the
  equivalent.
- **Deferred polygon queue and replays** (`0x63F5E4` records, `flash_polygons`, `frames::Replay`): the Xbox queues
  Flash triangles and redraws them for its own frame pacing; the PS2 emits each shape into the GIF packet at once
  (`0x22F510`), so OpenShao's queue edits (gallery tiles, roster halves, arrow resizing) become per-call changes
  in the shape hook.
- **`WithCanvasClip`** lives in OpenShao's D3D backend; on the PS2 the same effect needs the game's own SCISSOR
  writes changed (step 6), or a scissor in the GS backend while a 2D scope is open.
- **Tall outputs** (portrait windows, y squeeze): the port's picture is letterboxed instead; not needed.
- **Movie rect from frame size**: PS2 Sofdec frames are not square-pixel; use 4:3.
- **Menu cosmetics** in the same file (Survival sparkle, roster halves, selector rows, locked portraits, photo
  mode, the save-list text): OpenShao's own menu work, not aspect logic; the PS2 menus differ.
- **Xbox-only addresses** (thunks such as `0x15321`, globals `0x5984B0`, `0x6CE8A0`, scene objects `0x593A40`...):
  only their roles carry over; every PS2 address above was found in the PS2 code, not translated.

### 3.4 Confidence summary

High: C1 (done), the sprite/font/clip/rect hook points (already used by the port), the sprite callback field
`+0x204`, the HUD builder `0x1850B8` / `0x185608`, the message band/portrait builder `0x196AA0` with the Xbox's image
ids, game mode `0x1666F8`, the OSD text groups `0x4C10C0`. Medium: the fade sprites, the movie draw `0x272740`, the
backdrop caller `0x1299E0`, the font producer chain for tags. Low: the role of each HUD table except the solo
top-left group and the Ko-op shared bar, the cinematic bars, the gallery wall keys. One run per mode with a
callback trace settles the low items.
