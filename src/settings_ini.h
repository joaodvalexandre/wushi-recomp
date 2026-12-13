// The settings file's table and text format (docs/QOL.md, section 1), shared by the game (z_settings.cpp) and the
// launcher (launcher/). No Windows dependencies: tested by launcher/tests.
#pragma once

#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace mksm_settings
{
    struct Setting
    {
        const char *key;          // section.name
        const char *environment;  // the variable it stands for; empty for a setting only the launcher reads
        const char *defaultValue; // the behavior with the variable unset
        const char *comment;
    };

    // The defaults are what the port does with the variable unset; a value equal to its default sets nothing.
    inline constexpr Setting kSettings[] = {
        {"display.fullscreen", "MKSM_FULLSCREEN", "0", "1: the window fills the monitor (F11 switches)"},
        {"display.fullscreen_mode", "MKSM_FULLSCREEN_MODE", "borderless", "borderless (a window without borders over the monitor) or exclusive (the game takes the monitor); other windows can come in front in both"},
        {"display.aspect", "MKSM_ASPECT", "4:3", "4:3, 16:9 or any w:h (widens the 3D view too), or window (fills the window)"},
        {"display.filter", "MKSM_FILTER", "bilinear", "bilinear or nearest: how the picture is scaled to the window"},
        {"display.supersampling", "PS2X_GS_SSAA", "1", "1, 2, 4, 8 or 16: samples a pixel (the GPU's work grows with it)"},
        {"display.renderer", "PS2X_GS_BACKEND", "parallel", "parallel (paraLLEl-GS, at the PS2's resolution) or native (drawn with OpenGL at the screen's resolution; in development)"},
        {"display.screen_resolution", "PS2X_NATIVE_RESOLUTION", "native", "native (the monitor's) or <width>x<height>: the resolution the native renderer draws the 4:3 picture at (1x; 2x twice it), in a window too"},
        {"display.resolution", "PS2X_GS_RESOLUTION", "1", "1 or 2: the picture's resolution; paraLLEl-GS: the PS2's (1) or twice as wide and sharp, still woven from the two fields (2, super-sampling 4 or more is used); native: the screen's native resolution (1, the 4:3 picture as it fills the monitor, in a window too) or twice it, scaled down (2)"},
        {"display.textures", "MKSM_TEXTURES", "hd", "hd or classic: the HD textures of a pack in Packs/replacements when one is there (classic: the game's own)"},
        {"display.framerate", "MKSM_FRAMERATE", "60", "60 (one window frame per game frame), 120, 240, monitor (the monitor's refresh rate) or uncapped (as many as the PC draws, without vertical sync: a measure of the renderer); the game runs at 60 either way"},
        {"display.monitor", "MKSM_MONITOR", "0", "the monitor the window opens on: 1 the primary, 2 and up the others from left to right; 0 lets Windows choose"},
        {"game.language", "MKSM_LANGUAGE", "en", "en, fr, it, de, es, or the name of a text pack in Packs/lang (docs/TRANSLATING.md)"},
        {"game.classic", "MKSM_CLASSIC", "0", "1: Classic mode, the game as it was made, without the port's changes to its menus and text (no Continue or Quit Game rows, no PC settings rows, the original wording, label pictures and boot messages)"},
        {"game.scorpion_unfiltered", "MKSM_SCORPION_UNFILTERED", "0", "1: Scorpion's two rare explicit combat lines are heard most of the time (5 / 5 / 50 / 40 % among his four takes)"},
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
        {"controls.pause", "PS2X_PAD_SELECT", "TAB PAD_SELECT", "the keys and gamepad buttons that open the pause menu"},
        {"controls.stats", "PS2X_PAD_START", "ENTER PAD_START", "the keys and gamepad buttons that open the stats menu"},
        {"controls.menu_up", "PS2X_PAD_MENU_UP", "UP W PAD_UP", "the keys and gamepad buttons that move up in the menus (the menu controls apply while a menu is open, the others in play)"},
        {"controls.menu_down", "PS2X_PAD_MENU_DOWN", "DOWN S PAD_DOWN", "the keys and gamepad buttons that move down in the menus"},
        {"controls.menu_left", "PS2X_PAD_MENU_LEFT", "LEFT A PAD_LEFT", "the keys and gamepad buttons that move left in the menus"},
        {"controls.menu_right", "PS2X_PAD_MENU_RIGHT", "RIGHT D PAD_RIGHT", "the keys and gamepad buttons that move right in the menus"},
        {"controls.menu_accept", "PS2X_PAD_MENU_CROSS", "X SPACE PAD_SOUTH", "the keys and gamepad buttons that accept in the menus"},
        {"controls.menu_back", "PS2X_PAD_MENU_TRIANGLE", "V KP_1 PAD_NORTH", "the keys and gamepad buttons that go back in the menus"},
        {"controls.menu_delete", "PS2X_PAD_MENU_SQUARE", "Z KP_0 PAD_WEST", "the keys and gamepad buttons that delete the highlighted saved game (Load Game)"},
        {"controls.prompts", "MKSM_PROMPTS", "auto", "the button prompts in the game's text: auto (the device used last: the keys' names on the keyboard, Xbox names on a gamepad, the game's icons on a PlayStation pad), playstation, xbox or keyboard"},
        {"controls.mouse_camera", "PS2X_MOUSE_CAMERA", "1", "1: the mouse turns the camera (a click in play or F10 lets the game take the mouse, F10 gives it back; menus give it back too); 0: never (the mouse's buttons bound to actions still press)"},
        {"controls.mouse_sensitivity", "PS2X_MOUSE_SENSITIVITY", "1", "how fast the mouse turns the camera, 0.1 to 10"},
        {"controls.mouse_invert_y", "PS2X_MOUSE_INVERT_Y", "0", "1: the mouse going up turns the camera down"},
        {"controls.player2", "PS2X_PAD_PLAYER2", "auto", "auto: player 2 (Ko-op, Versus) plays on the second gamepad, or on the first when it is the only one (player 1 on the keyboard); pad2: always on the second gamepad; pad1: always on the first gamepad, player 1 on the keyboard"},
        {"mods.mksmhook", "MKSM_HOOK", "0", "1: the hook menu, inspired by ermaccer's MKSMHook (L3, F7 on the keyboard, opens it in the game: free camera, game mode, enemy spawner, freeze, debug menu; any character on the character select)"},
        {"launcher.close_on_play", "", "1", "1 closes the launcher when the game starts"},
        {"launcher.reopen_after_game", "", "1", "1: a launcher closed for the game (or the game started by Steam) opens again when the game closes"},
        {"launcher.update_reminders", "", "1", "1: when the launcher starts and a new release is out, it asks to update (0 after Never remind me)"},
        {"launcher.hook_unlocked", "", "0", "1: the Mods page shows the hook menu's switch"},
    };

    inline const Setting *findSetting(const std::string &key)
    {
        for (const Setting &setting : kSettings)
            if (key == setting.key)
                return &setting;
        return nullptr;
    }

    inline std::string trimmed(const std::string &text)
    {
        const size_t first = text.find_first_not_of(" \t\r");
        if (first == std::string::npos)
            return {};
        return text.substr(first, text.find_last_not_of(" \t\r") - first + 1u);
    }

    // The values a file's text holds, by key ("display.aspect"); unknown keys are listed apart.
    struct Parsed
    {
        std::map<std::string, std::string> values;
        std::vector<std::string> unknown;
    };

    inline Parsed parseText(std::string content)
    {
        Parsed parsed;
        if (content.compare(0, 3, "\xEF\xBB\xBF") == 0)
            content.erase(0, 3);
        std::string section;
        for (size_t start = 0; start < content.size();)
        {
            size_t end = content.find('\n', start);
            if (end == std::string::npos)
                end = content.size();
            const std::string line = trimmed(content.substr(start, end - start));
            start = end + 1u;
            if (line.empty() || line[0] == '#' || line[0] == ';')
                continue;
            if (line.front() == '[' && line.back() == ']')
            {
                section = trimmed(line.substr(1, line.size() - 2u));
                continue;
            }
            const size_t equals = line.find('=');
            if (equals == std::string::npos)
                continue;
            const std::string key = section + "." + trimmed(line.substr(0, equals));
            if (!findSetting(key))
            {
                parsed.unknown.push_back(key);
                continue;
            }
            parsed.values[key] = trimmed(line.substr(equals + 1u));
        }
        return parsed;
    }

    // A value from the map, or the setting's default when it is missing or empty.
    inline std::string valueOr(const std::map<std::string, std::string> &values, const Setting &setting)
    {
        auto it = values.find(setting.key);
        return it != values.end() && !it->second.empty() ? it->second : setting.defaultValue;
    }

    // The whole file's text, every setting with its comment, in the table's order.
    inline std::string renderText(const std::map<std::string, std::string> &values)
    {
        std::string text = "# Wu Shi Recomp settings. The settings menu and the launcher write this file; it can be edited by hand too.\n"
                           "# An environment variable of the same meaning (named beside each setting) wins over it.\n";
        std::string section;
        for (const Setting &setting : kSettings)
        {
            const std::string key = setting.key;
            const std::string thisSection = key.substr(0, key.find('.'));
            if (thisSection != section)
            {
                text += "\n[" + thisSection + "]\n";
                section = thisSection;
            }
            text += std::string("# ") + setting.comment;
            if (*setting.environment)
                text += std::string(" (") + setting.environment + ")";
            text += "\n" + key.substr(key.find('.') + 1u) + " = " + valueOr(values, setting) + "\n";
        }
        return text;
    }
}
