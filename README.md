<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/logo-white.png">
    <source media="(prefers-color-scheme: light)" srcset="assets/logo-black.png">
    <img src="assets/logo-black.png" alt="Wu Shi Recomp (wushi-recomp) logo: PS2 static recompilation of MKSM for Windows" width="200" height="200">
  </picture>
</p>

<h1 align="center">Wu Shi Recomp (<code>wushi-recomp</code>)</h1>

<p align="center"><b>Wu Shi Recomp: a native PC recompilation of MKSM</b><br>PlayStation 2 (PAL <code>SLES-53524</code>) &rarr; Windows, by static recompilation with PS2Recomp</p>

<p align="center">
  <img src="https://img.shields.io/badge/game-MKSM-8b1a1a" alt="Wu Shi Recomp game: MKSM">
  <img src="https://img.shields.io/badge/console-PlayStation%202-003791" alt="Wu Shi Recomp console: PlayStation 2">
  <img src="https://img.shields.io/badge/region-PAL%20SLES--53524-555" alt="Wu Shi Recomp region: PAL SLES-53524">
  <img src="https://img.shields.io/badge/recompiler-PS2Recomp-444" alt="Wu Shi Recomp recompiler: PS2Recomp">
  <img src="https://img.shields.io/badge/platform-Windows-0078d4" alt="Wu Shi Recomp platform: Windows">
  <img src="https://img.shields.io/badge/graphics-Vulkan%20(paraLLEl--GS)-ac162c" alt="Wu Shi Recomp graphics: Vulkan (paraLLEl-GS)">
  <img src="https://img.shields.io/badge/language-C%2B%2B20-00599c" alt="Wu Shi Recomp language: C++20">
  <img src="https://img.shields.io/badge/status-playable-2e7d32" alt="Wu Shi Recomp status: playable">
  <img src="https://img.shields.io/badge/license-GPL--3.0-green" alt="Wu Shi Recomp license: GPL-3.0">
  <!-- PlayPorted: replace the link with the listing's own URL once it is published -->
  <a href="https://playported.com"><img src="https://img.shields.io/badge/PlayPorted-Wu%20Shi%20Recomp-6a1b9a" alt="Wu Shi Recomp on PlayPorted"></a>
</p>

**Wu Shi Recomp** (`wushi-recomp`) is a native PC port of *Mortal Kombat: Shaolin Monks* (MKSM) for Windows, made by
static recompilation of the PlayStation 2 PAL release `SLES-53524`: the game's MIPS R5900 executable is translated to
C++20 with [PS2Recomp](https://github.com/ran-j/PS2Recomp), its VU0 and VU1 microcode is translated ahead of time, and
the PS2's hardware is rebuilt around it (the GS drawn on Vulkan by paraLLEl-GS, an SPU2 for the sound). No emulator is
needed: it runs at 60 fps with Vulkan graphics, widescreen, a sharper resolution option, PC settings and a launcher.
It is an unofficial fan project, not affiliated with or endorsed by the game's publisher or developers.

**Download:** get `WuShiLauncher.exe`, the native Windows launcher of Wu Shi Recomp, from the
[latest release](https://github.com/joaodvalexandre/wushi-recomp/releases/latest), put it in a folder of its own and
run it; it installs the game from your own PAL disc image and keeps itself up to date. Also listed on
[PlayPorted](https://playported.com).

| | |
|---|---|
| **Game** | MKSM (PS2, PAL, `SLES-53524`) |
| **Runs on** | Windows, with a Vulkan GPU |
| **Method** | Static recompilation of the R5900 code, the VU1 and VU0 microcode translated ahead of time, an SPU2 in the IOP, the GS drawn by paraLLEl-GS |
| **You need** | Your own copy of the game (no game files are in this repository) |
| **Research log** | [docs/MKSM.md](docs/MKSM.md) |

**Status (2026-12-09): the game is playable.** Every room of the game's debug Map Select has been through a pass and
holds 60 fps outside the 2-4 s room loads, the in-game cutscenes and the movies play, and the sound is clean by ear
(the sound unit mixes at 48 kHz on a thread of its own). What it took, in short: the game's VU1 and VU0 microcode runs
translated to C++ ahead of time and checked against upstream's exact interpreter (`tools/vu1gen`); a VU1 program runs
beside the VIF as on the console (`patches/0033`), which fixed the 3D artifacts; the GS (paraLLEl-GS, Vulkan), the VIF1
and GIF DMA and the IOP each run on a thread of their own; an SPU2 in the IOP and libsd give the game its sound; the
game's own cutscene and movie code runs (`patches/0071`-`0073`). Open: a few small things (see
[docs/QOL.md](docs/QOL.md) for the to-do list) and a full playthrough. The project restarted on 2026-11-03 on
upstream PS2Recomp. The previous attempt (NTSC-U release on a heavily patched runtime) is kept in the branch
`archive/ntsc-waffle-runtime`; what it taught about the game is summarized in the [research log](docs/MKSM.md).

You need your own copy of the game. No game files, and no code generated from them, are in this repository.

## Technical Architecture & Highlights

- **R5900 (EE) static recompilation**: every function of the MIPS R5900 executable `SLES_535.24` translated to C++20
  by upstream [PS2Recomp](https://github.com/ran-j/PS2Recomp) (pinned submodule), configured by `config/recomp.toml`;
  game-specific behaviour in the override module `src/mksm_overrides.cpp`; recompiler and runtime fixes as small
  patches in `patches/`, each with a regression test, meant to go upstream.
- **VU1 and VU0 microcode, translated ahead of time**: `tools/vu1gen` turns the game's VU1 programs and VU0
  microprograms (VCALLMS) into C++ at build time and checks them against PS2Recomp's interpreter
  (`MKSM_VU1=verify`, `MKSM_VU0=verify`); a VU1 program runs beside the VIF1 as on the console.
- **GS on Vulkan (paraLLEl-GS)**: the Graphics Synthesizer drawn on the GPU, both fields woven to full height, with
  super-sampling (2x to 16x), a double-resolution mode and HD texture replacement packs (PCSX2's format, BC7-compressed
  by the launcher).
- **Multithreaded PS2 hardware**: the GS backend, the VIF1/GIF DMA with the VU1, and the IOP each on a thread of their
  own; the game thread runs the recompiled EE code.
- **IOP, SPU2 and libsd sound**: the disc's IRX modules served by the IOP, an SPU2 mixing at 48 kHz to the default
  audio device; ADX music; CRI Sofdec movies decoded by FFmpeg.
- **60 fps and widescreen**: the PAL disc runs in the game's own NTSC mode at 60 Hz, paced by vertical sync; the 3D
  view widened to 16:9 or any aspect ratio while menus and HUD keep a 4:3 layout.
- **PC input**: keyboard, mouse camera and gamepads together, every action remappable, button prompts for the device in
  use, two players on two gamepads (Ko-op, Versus).
- **Native Windows launcher, `WuShiLauncher.exe`** (C++, raylib, Dear ImGui): first-run install from the player's own
  disc image, settings (`settings.ini`), saves, HD pack, Add to Steam, and updates that download only the changed
  byte ranges.
- **Classic mode** (`MKSM_CLASSIC=1`): the game as it shipped, 4:3, none of the port's enhancements.
- **No game data in the repository**: no ELF, IRX, disc files or generated code; everything is built from the
  player's own copy.

## How it works

- `PS2Recomp` (submodule, pinned) parses the ELF, translates every function to C++ and provides the runtime (EE
  kernel, GS, VU, IOP emulation for the disc's IRX modules, pad, file system).
- `config/recomp.toml` tells the recompiler which functions are runtime stubs, entry points and patches for this ELF.
- `src/mksm_overrides.cpp` is the game override module: address bindings and replacements for this build.
- `patches/` holds the few recompiler fixes the game needed, each with a test, meant to go upstream.

## Building and running

See [AGENTS.md](AGENTS.md): extract the disc into `game\`, run `scripts\build.cmd`, then `scripts\run.cmd`.

## Credits

Wu Shi Recomp is built on [PS2Recomp](https://github.com/ran-j/PS2Recomp) and owes thanks to several people; see
[CREDITS.md](CREDITS.md).

## License

GPL, see [LICENSE](LICENSE). PS2Recomp has its own license in the submodule.
