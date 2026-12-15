# What in src/, launcher/ and tools/ is generic and could live in PS2Recomp

2026-12-13, read-only audit (nothing built or run). Question: which parts of the port are useful to any PS2 game
recompiled with PS2Recomp (for example a recomp of Mortal Kombat: Deception), so that they become patches in `patches/`
(and commits on the fork's `wushi` branch) and the game module in `src/` only keeps what names this game.

Method: AGENTS.md, then the section structure of `src/mksm_overrides.cpp` (6458 lines; its functions listed by name, the
generic ones read), the small `src/` files whole or in their headers, `launcher/src` by file and by `grep` for game
names, and the headers of the `tools/` scripts. Already in `patches/0001..0112` is not repeated here.

## 0. Findings that change how to do it

1. **Naming first.** Generic code in PS2Recomp must not carry `MKSM_*` / `[mksm-...]`. Four patches already do
   (`0026` MKSM_CRASH_TRACE, `0041` 2 lines, `0044` MKSM_TRACE_AUDIO/MKSM_AUDIO_WAV, `0085`): rename them `PS2X_*` /
   `[ps2x-...]` when the patches are sent upstream, and have the game module keep the `MKSM_*` spellings as aliases
   (one table `{"MKSM_X", "PS2X_X"}` copied into the environment at start, in the same place `z_settings.cpp` already
   writes env variables). Every candidate below assumes this: the generic code reads `PS2X_*`, the settings table maps
   `settings.ini` keys to those.
2. **Windows-only is the norm in `src/`.** `z_crash`, `z_single_instance`, `z_stats`, window placement, the host
   profiler, `/alternatename` raylib access: all `_WIN32`. Upstream also builds on Linux/Android/Vita
   (`scripts/linux-tests.sh`), so each moved file needs `#ifdef _WIN32` with an empty stub, and a Linux compile in the
   patch's test (the `ps2xTest` rule of AGENTS.md).
3. **The unity-batch rule (AGENTS.md) is in our favour when moving whole files out.** `trace_*`, `vu*_runtime`, `z_*`
   all sort after `sub_*`: removing them from `src/` only changes the last batch. Removing code from
   `mksm_overrides.cpp` (sorts before `sub_*`) only changes the first batch. The danger is only the opposite: adding a
   new file that sorts before `sub_*` (do not) or a new file in PS2Recomp's runner folder. Code moved into
   `ps2xRuntime/src/lib/` is compiled in the runtime library, outside the runner's unity, so it does not touch batches
   at all. Put everything new there.
4. **There is a third tier between PS2Recomp and `src/`: the Midway engine.** MKD shares a code base and middleware
   (CRI ADXI/Sofdec, Paradox `c:/Projects/Paradox/...`, the menu/clip system, the save format family, the text
   table) with MKSM. Things that are not PS2-generic but are MK-generic (the text asset rebuild, the Flash clip menu
   hooks, save CRC, the ADX refill lock) should be written parametrized by addresses from the start (a struct filled
   per game), in a shared folder both game repos use (a second submodule or `src/mk-common/`), not in PS2Recomp.
   Marked "MK" below.

## 1. Ranked candidates (value for a second game)

Effort: S under a day, M a few days, L a week or more. "Form" is how it enters PS2Recomp.

| # | Candidate | File and symbols | Generic part | Game-specific part | Form in PS2Recomp | Effort | Risks |
|---|---|---|---|---|---|---|---|
| 1 | **Function hook API** (before/after, signature check, resume points) | `mksm_overrides.cpp`: `GuestHook`, `installGuestHook`, `hookedCall<Before,After,Hook>` (used by ~25 hooks), `readU32/writeU32`, `calledFrom`, `mipsJal`; plus the "check the first word, then `replaceFunction`" idiom repeated 20 times | the whole mechanism: wrap a guest function with its resume entries, run `before` on a fresh entry and `after` when that call returns to its caller, refuse when the code at the address is not the expected word (also the only guard against a wrong disc region/version) | the addresses and expected words | new `runtime.hookFunction({address, end, firstWord, name, before, after})` in `ps2_runtime.h` over patch `0075`; keep `bindAddressHandler`. Also `PS2Runtime::guestU32/setGuestU32` helpers (the `& 0x1FFFFFFF` mask) | S | `0075` already holds the hard part; the template trick (`Hook` as non-type parameter) becomes a runtime-side per-hook state. Test in `ps2xTest` with a tiny generated function. First thing any new game needs |
| 2 | **VU1 and VU0 ahead-of-time translation**, the glue and the tool | `tools/vu1gen/` (src, runtime, difftest, tests, cmake), `src/vu1_runtime.cpp` (`mksmInstallVu1`), `src/vu0_runtime.cpp` (`mksmInstallVu0`), `config/vu1_images.txt`, `config/vu0_images.txt`, the build step in `build.ps1` | the translator, `vu1n` runtime, `vu1difftest`, `MKSM_VU1/VU0=0|1|verify[:n]`, `*_STATS`, `*_DUMP`, `MKSM_VU0_IMAGE_DIR` (saves untranslated micro memory: the discovery step of a new game). 83x the interpreter on VU1, VU0 14 per cent of the game thread. Nothing in the glue names MKSM except tags and the install entry | the image lists (ELF addresses, hashes, entries: data, per game) | `tools/vu1gen/` as a directory of the fork, `vu1_runtime.cpp`/`vu0_runtime.cpp` into `ps2xRuntime/src/lib/vu/` with a registration `ps2xVuTranslatedPrograms(table)` called by the runner when the generated library is linked (`no_programs.cpp` already gives the empty default); `ps2recomp.cmake` hook becomes a real `add_subdirectory` guarded by an option `PS2X_VU1GEN_ELF`. The game repo keeps only `vu*_images.txt` | M | Biggest move (about 8.4k lines of tool). Reads upstream's interpreter as an oracle: any upstream change to the VU files breaks `vu1difftest`, so it should land with its tests (`vu1n_tests`, `--vu0`). Config format is address-only, OK to publish. A second game needs a discovery mode (capture launches, list images) written down; `vu1gen` today starts from a hand-made image list |
| 3 | **Settings system**: table, ini, env bridge | `src/settings_ini.h` (table + parser + renderer, no Windows), `settings_file.h`, `z_settings.cpp` (`load`, `findPath` from argv[1], `value/setValue/save`, `applyClassicMode`, `findTexturePack`, `reserveEscape`, `wantPromptIcons`) | file format, precedence (env wins), unknown keys, temp-file-then-rename write, path from the ELF's folder, the `display.*`, `controls.*` (per pad button), `launcher.*` keys and their env names (`PS2X_*` already for most) | `game.*` keys, the actions' names (`controls.jump` = `PS2X_PAD_CROSS`), `applyClassicMode`'s list, the comment text "Wu Shi Recomp" | `ps2xRuntime/include/runtime/ps2_settings.h` (header-only like today, the launcher includes it too) with a base table of generic keys and `ps2x::settings::addTable(const Setting*, n)` that the game module fills before `main` (static registration like `PS2_REGISTER_GAME_OVERRIDE`). `z_settings.cpp` becomes `ps2_settings.cpp` | M | Static-init order: the loader runs before `main()` and writes env; the game table must be registered earlier (give `PS2_REGISTER_GAME_OVERRIDE` a settings pointer in `Descriptor`). The launcher's `launcher_core` and `support_report` iterate the table: keep the same header. `settings_ini_test.cpp` moves as the patch test. Prerequisite of rows 5, 8, 9 |
| 4 | **Bring-up diagnostics bundle** | `mksm_overrides.cpp`: `installCallTrace`/`tracedCallEntry` (+`parseWatches`, `printWatches`, `printGuestBacktrace`, `printThreads`, `printGsDisplay`), `startProfiler` (`profilerLoop`, `hostProfilerLoop` with DbgHelp), `startThreadWatch`, `startDisplayTrace`, `installSpu2Trace`, `installThreadTrace`, `installSyncVTrace`, `installStall`; `src/trace_gs_dump.cpp` (`MKSM_GS_DUMP`); the `vif1` recorder behind `tools/vif1_dump.py` (not in `src/`, check where `MKVD` is written) | every one takes its addresses from the environment (`MKSM_TRACE_CALLS=0xA,0xB`, `MKSM_TRACE_WATCH`, `MKSM_PROFILE=1|host`, `MKSM_TRACE_THREADS_EVERY`, `MKSM_TRACE_DISPLAY`, `MKSM_TRACE_AUDIO`, `MKSM_GS_DUMP*`); `[mksm-...]` output; the guest-stack backtrace heuristic needs only the ELF's code range (hard-coded `0x100000..0x5B2294` in `printGuestBacktrace`: take it from the loaded ELF) | `kSyncVWrapperAddress` (0x24D050) for `MKSM_TRACE_SYNCV`/`MKSM_STALL` and the CreateThread/StartThread wrapper addresses (0x47FF20/40): both could use the runtime's own syscall layer instead of the game's wrappers (hook the syscall, no address); the node-loop guard `installNodeLoopGuard` is game-specific | new `ps2xRuntime/src/lib/ps2_diagnostics.cpp` started from the runtime after the ELF loads (`PS2X_TRACE_CALLS`, ...), `trace_gs_dump.cpp` into `lib/gs/`. The syscall-level thread trace and stall go to the kernel stubs (no address) | M (many small pieces; each S) | Worth doing early: the first thing the next game needs is a quiet way to learn which function stops. Call-trace uses 32 template thunks (`makeTracedCallThunks`): keep. Host profiler is Windows-only. `PS2X_TRACE_GUEST_WRITES` and `PS2X_TRACE_EE_TRANSFERS` (0064, 0066) already live in the runtime: put the new ones beside them under the same umbrella doc |
| 5 | **Launcher as a template** (see section 3) | `launcher/` whole (7.7k lines) | pages: Play, Graphics, Controls, Game files (install from disc image + disc map), Mods/HD pack download and cache, Updates (delta package), Steam shortcut and artwork, crash support report, Saves (card folder, backups) | `kGameElf`, `kSaveName`, `.mksmslot`, the sound page (writes the game's own volume words into the save), the HD pack repo name, strings and logos | a `GameProfile` struct the game fills (id, ELF name, disc serial, save file name, update repo, asset names, settings table, control actions, optional pages as callbacks) | L | Section 3 |
| 6 | **Port services**: single instance, crash log, window placement, volume, Discord glue | `z_single_instance.cpp` (`mksm_instance::hold`), `z_crash.cpp` (`mksm_crash::install`), `placeWindowLoop`/`collectMonitor`/`findGameWindow`/`consoleWindowToMove`/`startWindowPlacement`, `startVolume`, `z_discord_presence.cpp` | all of it: lock file with delete-on-close, bring the other window to front, crash text + minidump + abort/terminate hooks, monitor n placement with the console beside it, master volume once the audio device is up, Discord presence on top of the runtime's `ps2_discord_rpc.h` (0067) | the window title `"WuShi Recomp"` and class (`FindWindowW(L"GLFW30", L"WuShi Recomp")`), lock name `wushi.lock`, "Playing MKSM", `[mksm]` tags, `MKSM_*` | `ps2xRuntime/src/lib/host/` with a `PortInfo {name, shortName, lockFile, discordText}` in `ps2_game_overrides::Descriptor` (or a global `ps2xSetPortInfo`). Generic env names `PS2X_SINGLE_INSTANCE`, `PS2X_CRASH_LOG`, `PS2X_MONITOR`, `PS2X_VOLUME`, `PS2X_DISCORD_APP_ID` | S each, M together | Windows-only; the files already avoid GDI/USER names clashing with raylib (`NOGDI`/`NOUSER`, `/alternatename`): keep that or they break the runtime's own unity. The crash log's launcher half (reports) is part of row 5 |
| 7 | **Frame/CPU/GPU info panel** | `src/z_stats.cpp` + `host_stats.h` (`host_stats::start/latest`, PDH counters, named threads from patch 0092), the `frame_info` namespace of `z_settings_menu.cpp` (about lines 447-760: graph, 1% low, window vs game frames, `MKSM_FRAME_INFO`, F3) | everything; it already draws through `ps2SetHostOverlay` (0076) | the thread name list (`GameThread`... is the runtime's) | `lib/host/ps2_frame_info.cpp`, env `PS2X_FRAME_INFO`; sits beside upstream's debug panel (`ps2_debug_panel.cpp`) or inside it | M | Overlay code is written without raylib.h through `/alternatename` (comment at the top of `z_settings_menu.cpp`): inside the runtime it can include raylib normally, which is simpler. Windows PDH only; Linux builds get "no GPU data" |
| 8 | **Display and window options wiring** | `configureDisplay`, `aspectOfSetting`/`parseAspect`, `mksm_live::applyAspect/applyFilter/applyDeinterlace/applyFramerate/applyPicture`, `settings_live.h`, `configureDiscImage` (`MKSM_ISO`), the window title/pacing lines of `applyMksmOverrides` | `MKSM_ASPECT=w:h|window`, `MKSM_FILTER`, `MKSM_DEINTERLACE`, `MKSM_FRAMERATE`, super-sampling/resolution/native resolution, fullscreen, ISO path to `setIoPaths` | the 3D projection scale at `0x4F4E08` and `widescreenTest` (0x36FB20): the *consumer* of the aspect; `aspectLoop` polls `shownDisplayAspect()` every 100 ms and writes the game's float | the env/ini reading into `ps2xRuntime` startup (`PS2X_ASPECT`, `PS2X_FILTER`, ...), and a callback `runtime.onAspectChanged(float aspect)` (replaces the polling thread: the game module registers a lambda that writes its projection scale) | S-M | Several of these env names are already `PS2X_*` upstream-side (`PS2X_GS_SSAA`, `PS2X_GS_RESOLUTION`...): mostly renaming. The callback is the clean seam that makes widescreen a one-function job in any game |
| 9 | **Settings overlay menu** (F2) | `z_settings_menu.cpp` (1133 lines: rows, apply live, fullscreen borderless/exclusive, notices, the picture keys F4/F11, languages row) | the machinery and the display rows | `languageChoices` (disc languages, `Packs/lang`), the `game.language` row, `MKSM_SETTINGS_MENU=1` | `lib/host/ps2_settings_menu.cpp` taking its rows from the settings table (a `menu` flag per `Setting`) | M | Documented as a developer's tool (players use the launcher): lowest player value, but it is the template for the launcher's Graphics page. After rows 3, 7 |
| 10 | **Pad script and host-pad switch** | `startPadScript`, `padScriptLoop`, `padButtonMask`, `padStickDirection`, `splitList`, `hostPadDisabled`, `releasePad` (`MKSM_PAD_SCRIPT`, `MKSM_HOST_PAD=0`, `@2` for port 2) | all of it, only uses `ps2_stubs::setPad*OverrideState` which patch 0081 already provides | nothing | `lib/ps2_pad_script.cpp`, `PS2X_PAD_SCRIPT`, `PS2X_HOST_PAD` | S | Essential for any automated test of a new game (reach 3D without touching the keyboard). Press names are PS2 buttons, universal |
| 11 | **Guest-code hygiene hooks that are libc/SDK level** | `replaceSbrk`/`hostSbrk` (boot searching for the largest malloc block made 250,000 failing sbrk calls = 18 s), `installAdxRefillLock*` (`adxiBaseMatches` scans IOP memory for the CRI_ADXI driver by its words: it already locates the module itself), `installMovieSkip` (CRI Sofdec player) | newlib sbrk semantics (break pointer, `_impure_ptr` errno, limit = `gameHeapLimit()`); CRI ADXI driver patch is CRI-version-specific, not game-specific | addresses and the break-pointer variable (0x564294); in the ADX lock, the offsets inside the IOP module (`kAdxiRefill`...); the movie-stop flag offset 0x1EC | a `[fixups]` section in `recomp.toml` or a table in the game module consumed by a runtime helper: `sbrk = {address, break_var, impure_ptr}`; for ADX: a signature table `{module words → offsets}` in the runtime (the lock is useful to every CRI ADXI game: one data row per CRI version), triggered on IOP module load rather than at the game's server step (0x431DE8) | M (sbrk S, ADX M) | ADX fix fixes the music crackle only if the module's code is identical: tie it to the signature (words checked) as today. Without a second game to test it, ship it as off-by-default, signature-gated |
| 12 | **Button-prompt icon helper** | `promptStyle`, `promptKeyName`, `keycapFile`, `promptIconFile`, `registerPromptIcons`, `promptFor` (device-last-used style, key names shortened, icon file lookup, `Packs/prompts`), `assets/prompts` | style choice (PlayStation/Xbox/keyboard from last device and gamepad name), key-name shortening table, icon file naming, PNG decode, binding lookup per menu/play | the glyph characters ("=" Cross...) and the font cells (the game's font), the text-fetch hook (0x1E7158) | `lib/ps2_prompts.cpp`: `ps2xPromptStyle()`, `ps2xPromptKeyName(code)`, `ps2xPromptIconPath(style, button)`; the game keeps mapping its own glyph characters | M | The text swap needs the game's string fetch (MK: shared among MK games, put in the MK-common tier). The art licence (CC0) travels with the assets |
| 13 | **Text pack format** | `src/text_pack.h` (`decodePackValue`, `encodePackValue`, `parseTextPack`: no Windows deps), `tools/text_pack.py`, `docs/TRANSLATING.md`, `tools/tests/text_pack_test.cpp` | the file format (sections `[system] [text] [port]`, escapes, Latin-1/UTF-8 behaviour), the checker | section names, the PC wording tables (`kSystemTextReplacements` etc.), the `kPortStrings` keys, the unprintable-character list of the font | `ps2xRuntime/include/runtime/ps2_text_pack.h` with sections as a list the game declares; the checker takes the port-strings table from a JSON/ini written by the game build instead of reading `src/mksm_overrides.cpp` (today `text_pack.py` parses the C++ source!) | S-M | Only worth it if MKD gets translations. The rebuild of the game's own text asset (`rebuildTextAsset`, `editTextStrings`, the four loaders hooks) is **MK** tier |
| 14 | **Recompiler consistency tools** | `tools/missing_targets.py`, `tools/return_targets.py`, `tools/ee_disasm.py` | entirely: they read the generated code and the ELF; only the default ELF name (`SLES_535.24`) and the `mksm_ptr_` entry-point prefix are specific | those two strings | `PS2Recomp/tools/` (or better: run by `ps2xRecomp` itself after generation as `--check`), prefix from the config's input name | S | These two find the dispatch holes that stop the game thread. Doing them in C++ inside the recompiler removes the "run after a build" step, but the Python version is enough to publish |
| 15 | **Debug-dump decoders** | `tools/gs_dump.py` (708 lines), `tools/vif1_dump.py` (357) | decoding of GIF/VIF streams, texture/target extraction | the `MKGD`/`MKVD` file names mention MK only by magic | `PS2Recomp/tools/` with `trace_gs_dump.cpp` (row 4). Check where the MKVD recorder is: it is in neither `src/` nor `patches/` as grep sees it, only the decoder exists | S | None; keeps its tests out of the repo (they read recordings that hold game data) |
| 16 | **HD pack, memory card and release helpers** | `tools/hd_pack.py` (names only, mirrors `gs_texture_pack_index.h`), `tools/mc_import.py` (PCSX2 card image to `mc0`), `tools/make_release.py` (the `.wspak` format), `tools/make_icon.py` + `scripts/app-icon.cmake` | all; only the launcher/package names are `WuShi*` | the `--as BESLES-53524` example, package and exe names | `PS2Recomp/tools/` with a `--name` option | S | `make_release.py` and the launcher's updater are one format: move them together (row 5) |
| 17 | **Build driver** | `scripts/build.ps1` + `common.ps1` (apply patches in order with a state hash, copy generated files only when different, touch unity batches, paraLLEl-GS checkout, quick profile), `run.ps1`, `quick-profile.cmake` | all of it except `$GameElfName`, `$PS2RecompCommit` and the launcher step | the ELF name, folder names | not into PS2Recomp itself (it applies the patches *to* it): a tiny shared repo or template (`recomp-port-template`) that both game repos copy, driven by one `port.json` (ELF name, pinned commit, config path) | M | Out of scope for patches. Listed because the second game's first day is copying 600 lines of scripts by hand |

## 2. Per-file notes

| File | Verdict |
|---|---|
| `src/vu1_runtime.cpp`, `vu0_runtime.cpp` | generic (row 2); only `mksmInstallVu1/0` names and tags |
| `src/trace_gs_dump.cpp` | generic (row 4); note it replaces the GIF arbiter function, so it cannot coexist with `MKSM_VU1=verify`: when moved make the arbiter a small list of observers (patch-sized) |
| `src/z_stats.cpp`, `host_stats.h` | generic (row 7); relies on the thread names of patch 0092 |
| `src/z_crash.cpp`, `z_single_instance.cpp`, `z_discord_presence.cpp` | generic with a `PortInfo` (row 6) |
| `src/z_settings.cpp`, `settings_ini.h`, `settings_file.h`, `settings_live.h` | generic skeleton, game table (row 3). Two game bits inside `z_settings.cpp`: `applyClassicMode()` list and `findTexturePack()` (generic, move) |
| `src/z_settings_menu.cpp` | generic (row 9) except language row |
| `src/text_pack.h` | generic parser (row 13) |
| `src/mksm_overrides.cpp` | about 15 per cent generic (rows 1, 4, 8, 10, 11, 12); the rest is the game (section 4) |
| `launcher/*` | section 3 |
| `tools/vu1gen` | row 2 |
| `tools/map/` (`classify.py`, Ghidra export scripts) | partly generic: the region/library detection by strings (Sony SDK, CRI, libc) and the Ghidra export are reusable, the `GC_TABLE`/curated names are MKSM's. Not for PS2Recomp itself; keep as a method in a docs page |
| `config/recomp.toml` hand edits | its lessons are generic and unwritten in PS2Recomp: stubs whose name equals a runtime handler are stubbed regardless of the list, and the soft-double libm and libsdr stay recompiled (the header comments of the file). Put them in PS2Recomp's analyzer docs, or make `ps2xAnalyzer` emit those comments |

## 3. The launcher: reusable template vs this game

7.7k lines of C++ (raylib + ImGui, WinHTTP, Windows APIs), tests in `launcher/tests/launcher_tests.cpp` (865 lines).

| Reusable as a "recomp launcher" template | Game-specific today (about 15 places in `main.cpp`, plus the files named) |
|---|---|
| `iso9660.*` (ISO 9660 reader with progress and cancel) and the install into `game\` | `kGameElf = "SLES_535.24"`, the "PAL disc SLES-53524" messages (`launcher_core.cpp`, `gameInstalled`) |
| `writeDiscMap` / `discMapVerified` (format = the runtime's `cd_disc_map.h`, patch 0094) | `kSaveName = "BESLES-53524"` and the whole slot layer: `saves.cpp` record size 0x5430, CRC, `.mksmslot` ("MKSMSLOT"), `win_dialogs` file filters |
| `launcher_core` `Settings` (reads/writes the shared ini), `Paths`/`findPaths`, `startGame` (`--play` for Steam, wait for exit, "close on play", reopen after the game) | the Sound page: writes the game's own volume/mode words into the save (`writeSound`) |
| Graphics and Controls pages (rows from the settings table; `control_actions.h` is a data table; capture of a key/button, conflicts, mouse), Game files page, Updates page, Mods page (a zip/folder of an HD pack, language packs), Steam page | the HD pack source repo name (`joaodvalexandre/mksm-mods`), the MKSMHook mirror, the Mods page's pack types |
| `updates.*` (release package `.wspak`, HTTP range requests, only changed byte ranges, checksum in `bin\release.txt`, reminders, self-replace of the exe) + `tools/make_release.py` | the user agent / repo / asset names (`WuShiLauncher.exe`, `WuShiRecomp-files.wspak`, `updates.cpp:414,714`) |
| `steam_shortcuts.*`, `steam_windows.cpp` (Add to Steam: shortcuts.vdf, grid artwork, ids), `main.cpp` artwork code (`drawCover`, `writeSteamArtwork`) | the artwork's text and logo, the HD pack's picture used as backdrop (`packBackdrop`) |
| `support_report.*`, `redact.h` (crash report with path redaction, settings dump from the table, nothing sent) | the title "WuShi Recomp support report" |
| `hd_cache.*` (BC7 cache of a texture pack, format of patch 0090) | none |

Proposed shape: `launcher/` becomes a library `ps2x_launcher_core` plus a `main` that takes a `GameProfile`:
`{displayName, id, elfName, discSerial, regionText, saveName, updateRepo, packageName, exeName, settingsTable,
controlActions, std::function pages...}`. The game repo then holds only `profile.cpp`, the sound page and the save-slot
module (all of `saves.cpp` below the card-folder part). Where it lives matters: it is an application with ImGui and
WinHTTP, a poor fit for the runtime library; the choices are (a) `PS2Recomp/launcher/` on the fork's branch (what the
user asked), or (b) its own repo used as a second submodule. Recommended: (a) as a directory of the fork behind a CMake
option `PS2X_BUILD_LAUNCHER=OFF`, since `scripts/build.ps1` already builds it as its own CMake project after the game.
It must not become a patch of 10k lines: send it as one new directory commit on `wushi` (the "patches/ keeps what the
build applies" rule does not fit a brand-new directory; say so in AGENTS.md).

Order inside the launcher move: `iso9660` + disc map + updates + steam + support report first (no game words), then the
pages, last the profile struct.

## 4. What must stay in `src/` (and why)

- All hooks and replacements at the game's addresses: the menu system (Game Options PC rows, Continue / Quit Game /
  Delete rows, `shapeDrawBefore`, `screenRender*`, `mainUpdate*`, `optionsUpdate*`), the Flash clip menu and 2D widescreen
  box (`noteWideRegion`, `wideBox`, `startFrameBox`, `hudSideOf`, `setClipScissor`): they read the game's objects.
  The widescreen 2D layout may share an idea with a second MK game, not with PS2 in general: MK tier.
- Boot fixes tied to this build: the NTSC mode switch (`ntscAfterPalFlag`, the PAL flag at 0x4E5CAC), the boot
  save-dialog skipping (`BootDialog` table, 0x216EE0 ...), `configureDebugMenu` (pause menu table 0x4C72C8),
  `installUnlockAll`, Scorpion's voice lines, `installNodeLoopGuard`, `MKSM_TRACE_ROOM` (room manager 0x5E32C0, room
  table 0x4E1260, the game-mode word that feeds `PSPadBackend::setMultiplayer`), memory sizes in
  `setRuntimeGuestArea(0x20000, ...)` and `setPrivateGuestHeap`.
- Text, language and save layout: `kSystemTextReplacements`, `kGameTextReplacements`, `kPortStrings`, the text asset
  rebuild (MK tier, parametrized), the save CRC and slot layout (`saveDataCrc`, `deleteSavedGame`, `tools/save_tool.py`,
  `launcher/src/saves.*`), the game's sound-setting words.
- `config/recomp.toml`, `config/vu*_images.txt`, `docs/MKSM.md`, `docs/map/`, `tools/menu_labels.py` and the label art
  (game art).
- `PS2_REGISTER_GAME_OVERRIDE("Mortal Kombat: Shaolin Monks (SLES-53524)", "SLES_535.24", 0x11C038, ...)` itself.

## 5. Suggested order and cost

1. Hook API (row 1) and the `PS2X_*` renames of 0026/0041/0044/0085, S, unblocks everything and is what a new game
   starts with.
2. Pad script (row 10), diagnostics (row 4, call trace, watches, profiler first), recompiler tools (row 14): S-M, the
   toolkit of the first week of MKD.
3. VU translation (row 2): M but the biggest speed payoff, and its discovery mode is the part MKD needs written.
4. Settings (row 3), port services (row 6), display wiring (row 8) with the aspect callback.
5. Launcher (row 5) split, last, after 3 and 6 have stabilised their interfaces; frame panel (row 7) and settings menu
   (row 9) with it.

Each patch keeps the repository rules: marked `// MKSM:`-style comments (rename the tag to `// PS2X:` for upstream),
a regression test in `ps2xTest`, and a commit on the fork's `wushi` branch.
