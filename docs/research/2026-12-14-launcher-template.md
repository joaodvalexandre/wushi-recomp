# The launcher as a template: every place it names MKSM, and a `GameProfile`, 2026-12-14, cloud

Task 41. The launcher (7,900 lines in `launcher/`) is a game-independent program in everything but its names and two
game-specific pieces (the save format, the settings table). The owner's aim: a launcher for another game is the same
code with its own profile. **Certain** = read in the code or run here; **inferred** = a design.

## What was learned about testing (certain)

`launcher/tests/launcher_tests.cpp` builds and runs on Linux without CMake or Windows (plain `g++ -std=c++17`; the
Windows calls are behind `_WIN32`):

    cd launcher && g++ -std=c++17 -O1 -msse4.1 -Isrc -I../src -I../PS2Recomp/ps2xRuntime/include \
      -I../PS2Recomp/ps2xRuntime/include/runtime -I../PS2Recomp/ps2xRuntime/include/runtime/gs \
      -Ithird_party/bc7enc -I<raylib>/src/external tests/launcher_tests.cpp src/iso9660.cpp src/launcher_core.cpp \
      src/saves.cpp src/steam_shortcuts.cpp src/updates.cpp src/hd_cache.cpp src/support_report.cpp \
      third_party/bc7enc/bc7enc.cpp third_party/bc7enc/bc7decomp.cpp -o /tmp/launcher_tests -lpthread && /tmp/launcher_tests

(`<raylib>/src/external` for `stb_image.h`; `scripts/linux-tests.sh` already clones raylib.) 380 checks pass before
the change, 391 after. `main.cpp` also passes `g++ -fsyntax-only` on Linux with raylib, imgui and rlImGui cloned beside it
(`win_dialogs.cpp` and `steam_windows.cpp` need Windows headers). So the profile change below could be made and checked
here; only the Windows build itself and a look at the launcher are left for the owner.

## Every place the launcher names the game

**1. The port's identity** (`displayName`, `launcherExe`)
`WuShi Recomp` / `WUSHI RECOMP` as text: the window title (`main.cpp` 2731 "WuShi Recomp Launcher"), the header
(2387), the banner drawn into the Steam art (2137 to 2141), the Steam shortcut's name (1914, `steam_shortcuts.h`), the
folder it makes around itself on a first start (2663 `moveIntoOwnFolder("WuShi Recomp"`), the support report's
title (`support_report.cpp` 120). `WuShiLauncher.exe`: where the launcher restarts or updates itself (`main.cpp`
1885, 2221, 2349, 2670; `updates.cpp` 714; `win_dialogs.cpp` 145), the CMake target and the resource file
(`CMakeLists.txt`, `launcher.rc`), the tagline "MKSM for PC - a static recompilation of the PAL PS2 disc" (2390).

**2. The disc and the install**
`kGameElf = "SLES_535.24"` (`launcher_core.h`): the boot check of an installed game (`gameInstalled`), of a disc image
(`installFromImage`, 228) and of the file list (`main.cpp` 833, 994 for the room names). Messages naming "the PAL disc,
SLES-53524" (`launcher_core.cpp` 113, 231; `main.cpp` 887, 890, 891 the install page's text). The folder layout
(`game\`, `games\`, `Packs\`, `bin\ps2EntryRunner.exe`, `logs\`) is the port's, not one game's, and stays.

**3. The save**
`saves::kSaveName = "BESLES-53524"` and `kUsSaveName = "BASLUS-21087"` (`saves.h`): the card folder and file, and a
save of another release the game reads under its own name. Then everything that is the *format* of this game's save:
`kFileSize 198876`, `kSlotsOffset 0x1328`, `kSlotSize 0x5430`, `kSlotCount 9`, the CRC (reflected CRC-32 of the game's
routine `0x20CC20`), the slot record's fields (character, progress, used flag), the sound settings' offsets (the
launcher's Sound page, `saves::Sound`), the room names read from the ELF through a pointer table (`saves::roomNames`,
`main.cpp` 994). `.mksmslot` and the magic `MKSMSLOT` (`saves.h`, `saves.cpp` 298 and 315, `win_dialogs.cpp` 51 to 63
with its wide filter strings, `main.cpp` 1146 to 1183 tooltips and file names). The PCSX2 card import (`saves.cpp` 454)
is generic PS2 card handling.

**4. The settings table**
`src/settings_ini.h` `kSettings`: every row of the game (`display.*`, `game.*`, `controls.*`, `mods.mksmhook`) with the
environment variable it sets (`MKSM_*`, `PS2X_*`), plus the `launcher.*` rows. `launcher/src/control_actions.h`: the
actions of the Controls page and their names. `support_report.cpp` 70 lists which rows go into a report
(`game.language`, `game.classic`, `mods.mksmhook`). The format code of the table is the runtime's from `patches/0117`
(task 37), so a game supplies only the rows. The hook menu's hidden row and its code entry (`main.cpp` 1675 to 1780).

**5. The mods**
`updates::kHdPackRepository = "joaodvalexandre/mksm-mods"` and the pack's file names (`HDTextures*.zip`), `Packs\replacements`,
`Packs\lang`, the "Textures" row. The HD pack's cache is the runtime's format (generic).

**6. The updates**
`updates::kRepository = "joaodvalexandre/wushi-recomp"`, `kPackageName = "WuShiRecomp-files.wspak"`, the user agent
`WuShiRecomp-Launcher` (`updates.cpp` 414), the release layout (`WuShiLauncher.exe` and the package; `bin\release.txt`),
`tools/make_release.py` (the package's maker, the same names).

**7. Support**
`support::kIssueUrl`, the report's file names `WuShi-report-<time>.txt` and `-crash.dmp`, the crash files of the
runtime (`logs\crash.txt`, generic).

**8. Environment variables of a developer**
`MKSM_ROOT` (`launcher_core.cpp` 71), `MKSM_SETTINGS` (91, 338), `WUSHI_UPDATE_SERVER` (`updates.cpp` 543, 549).

**9. Text that talks about the game** (mostly "game", fine for any game; a few name PlayStation or Scorpion):
the Classic mode paragraph (`main.cpp` 465, 466: the port's changes to the game's menus, Scorpion Unfiltered, the hook),
"PlayStation icons" (740), the saves page ("PAL or US" 1285, 1314).

## The profile

Done (stage 1, below): `launcher/src/game_profile.h`:

    struct GameProfile {
        displayName, launcherExe,                      // 1
        gameElf, discDescription,                      // 2
        saveName, otherSaveName, slotFileExtension, slotFileMagic,   // 3 (names only)
        repository, hdPackRepository, packageName, issueUrl, reportPrefix,   // 5, 6, 7
        rootEnvironment, settingsEnvironment, updateServerEnvironment };     // 8
    inline constexpr GameProfile kProfile = { ... };   // this game's

`kGameElf`, `saves::kSaveName`, `kUsSaveName`, `kSlotFileExtension`, `updates::kRepository`, `kHdPackRepository`,
`kPackageName` and `support::kIssueUrl` are now aliases of the profile's fields, so no other line changed;
the slot file's magic, the two "other disc" messages, the three environment variables, the support report's title
and file names and the launcher's own exe name (`updates.cpp`, `main.cpp`) read the profile. A test
(`testGameProfile`) pins the shapes the code relies on (the magic is 8 bytes, the extension starts with a dot, the
repository is `owner/name`, the exe ends in `.exe`, the boot line check uses the profile's executable).

**Next stages (inferred, not done).**

- *Stage 2: strings the player reads.* The install page's text (`main.cpp` 887 to 925), the window title and header,
  the Steam art's banner, the tagline, the "PlayStation icons" and Classic mode paragraphs: `displayName`,
  `tagline`, `discNote` fields, and the rest of the text taken from one table of strings (it is also the place for a
  translation of the launcher). Needs a look at the Windows build for the layout.
- *Stage 3: the save format as an interface (done 2026-12-15, see `docs/MKSM.md`).* `struct SaveFormat { size, slotsOffset, slotSize, slotCount, crc(), parseSlot(),
  soundOffsets, roomNames() }` that `saves.cpp` takes in place of its constants; another game with a different save
  provides its own, or `nullptr` and the Saves and Sound pages are not shown. The save tool in Python (`tools/save_tool.py`)
  has the same constants and should read them from one description file the launcher also generates or reads.
- *Stage 4: pages by feature flags.* `bool hasHookMenu, hasClassicMode, hasHdPack, hasSoundPage` in the profile, which hide the
  rows and pages a game does not have; the `kSettings` table is already per game.
- *Stage 5: the build.* The CMake target and the resource (`launcher.rc`, the icon and logo) take the name from one
  variable; `tools/make_release.py` reads the package and exe names from a JSON the build writes from the profile.

Where the profile lives for a second game: the generic launcher moves into the fork with the runtime (as the settings
code did in task 37, the VU translator in task 40); a game's repository holds its `game_profile` (the struct filled in), its
settings table and, if it has one, its `SaveFormat`.
