# A native renderer: design (2026-12-13)

The owner's decision (2026-12-13): replace paraLLEl-GS with a native renderer, so the game is drawn at the window's
resolution (1x) or at twice it (2x, down-sampled), not at the PS2's 640x448. `docs/NATIVE_PORT.md` places the native
renderer in phase 3 ("fed the game's models, textures and matrices"); this note sets the first stage and the order.

## Two levels, built in this order

1. **The GS on the GPU (stage A, now).** A new backend of the runtime, beside `cpu` and paraLLEl-GS, takes the
   decoded primitive batches the runtime already makes from the GIF stream (the translated VU1 programs and the EE
   produce them) and draws them with the host GPU at any scale, as PCSX2's hardware renderer does. It covers
   everything the game draws at once (3D, 2D, the post effects, the movies), needs no knowledge of the game's
   models, and is a change PS2Recomp can take upstream. paraLLEl-GS stays as the fallback (`PS2X_GS_BACKEND`).
2. **Model level (stage B, later).** Where the game's own structures are mapped
   (`docs/research/2026-12-12-native-renderer-map.md`): textures by asset id, the world and characters drawn from the
   game's models and matrices, interpolated between logic ticks for frame rates above 60, the 2D placed by the
   renderer for the wide layouts. Stage B replaces stage A's input piece by piece; the GPU side (targets, shaders,
   presentation) is shared.

## What the game asks of the GS (census of 2026-12-13)

`MKSM_GS_DUMP` of four frames in Wu Shi Map 06 (ticks 2700-2704) and four of the main menu (1600-1603), counted
with `tools/gs_dump.py --batches` (primitives per feature, all frames):

| Feature | Used |
|---|---|
| Primitives | triangle strips (92 k in the level), sprites (11 k), triangles (menu), fans |
| Texture formats | T8 (73 k), T4 (20 k) with CT32 palettes; CT32 (5.4 k) and Z24 (200): render targets read back |
| Texture function | modulate (tfx0), highlight 2 (tfx3, 23 k), decal (tfx1, the post effects) |
| Blending | `(Cs-Cd)*As+Cd`, `(Cs-Cd)*FIX+Cd`, `(Cs-0)*Ad+Cd`, `(0-0)*FIX+Cd`, `(Cs-0)*FIX+Cd`, `(Cs-0)*FIX+0`, `(0-Cs)*FIX+Cd`, `(Cs-Cd)*FIX+0`, `(Cs-0)*As+Cd`: every one maps to fixed-function blending (add, subtract, reverse subtract; constant and source/destination alpha), with alpha kept so that 0x80 is 1.0 |
| Alpha test | `gequal` / `greater` / `never` with the fail modes keep, fb only, rgb only (`gequal 0x80 fail rgb`: 23 k) |
| Depth | Z24, tests `gequal`, `greater`, `always`, writes on and off |
| Other | fog (GTFA, 20 k), frame masks `FF000000` and `7F000000`, field rendering (640x224 a field) |
| Targets | the two display buffers (FBP 0x000, 0x046); the depth buffer's pages (0x08C) drawn as colour by the post effects; scratch at 0x12C and 0x14C (CT32 and Z24, 320x128) |
| Post effects (end of a level frame) | the frame down-sampled to 320x128, the depth buffer read as a texture, a 16-tap blur of offset sprites (`fix 0x13`), added back: render-to-texture with depth read as colour |

Not seen: mipmapping beyond what `docs/MKSM.md` notes, region repeat clamps, PABE, FBA, dithering, 16-bit targets.
More scenes (a cutscene, Ko-op, a boss, the Start menu) are to be counted before the feature list is closed.

## Design of stage A

- **API: OpenGL 4.5** on the GS thread (`patches/0047`), in a context shared with raylib's (created on the window
  thread at start, made current on the GS thread). The finished picture is a GL texture; the window thread draws it
  with raylib, synchronised with a fence. No read-back to the CPU and no field weave on the CPU.
- **Scale.** Each target is allocated at `scale` times its PS2 size; `scale` follows the window (1x: the picture's
  height equals the window's; 2x: twice that, down-sampled when shown). The game draws 640x224 fields with a
  half-line offset in alternate fields: the renderer draws every field as a full-height picture (y doubled) and
  removes the field's half-line offset, so every field is a complete, stable picture at full resolution and no
  weave is needed.
- **GS memory.** The runtime's CPU copy of GS memory keeps every upload (textures, palettes); textures are decoded
  from it on the CPU (PSM, swizzle, palette) into RGBA8 GPU textures, cached by address, format and content.
  Render targets live on the GPU only, keyed by page and format; a texture whose address is a target's is read from
  the target (scaled), with a conversion pass for depth read as colour. The few CPU reads of GS memory (local-to-host
  transfers) read the target back.
- **Shaders.** One vertex/fragment pair with switches (uber-shader, compiled variants later if needed): the texture
  functions, palette look-up done at decode, fog, alpha test with discard, the colour and alpha masks through the
  write mask. Alpha-test fail modes other than keep are two draws (the passing pixels with depth writes, the failing
  ones without, or with the colour mask). Blending is fixed-function; alpha is stored as `raw / 128` so that the
  PS2's `As`, `Ad` and `FIX` factors are the GPU's.
- **HD textures.** The texture names of `gs_texture_hash.h` (PCSX2's) are computed at decode time from the CPU copy,
  and a replacement found in the pack is uploaded in the place of the decoded texture: simpler than the paraLLEl-GS
  path, no GPU read of GS memory.
- **Widescreen.** Unchanged: the override module moves the 2D as today; the renderer only draws wider. Later (stage
  B) the 2D anchors can be applied in the renderer.

## Order of work

1. Backend skeleton (`PS2X_GS_BACKEND=native`): the GL context, a cleared target presented by the window thread.
2. Untextured and textured triangles and sprites into the display buffer at scale, depth, blending: the main menu.
3. Render targets read as textures, depth as colour: the level's post effects.
4. The census's remaining features; a second census (cutscene, Ko-op, a boss, the Start menu); compare frame by frame
   with paraLLEl-GS (`PS2X_SHOT_DIR` pictures of both backends).
5. HD textures, the resolution setting (1x / 2x of the window), the launcher's rows.
6. The default backend once every room draws right; paraLLEl-GS stays as `PS2X_GS_BACKEND=parallel`.

The runtime side is a patch of its own (`patches/0101` onwards: numbers 0101-0109 are reserved for it), as small as
the backend allows, with tests for what runs without a GPU (texture decode, blend mapping, the field offset rule).
