// The game's table of settings (docs/QOL.md, section 1), shared by the game (z_settings.cpp) and the launcher
// (launcher/). The format (parse, render) and the file handling are ps2x-toolkit's runtime/ps2_settings_ini.h and
// ps2_settings.h (patches/0117); this holds only what is MKSM's. No Windows dependencies: tested by launcher/tests.
#pragma once

#include "runtime/ps2_settings_ini.h"

#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace mksm_settings
{
    using ps2_settings::Parsed;
    using ps2_settings::Setting;
    using ps2_settings::trimmed;

    // The defaults are what the port does with the variable unset; a value equal to its default sets nothing.
    inline constexpr Setting kSettings[] = {
        {"display.fullscreen", "MKSM_FULLSCREEN", "0", "1: the window fills the monitor"},
        {"display.fullscreen_mode", "MKSM_FULLSCREEN_MODE", "borderless", "borderless (a window without borders over the monitor) or exclusive (the game takes the monitor); other windows can come in front in both"},
        {"display.aspect", "MKSM_ASPECT", "4:3", "4:3, 16:9 or any w:h (widens the 3D view too), or window (fills the window)"},
        {"display.filter", "MKSM_FILTER", "bilinear", "bilinear or nearest: how the picture is scaled to the window"},
        {"display.supersampling", "PS2X_GS_SSAA", "1", "1, 2, 4, 8 or 16: samples a pixel (the GPU's work grows with it)"},
        {"display.renderer", "PS2X_GS_BACKEND", "native", "not a choice: the game draws with the native renderer (OpenGL at the screen's resolution) and in Classic mode with paraLLEl-GS (the PS2's resolution); a value here is ignored"},
        {"display.anisotropy", "PS2X_NATIVE_ANISOTROPY", "1", "1 (off), 2, 4, 8 or 16: anisotropic filtering of the native renderer's textures (sharper at a slant, the HD textures most)"},
        {"display.screen_resolution", "PS2X_NATIVE_RESOLUTION", "native", "native (the monitor's) or <width>x<height>: the resolution the native renderer draws the 4:3 picture at (1x; 2x twice it), in a window too"},
        {"display.resolution", "PS2X_GS_RESOLUTION", "1", "1 or 2: the picture's resolution; paraLLEl-GS: the PS2's (1) or twice as wide and sharp, still woven from the two fields (2, super-sampling 4 or more is used); native: the screen's native resolution (1, the 4:3 picture as it fills the monitor, in a window too) or twice it, scaled down (2)"},
        {"display.textures", "MKSM_TEXTURES", "classic", "classic or hd: the game's own textures (classic, the default) or those of a pack in Packs/replacements when one is there (hd)"},
        {"display.framerate", "MKSM_FRAMERATE", "60", "60 (one window frame per game frame), 120, 240, monitor (the monitor's refresh rate) or uncapped (as many as the PC draws, without vertical sync: a measure of the renderer); the game runs at 60 either way"},
        {"display.monitor", "MKSM_MONITOR", "0", "the monitor the window opens on: 1 the primary, 2 and up the others from left to right; 0 lets Windows choose"},
        {"game.language", "MKSM_LANGUAGE", "en", "en, fr, it, de, es, or the name of a text pack in Packs/lang (docs/TRANSLATING.md)"},
        {"game.voice_language", "MKSM_VOICE_LANGUAGE", "en", "en, fr, it, de, es: the language of the voices, the movies' sound and the lip movements, from the disc's five dubbed sets (apart from the text's language; Classic mode: the language's, when it is one of the disc's)"},
        {"game.subtitles", "MKSM_SUBTITLES", "off", "off, or the language of a subtitle pack in Packs/subtitles (en, fr, it, de, es): the spoken lines written at the bottom of the picture (not read for now: coming in a later version; Classic mode sets off)"},
        {"game.classic", "MKSM_CLASSIC", "0", "1: Classic mode, the game as it was made, without the port's changes to its menus and text (no Continue or Quit Game rows, no PC settings rows, the original wording, label pictures and boot messages)"},
        {"game.scorpion_unfiltered", "MKSM_SCORPION_UNFILTERED", "0", "1: Scorpion's two rare explicit combat lines are heard most of the time (5 / 5 / 50 / 40 % among his four takes)"},
        {"game.difficulties", "MKSM_DIFFICULTIES", "1", "1: the new game's Select Difficulty lists Normal, Hard and Immortal (Hard with the heroes taking 1.6 times the damage, pickups healing a fifth, experience at 0.35); 0: the game's Normal and Hard (Classic mode sets 0)"},
        {"game.survival", "MKSM_SURVIVAL", "1", "1: the main menu's Survival Mode row, open once a saved game has beaten Shao Kahn and opened the Foundry's Survival portal; 0: no row (Classic mode sets 0)"},
        {"game.photo_mode", "MKSM_PHOTO_MODE", "1", "1: a Photo Mode row in the pause menu (Select), a free camera over the paused scene that saves photos to Pictures\\WuShi Recomp; 0: no row (Classic mode sets 0)"},
        {"enhancements.cinematic_bars", "MKSM_CINEMATIC_BARS", "0", "1 keeps the black bars of the in-game cutscenes (the game's look); 0 removes them, the scene fills the picture (Classic mode sets 1)"},
        {"enhancements.camera_hold", "MKSM_CAMERA_HOLD", "0", "1: the right stick turns the camera and it stays turned (up to 40 degrees aside, 17 up or down), until Recenter Camera or the next camera; 0: the game's own camera, which looks aside only while the stick is pushed (Classic mode sets 0)"},
        {"enhancements.camera_speed", "MKSM_CAMERA_SPEED", "1", "how fast the right stick turns the camera, 0.5 to 3 (1 the game's own speed; Classic mode sets 1)"},
        {"enhancements.camera_smoothing", "MKSM_CAMERA_SMOOTHING", "0", "0: the game's own camera following the character; 1: smoother; 2: smoothest (it follows a little later; Classic mode sets 0)"},
        {"enhancements.full_scenery", "MKSM_FULL_SCENERY", "1", "1: the scenery is culled by the camera's view: the room's parts seen from every zone the camera looks into are drawn, so a wide picture or a turned camera shows them; 0: only those of the zone the hero stands in, chosen for the game's 4:3 camera (Classic mode sets 0)"},
        {"game.load_turbo", "PS2X_LOAD_TURBO", "1", "1: faster loads: while the picture stands still (a room loading), the game's frames run up to 16 times faster (0: the game's own pace, as on the console; Classic mode sets 0)"},
        {"game.iso", "MKSM_ISO", "", "the disc image the game files were installed from (not needed once the launcher wrote game\\disc.map)"},
        {"controls.move_forward", "PS2X_PAD_LSTICK_UP", "W", "the keys and gamepad buttons that move forward (they push the left stick up; in play only) (key names as raylib's KEY_ names, X, SPACE, LEFT_SHIFT, KP_0; gamepad buttons by position, PAD_SOUTH, PAD_EAST, PAD_WEST, PAD_NORTH, PAD_UP/DOWN/LEFT/RIGHT, PAD_L1/R1/L2/R2/L3/R3, PAD_SELECT, PAD_START; none for nothing)"},
        {"controls.move_back", "PS2X_PAD_LSTICK_DOWN", "S", "the keys and gamepad buttons that move back"},
        {"controls.move_left", "PS2X_PAD_LSTICK_LEFT", "A", "the keys and gamepad buttons that move left"},
        {"controls.move_right", "PS2X_PAD_LSTICK_RIGHT", "D", "the keys and gamepad buttons that move right"},
        {"controls.jump", "PS2X_PAD_CROSS", "X SPACE PAD_SOUTH", "the keys and gamepad buttons that jump and evade"},
        {"controls.quick_attack", "PS2X_PAD_SQUARE", "Z KP_0 PAD_WEST", "the keys and gamepad buttons that make quick attacks"},
        {"controls.launch_attack", "PS2X_PAD_TRIANGLE", "V KP_1 PAD_NORTH", "the keys and gamepad buttons that make launch attacks"},
        {"controls.power_attack", "PS2X_PAD_CIRCLE", "C PAD_EAST", "the keys and gamepad buttons that make power attacks"},
        {"controls.throw", "PS2X_PAD_R2", "RIGHT_SHIFT PAD_R2", "the keys and gamepad buttons that throw and activate"},
        {"controls.modifier", "PS2X_PAD_R1", "E PAD_R1", "the keys and gamepad buttons that hold for the special moves (the modifier)"},
        {"controls.block", "PS2X_PAD_L2", "LEFT_SHIFT PAD_L2", "the keys and gamepad buttons that lock on and block"},
        {"controls.fatality", "PS2X_PAD_L1", "Q PAD_L1", "the keys and gamepad buttons that make the fatality attack"},
        {"controls.fatality_up", "PS2X_PAD_UP", "UP PAD_UP", "the keys and gamepad buttons that enter up in a fatality and move the minimap"},
        {"controls.fatality_down", "PS2X_PAD_DOWN", "DOWN PAD_DOWN", "the keys and gamepad buttons that enter down in a fatality and move the minimap"},
        {"controls.fatality_left", "PS2X_PAD_LEFT", "LEFT PAD_LEFT", "the keys and gamepad buttons that enter left in a fatality and move the minimap"},
        {"controls.fatality_right", "PS2X_PAD_RIGHT", "RIGHT PAD_RIGHT", "the keys and gamepad buttons that enter right in a fatality and move the minimap"},
        {"controls.camera_up", "PS2X_PAD_RSTICK_UP", "I", "the keys and gamepad buttons that turn the camera up (they push the right stick; in play only)"},
        {"controls.camera_down", "PS2X_PAD_RSTICK_DOWN", "K", "the keys and gamepad buttons that turn the camera down"},
        {"controls.camera_left", "PS2X_PAD_RSTICK_LEFT", "J", "the keys and gamepad buttons that turn the camera left"},
        {"controls.camera_right", "PS2X_PAD_RSTICK_RIGHT", "L", "the keys and gamepad buttons that turn the camera right"},
        {"controls.camera_mode", "PS2X_PAD_R3", "PAD_R3", "the keys and gamepad buttons that change the camera mode"},
        {"controls.camera_recenter", "PS2X_PAD_L3", "GRAVE PAD_L3", "the keys and gamepad buttons that recenter the camera (a camera turned with enhancements.camera_hold; L3, which the game itself does not use; GRAVE is the key below Esc)"},
        {"controls.pause", "PS2X_PAD_SELECT", "TAB PAD_SELECT", "the keys and gamepad buttons that open the pause menu"},
        {"controls.stats", "PS2X_PAD_START", "ENTER PAD_START", "the keys and gamepad buttons that open the stats menu"},
        {"controls.p2_move_forward", "PS2X_PAD2_LSTICK_UP", "none", "player 2's keys that move forward (two players on one keyboard, in Ko-op and Versus: player 2's own keys, none by default; player 2 can choose the keyboard once Jump has a key; player 2's gamepad uses the gameplay controls; in menus the move keys move as the arrows)"},
        {"controls.p2_move_back", "PS2X_PAD2_LSTICK_DOWN", "none", "player 2's keys that move back"},
        {"controls.p2_move_left", "PS2X_PAD2_LSTICK_LEFT", "none", "player 2's keys that move left"},
        {"controls.p2_move_right", "PS2X_PAD2_LSTICK_RIGHT", "none", "player 2's keys that move right"},
        {"controls.p2_jump", "PS2X_PAD2_CROSS", "none", "player 2's keys that jump and evade, and accept in menus"},
        {"controls.p2_quick_attack", "PS2X_PAD2_SQUARE", "none", "player 2's keys that make quick attacks"},
        {"controls.p2_launch_attack", "PS2X_PAD2_TRIANGLE", "none", "player 2's keys that make launch attacks, and go back in menus"},
        {"controls.p2_power_attack", "PS2X_PAD2_CIRCLE", "none", "player 2's keys that make power attacks"},
        {"controls.p2_throw", "PS2X_PAD2_R2", "none", "player 2's keys that throw and activate"},
        {"controls.p2_modifier", "PS2X_PAD2_R1", "none", "player 2's keys that hold for the special moves"},
        {"controls.p2_block", "PS2X_PAD2_L2", "none", "player 2's keys that lock on and block"},
        {"controls.p2_fatality", "PS2X_PAD2_L1", "none", "player 2's keys that make the fatality attack"},
        {"controls.p2_fatality_up", "PS2X_PAD2_UP", "none", "player 2's keys that enter up in a fatality"},
        {"controls.p2_fatality_down", "PS2X_PAD2_DOWN", "none", "player 2's keys that enter down in a fatality"},
        {"controls.p2_fatality_left", "PS2X_PAD2_LEFT", "none", "player 2's keys that enter left in a fatality"},
        {"controls.p2_fatality_right", "PS2X_PAD2_RIGHT", "none", "player 2's keys that enter right in a fatality"},
        {"controls.p2_camera_up", "PS2X_PAD2_RSTICK_UP", "none", "player 2's keys that turn the camera up"},
        {"controls.p2_camera_down", "PS2X_PAD2_RSTICK_DOWN", "none", "player 2's keys that turn the camera down"},
        {"controls.p2_camera_left", "PS2X_PAD2_RSTICK_LEFT", "none", "player 2's keys that turn the camera left"},
        {"controls.p2_camera_right", "PS2X_PAD2_RSTICK_RIGHT", "none", "player 2's keys that turn the camera right"},
        {"controls.p2_camera_mode", "PS2X_PAD2_R3", "none", "player 2's keys that change the camera mode"},
        {"controls.p2_camera_recenter", "PS2X_PAD2_L3", "none", "player 2's keys that recenter the camera"},
        {"controls.p2_pause", "PS2X_PAD2_SELECT", "none", "player 2's keys that open the pause menu"},
        {"controls.p2_stats", "PS2X_PAD2_START", "none", "player 2's keys that open the stats menu, and press Start"},
        {"controls.menu_up", "PS2X_PAD_MENU_UP", "UP W PAD_UP", "the keys and gamepad buttons that move up in the menus (the menu controls apply while a menu is open, the others in play)"},
        {"controls.menu_down", "PS2X_PAD_MENU_DOWN", "DOWN S PAD_DOWN", "the keys and gamepad buttons that move down in the menus"},
        {"controls.menu_left", "PS2X_PAD_MENU_LEFT", "LEFT A PAD_LEFT", "the keys and gamepad buttons that move left in the menus"},
        {"controls.menu_right", "PS2X_PAD_MENU_RIGHT", "RIGHT D PAD_RIGHT", "the keys and gamepad buttons that move right in the menus"},
        {"controls.menu_accept", "PS2X_PAD_MENU_CROSS", "X SPACE PAD_SOUTH", "the keys and gamepad buttons that accept in the menus"},
        {"controls.menu_back", "PS2X_PAD_MENU_TRIANGLE", "V KP_1 PAD_NORTH", "the keys and gamepad buttons that go back in the menus"},
        {"controls.menu_delete", "PS2X_PAD_MENU_SQUARE", "Z KP_0 PAD_WEST", "the keys and gamepad buttons that delete the highlighted saved game (Load Game)"},
        {"controls.prompts", "MKSM_PROMPTS", "auto", "the button prompts in the game's text: auto (the device used last: the keys' names on the keyboard, Xbox names on a gamepad, Nintendo's on a Nintendo pad by the buttons' places, the game's icons on a PlayStation pad), playstation, xbox, nintendo or keyboard"},
        {"controls.mouse_camera", "PS2X_MOUSE_CAMERA", "1", "1: the mouse turns the camera (a click in play lets the game take the mouse; menus give it back); 0: never (the mouse's buttons bound to actions still press)"},
        {"controls.mouse_sensitivity", "PS2X_MOUSE_SENSITIVITY", "1", "how fast the mouse turns the camera, 0.1 to 10"},
        {"controls.mouse_invert_y", "PS2X_MOUSE_INVERT_Y", "0", "1: the mouse going up turns the camera down"},
        {"controls.menu_mouse", "PS2X_MENU_MOUSE", "1", "1: the mouse in the game's menus (hover a row to move to it, left click accepts, right click goes back, the wheel moves up and down; the pointer shows while the mouse moves); 0: off (Classic mode turns it off)"},
        {"controls.input_devices", "PS2X_INPUT_DEVICES", "controllers", "the devices the game reads: controllers (the keyboard and the mouse ignored, Esc too), keyboard (the keyboard and the mouse; controllers ignored) or all (controllers, the keyboard and the mouse)"},
        {"controls.player2", "PS2X_PAD_PLAYER2", "auto", "auto: player 2 (Ko-op, Versus) plays on the second gamepad, or on the first when it is the only one (player 1 on the keyboard); pad2: always on the second gamepad; pad1: always on the first gamepad, player 1 on the keyboard"},
        {"discord.presence", "MKSM_DISCORD", "1", "1: while the Discord app runs on this PC, Discord shows what you are playing (Rich Presence: the menus, or the characters and the level, what is happening, the Versus score, and the time played); 0: nothing is sent to Discord"},
        {"mods.mksmhook", "MKSM_HOOK", "0", "1: the hook menu, inspired by ermaccer's MKSMHook (L3, H on the keyboard, opens it in the game: free camera, game mode, enemy spawner, freeze, debug menu; any character on the character select)", true},
        {"launcher.close_on_play", "", "1", "1 closes the launcher when the game starts"},
        {"launcher.reopen_after_game", "", "1", "1: a launcher closed for the game (or the game started by Steam) opens again when the game closes"},
        {"launcher.crash_reports", "", "ask", "after the game stopped with an error: ask whether to send a crash report to the project's GitHub issues (ask), send it without asking (always), or never ask (never); only in a launcher built with the issue token"},
        {"launcher.update_reminders", "", "1", "1: when the launcher starts and a new release is out, it asks to update (0 after Never remind me)"},
        {"launcher.hook_unlocked", "", "0", "1: the Mods page shows the hook menu's switch", true},
    };

    // The table for the runtime's generic settings code (runtime/ps2_settings.h)
    inline constexpr const char kHeader[] =
        "# Wu Shi Recomp settings. The settings menu and the launcher write this file; it can be edited by hand too.\n"
        "# An environment variable of the same meaning (named beside each setting) wins over it.\n";
    inline constexpr ps2_settings::Table kTable = {kSettings, sizeof(kSettings) / sizeof(kSettings[0]), kHeader};

    inline const Setting *findSetting(const std::string &key)
    {
        return ps2_settings::findSetting(kTable, key);
    }

    // The values a file's text holds, by key ("display.aspect"); unknown keys are listed apart.
    inline Parsed parseText(std::string content)
    {
        return ps2_settings::parseText(kTable, std::move(content));
    }

    // A value from the map, or the setting's default when it is missing or empty.
    inline std::string valueOr(const std::map<std::string, std::string> &values, const Setting &setting)
    {
        return ps2_settings::valueOrDefault(values, setting);
    }

    // The whole file's text, every setting with its comment, in the table's order.
    inline std::string renderText(const std::map<std::string, std::string> &values)
    {
        return ps2_settings::renderText(kTable, values);
    }
}
