# MKSMHook in the recompiled game (2026-12-13)

Research only (no build, no run). Question: how ermaccer's [MKSMHook](https://github.com/ermaccer/MKSMHook) works on
PCSX2, what each feature touches, the PAL addresses, and how to bring it to Wu Shi Recomp, switched on from the launcher.

Sources: the hook's public source (GitHub `ermaccer/MKSMHook`, last commit `c401089` of 2024-01-21 "enemy spawner, actor
funcs"), its blog post (ermaccer.github.io/posts/mksmhook), the user's `Packs/MKSMHook.elf` (88,532 bytes, 2024-01-21,
"MKSMHook 0.2", symbols kept), and the PAL ELF `game/SLES_535.24` (read with Python and capstone, the Ghidra
inventory in `..\mksm-decomp`). The ELF was checked against the source: its symbols (`init`, `game_loop_hook`,
`CameraOptions`, `SpawnerOptions`, ...) and every game address its code builds (lui/addiu pairs) are those of the
source, so the source is the reference for the user's copy.

## 1. How it is loaded and hooks the game on PCSX2

- **Loader.** Not a pnach. The PC build is an ordinary EE ELF linked at `0x02020000` (above the PS2's 32 MB) with entry
  `init`, for ASI-Factory's (ThirteenAG) "PCSX2 fork with plugins", which has extended EE RAM: the ELF goes in PCSX2's
  `PLUGINS` folder and the fork loads it when the game's CRC is in the ELF's exported `CompatibleCRCList`
  (`0x455DD546`, the US SLUS-21087 only), runs `init` once, and each frame writes the host keyboard and mouse into the
  ELF's exported `KeyboardState[2][256]` and `MouseState` (hence `GetAsyncKeyState` in EE code; the fork's loader was
  not read, this is inferred from the exported symbols and the blog post). A PS2 build
  (`PS2_BUILD`, linked at `0x800000`, entered by an `INVOKER` stub) is injected into the game's ELF instead; it has no
  keyboard.
- **Hooking.** `init` writes MIPS words into the game's code and data in RAM (self-modifying code):
  `makeJal` rewrites a `jal` at a call site, `patchInt` rewrites a function pointer or a word, `NOP` blanks a store.

| Hook (US) | What it writes | Purpose | PAL equivalent |
|---|---|---|---|
| call sites `0x1D4F98`, `0x1D9A50`, `0x1DC148` (`jal 0x1D73C8`) | `jal game_loop_hook` | per-frame entry: calls the original `0x1D73C8(state)`, then `process_hook_in_game` (L3 toggles the menu, keeps a copy of the camera, `menu_update`, `menu_draw`) | sites `0x1D5270`, `0x1D9DC0`, `0x1DC4B8`, target `0x1D7738` (these 3 are all its callers) |
| pointer slots `0x5739AC`, `0x4B09EC` (hold `0x13CD80`) | `&cursor_hook` | select screen: calls the original, then `custom_select_screen` (Up/Down change the character id of the box under each player's cursor) | slots `0x573C9C`, `0x4B0C5C`, function `0x13CCD0` (no `jal` callers: only these slots) |
| call site `0x1EB988` (`jal 0x1EAF30`) | `jal hook_player_control` | the player's control is skipped while the hook's menu is open | site `0x1EBBF0`, target `0x1EB198` (its only caller) |
| in the camera manager's update (US function `0x36F470`): `0x36F4A4` `jalr v1`; `0x36F4D4/DC/E0`, `0x36F4F8/FC/500` stores | free camera on: `jal process_freecam`, the stores NOPed; off: the original words back | the current camera's virtual update is replaced by the hook's, and the global camera position and rotation are written by the hook | function `0x36F748`: `jalr` at `0x36F77C`, `jal 0x214918` at `0x36F78C`/`0x36F7BC`, stores at `0x36F7AC/B4/B8` and `0x36F7D0/D4/D8` (same words as US) |

- **Menu.** Drawn every frame with the game's own text routine (`PrintTextCentered(x, y, colour, font, text)`, US
  `0x2F50D8`), at 320 x 110 + 22 per row, a drop shadow, the selected row red, a tip line at y 395, "MKSMHook 0.2 by
  ermaccer" at the bottom. Driven by the pad through the game's pad object (`PxPad_GetButtons(gPxPad, 0)`, edge
  presses): L3 opens/closes, D-pad up/down moves, Cross enters/toggles/increments, Circle decrements, Triangle goes back.
  Four pages: Camera, Game, Enemy Spawner, Misc.

## 2. Features and what they use (US addresses)

| Feature | Game functions / data used (US) |
|---|---|
| Free camera (Camera page, key G) | camera manager `0x143B18()`, current camera `0x36F570(mgr)`, camera +0x140 position, +0x150 rotation (Euler, the hook's `Camera` struct), the view matrix `0x224E28()` (rows: right, up, forward), global camera position `0x6CBAD0` and rotation `0x6CBAE0`; raw pad `0x2C7360`. Pad: D-pad moves X/Z, L1/R1 up/down, Square/Circle yaw, Triangle/Cross pitch, L2/R2 roll, Select faster (25 or 50 units a frame). Keyboard (fork only): WASD, Q/E, arrows, X/C, Z |
| FOV + / - / reset (700) | float `0x4F4D4C` |
| "Update Flag" (freeze player and entities during free camera; set by the free camera) | word `0x511378` |
| Game mode: single, Ko-op, Versus, Practice | `SetGameType(t)` = `0x1663E0(t)` then `0x1EE858()` (refreshes the health bars) |
| Debug menu (Misc) | pause menu table `0x4C6FD8`: Continue entry `{420, 0x1AA6F0}` swapped to `{415, 0x1AAE80}` |
| Freeze characters (Misc, key H) | word `0x515E04` = 1/0; debounced with the tick counter `0x565020` |
| Enemy spawner | four enemy ids `0x515DE0..0x515DEC` (0..90), four amounts `0x515DF0..0x515DFC`, "Spawn Enemies" calls `0x308010()`; names from the string table `0x1E6EF0(1660 + id)` |
| NPC select (select screen) | select screen struct `0x5CC5F0` (+0x3C/+0x40 cursors, +0x4C seven boxes of {status, string id, character id}); string ids 1660 + character id; edge pad `0x2C74B8(gPxPad 0x6B4330, port)` for both ports |
| (support) | `printf 0x482610`, `sprintf 0x475918`, analog `0x2C7578` |
| (in the source, not used by any menu entry) | `open_debug_menu 0x1A8788(0x4C7078)`, actor manager `0x682690` / `0x289730`, `0x286358`, model interface `0x67C590` / `0x283B50`, `0x2F6BA0`, `0x1CEE00`, `0x326188`, quaternion helpers `0x32E178` / `0x32E3F8`, `0x36D6C8`, player VRAM words `0x4E5094/98` |

## 3. The PAL equivalents

No US ELF is available, so the mapping was made on the PAL ELF alone, with three checks: (1) each hooked call site is
a `jal` to the mapped target with the same shift for site and target, (2) the free camera function is found by its
exact instruction words, (3) each data address is found among the constants of the mapped PAL function that uses it
(e.g. the spawner variables in the spawn function, `gPxPad` as `a0` before the pad calls). The shift is not one
constant: code moves by `-0xB0` (0x13..0x16), `+0x2D0` (0x1A), `+0x2D8`/`+0x370` (0x1D), `+0x268` (0x1E), `+0x290`
(0x21..0x22), `+0x2C8` (0x2C..0x2F), `+0x2D8` (0x30..0x36); data by `+0x270` (0x4B0), `+0x2D0` (0x4F..0x515),
`+0x2F0` (0x4C, 0x573), `+0x300` (bss 0x5CC..0x6CB).

| What | US | PAL | Check |
|---|---|---|---|
| per-frame state function | `0x1D73C8` | `0x1D7738` | call sites, 3 callers |
| select screen update (pointer) | `0x13CD80` | `0x13CCD0` | the two pointer slots hold it |
| player control | `0x1EAF30` | `0x1EB198` | call site |
| camera manager update (patched) | `0x36F470` | `0x36F748` | exact words |
| GetCameraManager | `0x143B18` | `0x143A68` | -0xB0, 87 callers, prologue |
| current camera | `0x36F570` | `0x36F848` | called first by `0x36F748` |
| camera matrix | `0x224E28` | `0x2250B8` | +0x290, Ghidra map "Camera_UpdateAxes"; medium |
| copy vector (in the patched function) | `0x214688` | `0x214918` | exact words |
| SetGameType | `0x1663E0` | `0x166330` | already known to the override module (mode at preferences +0x88) |
| health bar refresh | `0x1EE858` | `0x1EEAC0` | +0x268 as its neighbours; medium |
| string by id | `0x1E6EF0` | `0x1E7158` | +0x268, 103 callers; medium |
| pad: raw / edge / analog | `0x2C7360` / `0x2C74B8` / `0x2C7578` | `0x2C7628` / `0x2C7780` / `0x2C7840` | callers pass `0x6B4630` |
| text: centred / plain | `0x2F50D8` / `0x2F4EC0` | `0x2F53A0` / `0x2F5188` | Ghidra map names (DrawTextCentredLines, DrawText) |
| spawn enemies | `0x308010` | `0x3082E8` | its constants are the spawner variables below |
| pause menu Continue entry | `0x4C6FD8` | `0x4C72C8` | already used by `MKSM_DEBUG_MENU` (text 0x1A4 / handler `0x1AA9C0` -> 0x19F / `0x1AB150`) |
| FOV | `0x4F4D4C` | `0x4F501C` | holds 700.0 |
| update flag | `0x511378` | `0x511648` | read by the player control function |
| spawner ids / amounts | `0x515DE0..EC` / `0x515DF0..FC` | `0x5160B0..BC` / `0x5160C0..CC` | constants of `0x3082E8` |
| freeze characters | `0x515E04` | `0x5160D4` | +0x2D0 as the spawner block; referenced |
| select screen struct | `0x5CC5F0` | `0x5CC8F0` | 18 references; the select function reads its fields |
| gPxPad | `0x6B4330` | `0x6B4630` | `a0` of the pad calls |
| camera position / rotation | `0x6CBAD0` / `0x6CBAE0` | `0x6CBDD0` / `0x6CBDE0` | stores of `0x36F748` (base `0x6CBD50` + 0x80 / 0x90) |
| tick counter | `0x565020` | `0x5652E0`? | +0x2C0, read by library code; unverified (only the hook's debounce needs it) |
| printf / sprintf | `0x482610` / `0x475918` | `0x4828D0`? / `0x475BC8`? | unverified; a native port does not need them |

Text ids are the same on both discs where checked (Continue 420, debug menu 415); the character names at 1660 + id
are assumed the same.

## 4. Ways to run it in the static recompilation

The hook cannot run as it is: its words written into code do nothing to recompiled C++ (only its data writes, such as
the pointer slots and the pause table, would take effect), its code lives at `0x02020000`, outside the 32 MB of RDRAM,
and it calls US addresses that on the PAL disc land in other functions.

| Option | Work | Cost | Risk |
|---|---|---|---|
| (a) Recompile the hook ELF with PS2Recomp, link it in, its hook points as overrides | rebuild the hook from source for PAL (ps2sdk toolchain, every address changed, a base address inside free RDRAM), a second recompiler pass and function table, load its data segment at boot, then write by hand the overrides for the 4 code hooks anyway; the keyboard arrays filled by the runtime | L (a week) | medium-high: two recompiled images, a newlib copy in the hook, its `-O0` code calls through function pointers into game code (works with the runtime's lookup), redistribution of a rebuilt hook needs ermaccer's permission |
| (b) Reimplement each feature natively in `src/` (hook source as the reference, credited) | about 300-500 lines: `replaceFunction` on `0x1D7738` (call the original, then the frame work), `0x1EB198` (skip while the menu is open), `0x13CCD0` (call the original, then the NPC select), `0x36F748` (free camera on: write camera +0x140/+0x150 and `0x6CBDD0`/`0x6CBDE0` from our state and skip the virtual update; off: the original); the data writes as they are (FOV, freeze, update flag, spawner, the pause entry already in `configureDebugMenu`); game calls through the existing `callGameFunction` (mode `0x166330` + `0x1EEAC0`, spawn `0x3082E8`, text `0x2F53A0` with the string in the runtime guest area) | S-M (1-2 days) | low: every hook point is a whole function with known callers; free camera and menu input can use the port's own keyboard, gamepad and mouse (the mouse camera of patch 0111) instead of the PS2 pad |
| (c) A small MIPS interpreter for the hook only | an R5900 interpreter for the hook's `-O0` code (COP1, a little MMI), calls between it and recompiled code, plus the same 4 overrides, plus a PAL rebuild of the hook (US addresses) | L | high, and no gain over (a); against the project's direction (less emulation) |

**Recommended: (b).** It is the only option that works with the PAL disc without rebuilding the hook, it fits the rule
"game-specific behaviour goes to the override module", it needs no PS2Recomp change, and it ships no ermaccer code.
The user's `Packs/MKSMHook.elf` then serves only as the switch the launcher sees (optional; the features do not read
it). Free camera also gives the camera knowledge asked for by the mouse camera and Photo Mode items of `docs/QOL.md`.

**Is (a) a generic PS2Recomp feature?** Partly. "Recompile a second ELF and register its functions and data in the same
runtime" is generic and could be upstreamed (plugin ELFs, homebrew overlays; PS2Recomp already resolves indirect calls
by address, so data-pointer hooks such as `cursor_hook` would just work). What is not generic is a hook's
self-modifying code: a `jal` written at a call site or NOPs inside a function need a per-site redirect in the
generated code, i.e. the recompiler would have to know the patch at generation time (a pnach-like patch list applied
to the ELF before recompiling, which PS2Recomp could support generically for constant patches, but not for patches
toggled at run time, as the free camera does). Not worth it for one small hook.

## 5. Launcher switch, licence and credit

- **Setting.** A row in `src/settings_ini.h`, e.g. `{"mods.mksmhook", "MKSM_HOOK", "0", "1: ermaccer's MKSMHook
  features (L3 menu: free camera, game mode, enemy spawner, freeze, debug menu, NPC select)"}`; `z_settings.cpp`
  turns it into the environment as the other rows; the override module installs the four replacements only when it is
  on (each replacement checked by the words it expects, as `configureDebugMenu` does, and a log line `[mksm-hook]`). The
  launcher's Mods page already shows "MKSMHook is in Packs" and downloads it: add an on/off row there, enabled when
  `Packs/MKSMHook.elf` exists (optionally its SHA-256 checked against the 0.2 copy). Classic mode should not change it
  (a mod, chosen by the player). `MKSM_DEBUG_MENU` becomes the hook's "Debug Menu" toggle, kept as the developer
  switch.
- **Licence.** The GitHub repository has **no licence file** (the API reports none); the blog post is CC BY 4.0, which
  covers the post, not the code. Without a licence the code is all rights reserved: do not copy its source into this
  repository and do not publish the ELF (the `mksm-mods` mirror is private; a public mirror needs ermaccer's
  permission). A native reimplementation of the same features from the facts (addresses, structure offsets, the
  behaviour) is our own code; credit ermaccer in the README (already credited for the debug menu) and in the in-game
  menu footer ("based on MKSMHook by ermaccer"), and best ask ermaccer before release, both as courtesy and to allow
  mirroring the ELF.

## 6. First steps

1. Add `src/z_mksmhook.cpp` (sorts after `sub_*`; registered from the override module's init) with the setting and the
   four `replaceFunction`s, each passing straight through to the original; verify the game runs unchanged with it on.
2. Menu: per frame (in the `0x1D7738` wrapper), toggle on L3 or a key, draw the four pages with `0x2F53A0`, block the
   player (`0x1EB198`) while open; then the simple entries: game mode, freeze, FOV, debug menu swap, update flag.
3. Enemy spawner (ids, amounts, `0x3082E8`), NPC select (`0x13CCD0`, ids 0..90), free camera (`0x36F748`) with the
   port's keyboard/mouse; test each in a level with `MKSM_PAD_SCRIPT` and `PS2X_SHOT_DIR` captures.
4. The launcher row, `docs/MKSM.md` entry, README credit line; ask ermaccer about the licence.
