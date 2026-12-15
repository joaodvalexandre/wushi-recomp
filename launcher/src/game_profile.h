// What the launcher knows about the game it launches: the names it shows, looks for and writes. One profile per game;
// the rest of the launcher is the same code (docs/research/2026-12-14-launcher-template.md). No Windows dependencies:
// tested by launcher/tests.
#pragma once

#include "save_format.h"

namespace launcher
{
    struct GameProfile
    {
        // the port
        const char *displayName;          // the launcher's title and the Steam shortcut's name
        const char *launcherExe;          // the launcher's own program, which updates and restarts it
        // the disc
        const char *gameElf;              // the executable SYSTEM.CNF boots; the installer checks it
        const char *discDescription;      // for the messages: "the PAL disc, SLES-53524"
        // the save
        const char *saveName;             // the save's folder and file in the memory card folder
        const char *otherSaveName;        // a save of another release the game reads under its own name; "" when none
        const char *slotFileExtension;    // one saved game in a file of its own, with its dot
        const char *slotFileMagic;        // that file's first 8 bytes (exactly 8 characters)
        const SaveFormat *saveFormat;     // the save file's layout; nullptr: the launcher hides the Saves and Sound pages
        // the releases
        const char *repository;           // owner/name on GitHub: the releases
        const char *hdPackRepository;     // owner/name: the texture pack's releases; "" when none
        const char *packageName;          // the release's package of files
        const char *issueUrl;             // where a player opens an issue
        const char *reportPrefix;         // the support report's file names
        // the environment variables a developer sets
        const char *rootEnvironment;      // names the folder that holds the game folder, settings.ini and Packs
        const char *settingsEnvironment;  // names another settings file
        const char *updateServerEnvironment; // puts a test server in place of GitHub's
    };

    inline constexpr GameProfile kProfile = {
        "WuShi Recomp",
        "WuShiLauncher.exe",
        "SLES_535.24",
        "the PAL disc, SLES-53524",
        "BESLES-53524",
        "BASLUS-21087",
        ".mksmslot",
        "MKSMSLOT",
        &kMksmSaveFormat,
        "joaodvalexandre/wushi-recomp",
        "joaodvalexandre/mksm-mods",
        "WuShiRecomp-files.wspak",
        "https://github.com/joaodvalexandre/wushi-recomp/issues/new",
        "WuShi-report-",
        "MKSM_ROOT",
        "MKSM_SETTINGS",
        "WUSHI_UPDATE_SERVER",
    };
}
