# Prompt icons: where they are drawn from and how to replace them (2026-12-13)

Goal (the user's request): the button icons in the game's text and HUD in a modern style, from Julio Cacko's
"Input Prompts" (CC0 1.0, juliocacko.itch.io/free-input-prompts): PlayStation "Default" with coloured buttons
(`P5Gamepad/Default/T_P5_*_Color.png`, `T_P5_L1/L2/R1/R2`, `T_P5_L`/`T_P5_R` sticks), Xbox "Default" with coloured
buttons (`XGamepad/Default/T_X_{A,B,X,Y}_Color.png`, `T_X_LB/LT/RB/RT`, `T_X_L`/`T_X_R`), keyboard "Dark" keycaps
(`Keyboard_Mouse/Dark/T_<Key>_Key_Dark.png`). All 128x128 RGBA. The user put the pack in `Packs/Icons` (git-ignored);
being CC0, the icons used can be committed (planned: `assets/prompts/`, copied by the release into the game folder).
Classic mode keeps the PS2 glyphs.

## Where the icons are

- **Normal font** (struct 0x6DD130, character map 0x52D810) and **large font** (0x6CC350, map 0x52D910): each prompt
  character of `patches/0100`'s set is a glyph of the font page. Glyph rectangles at font + 0x6EFC + glyph * 16 (four
  floats u0, v0, u1, v1, normalized). `MKSM_TRACE_FONT=1` prints them once (`[mksm-font]`). Two decimals, from the
  2026-12-13 run:

  | char | button | normal: glyph, rect | large: glyph, rect |
  |---|---|---|---|
  | `=` | Cross | 88: 0.75,0.88-0.84,0.98 | 141: 0.74,0.91-0.82,0.98 |
  | `~` | Triangle | 87: 0.66,0.88-0.75,0.98 | 140: 0.66,0.91-0.73,0.98 |
  | `*` | Square | 86: 0.56,0.88-0.66,0.98 | 139: 0.57,0.91-0.65,0.98 |
  | `\|` | Circle | 89: 0.84,0.88-0.94,0.98 | 142: 0.82,0.91-0.89,0.98 |
  | `@` | L1 | 78: 0.75,0.77-0.84,0.88 | 128: 0.66,0.82-0.74,0.90 |
  | `#` | L2 | 79: 0.84,0.77-0.95,0.88 | 129: 0.74,0.82-0.82,0.90 |
  | `$` | R1 | 80: 0.00,0.88-0.09,0.98 | 130: 0.82,0.82-0.90,0.90 |
  | `^` | R2 | 81: 0.09,0.88-0.20,0.98 | 131: 0.90,0.82-0.98,0.90 |
  | `` ` `` | right stick | none | 133: 0.08,0.91-0.16,0.98 |
  | `]` | left stick | none | 132: 0.00,0.91-0.08,0.98 |

  The arrows `{ } < >` stay. The cells are read from guest memory at run time rather than from this table (exact).
- **HD pages** (the HD texture pack for testing purposes, `Packs/replacements`): the large font page is
  `b643c293854b83a2-942c949cc21bab48-00002213.png` (1024x1024, icons coloured in the page); the HUD atlas with the
  PlayStation buttons, an L1 cap and "FINISH HIM" is `35e49bbfbce8a47b-605e6cb56f0cfc97-00002213.png` (its button
  cells still to be measured: Triangle, Square, Cross, Circle around x 230-480, y 460-700 of 1024; L1 near the
  bottom, x 620-820, y 920-1010). The **normal font page is not in the pack** (the 2026-12-13 trace run drew its
  original 256x256 page; its name, `texhash-cluthash`, is still to be found: a `PS2X_HD_TRACE=1` run in a menu with
  normal-font prompts, the miss line whose tex0 is the font's).
- The pack stores the PS2's alpha as is (128 opaque): an icon's alpha goes in as a * 128 / 255.
- Text is drawn modulated by its colour; the game's own icons are coloured in the page and take the same tint.

## Design (not built yet; next session)

A runtime patch (in the reserved range 0101-0109), **texture overlays**: pictures painted over cells of a game
texture, wherever the texture is drawn from (an HD pack picture or the game's own).

- `include/runtime/gs/gs_texture_overlay.h`: `Cell {u0, v0, u1, v1, width, height, rgba}`, `Set {cells}`; a registry
  keyed by texture and palette hash (`set`, `find`, a generation counter bumped on every change); `compose(pixels, w,
  h, set)`: clears each cell and draws its icon fitted and centred, bilinear, alpha scaled to 128. Header only and
  testable in `ps2xTest`.
- paraLLEl-GS's `TextureReplacer` (gs_parallel_backend.cpp): enabled without a pack too when overlays are wanted
  (`PS2X_TEXTURE_OVERLAYS=1`, set by the override module before the backend starts; the empty index, no scenes, no
  cache). When a texture is named (`keyOf`) and an overlay is registered for it: the job takes the overlay and either
  the pack's PNG (never the BC7 cache) or, with no pack picture, the base decoded from the CPU copy of GS memory
  (`GSTextureHash::readTexel` plus the palette), scaled 4x; the worker composes before the upload. On a generation
  change every overlaid picture is queued again (style switch, menu state on the keyboard); with its overlay removed
  and no pack picture it goes back to the original.
- Known limit of the first version: with "Textures: Classic" (replacements off) the overlays are off too.
- The native renderer (stage A) uses the same header for its own texture path.
- Override module: per style, the cells from the font structs, icons loaded with `ps2xDecodePngRgba8`; keyboard:
  each button cell gets the keycap of its bound key (the menu bindings while a menu is open), keys without a keycap
  and the sticks stay as text (`patches/0100`'s rewrite, e.g. "WASD"); Xbox and PlayStation need no text rewrite
  once the cells hold the icons. Credit Julio Cacko in the README.
