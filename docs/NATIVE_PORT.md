# Native port: the plan (a wrapper over the player's own game)

Decided on 2026-12-12. The port stops running the game on an emulated PS2. A wrapper of our own takes over
everything around the game's logic, and its code has priority over the game's: wherever the wrapper replaces a
function, its version runs; everywhere else the game's own code runs. The game's code is never distributed: it is
translated from the player's own copy, on the player's PC.

Classic mode keeps the game as it runs today (the recompiled program on the emulated hardware).

## Today and the target

| Part | Today | Target |
|---|---|---|
| Game logic (EE code) | recompiled to C++ at build time | recompiled from the player's executable at install; the wrapper calls it and reads its state |
| Sony SDK (447 functions: graphics, DMA, pads, memory card, disc, sound, kernel) | runs on emulated hardware | replaced natively by the wrapper |
| CRI middleware (ADX sound, Sofdec movies, file system) | runs on the emulated IOP and SPU2 | replaced natively (the movies already play through FFmpeg) |
| Drawing (GS, VU1, VIF/DMA) | emulated: paraLLEl-GS from GIF packets, fields woven, at most 60 frames a second | a native renderer fed the game's models, textures and matrices; whole frames at the window's resolution, interpolated between game updates for high frame rates |
| Textures | known by hashing GS memory (HD packs: slow, GPU reads) | known by asset (the texture manager's id), HD pictures loaded in their place |
| Sound | the IOP's modules interpreted, the SPU2 emulated | a native mixer fed the game's sound requests |
| Front end, HUD | the game's own screens | the wrapper's own main menu and in-game UI, driving the game's state |
| Havok physics | recompiled | runs from the player's copy, as it is |

When the Sony SDK and the drawing functions are replaced, nothing calls the emulated hardware any more, and it is
removed. What is left of the game is its logic, which is native code already.

## Bring your own game

- **A release holds only our code:** the launcher, the wrapper (renderer, sound, input, menus and UI, saves, the
  native Sony SDK and CRI replacements, our replacements of game functions), the recompiler and a compiler.
- **The install, on the player's PC:** the launcher checks the player's PAL disc image, extracts the content (models,
  animations, cutscenes and movies, textures, sound, music, text), translates the player's `SLES_535.24` to C++ with
  the recompiler and compiles it with the wrapper.
- **Our replacements are our own writing,** based on the map of the game, never copied from Ghidra's pseudo-C.
- Not in the repository or a release: the game's content, its program or data, generated code, Ghidra's project or
  its exports.

## The map of the game

The game is mapped, not decompiled: the map tells where each part is and how it works, so the wrapper can replace
or change it.

- `docs/map/inventory.md`: every function classified (the game's own code 7,516 functions in 163 modules, Havok and
  qhull 1,731, CRI 2,378, Sony SDK 447, C library 283), with the names found so far. `tools/map/classify.py`
  regenerates it.
- `docs/research/2026-12-12-native-renderer-map.md`: textures, models, the frame, 2D.
- The decomp folder `D:\Projects\Recomps\mksm-decomp` (`MKSM_MAP_DIR`), the private repository `wushi-decomp`: our own
  source of the game and its full map (Ghidra's pseudo-C of every function, the classified function list, module
  maps, the cleaned-up source as it is written). Everything derived from the game's code goes there, never here.
- Ghidra 12.2 with the Emotion Engine extension in `D:\Projects\Recomps\tools`; its project in
  `D:\Projects\Recomps\mksm-ghidra` (it holds the game's program: never committed anywhere); `tools/map/ghidra/`
  holds the export scripts.

## Phases

1. **Textures by asset**: hook the texture manager (`0x268900`, `0x269BB8`), HD pictures by asset id, no GS
   memory reads. Useful at once in the recomp too.
2. **Install-time translation**: the launcher runs the recompiler and a bundled compiler on the player's copy;
   measure the time on a typical PC.
3. **Native renderer** with interpolation, the drawing functions replaced room by room, the GS emulation as the
   fallback.
4. **Native Sony SDK and CRI**: pads, memory card and files first, then sound (the IOP and SPU2 emulation removed).
5. **The wrapper's front end and in-game UI**, with the fixes and features of `docs/QOL.md`.
6. **Remove** the emulation the game no longer uses.

Windows only for now; Windows calls stay in the wrapper's platform layer, so Linux can be added later.
