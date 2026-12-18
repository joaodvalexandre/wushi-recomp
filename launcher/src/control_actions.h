#pragma once

// The Controls page's rows: the game's actions, each bound to the pad button or stick direction that does it
// (ps2_pad_bindings.h, patches/0096 to 0098). Gameplay actions are settings controls.<key> (PS2X_PAD_<BUTTON> or
// PS2X_PAD_<STICK>), menu actions controls.menu_<key> (PS2X_PAD_MENU_<BUTTON>, used while a menu is open). The names
// are the game manual's; the left stick's button does nothing in the game and has no row.

#include "ps2_pad_bindings.h"

#include <string>

namespace control_actions
{
    enum Kind
    {
        Button, // a pad button, PS2X_PAD_<BUTTON>
        Menu,   // a pad button in menus, PS2X_PAD_MENU_<BUTTON>
        Stick,  // a stick pushed to one end, PS2X_PAD_<STICK> (PS2PadBindings::Stick)
        // player 2's own keys (two players on one keyboard), PS2X_PAD2_<BUTTON> / PS2X_PAD2_<STICK>, keys only,
        // none by default; the setting is controls.p2_<key>
        Player2Button,
        Player2Stick,
    };

    struct Action
    {
        const char *key;   // the setting is controls.<key>
        const char *label; // shown to the player
        int index;         // PS2PadBindings::Button, or PS2PadBindings::Stick
        Kind kind;
    };

    // the game manual's words
    inline constexpr Action kActions[] = {
        {"move_forward", "Move forward", PS2PadBindings::LeftStickUp, Stick},
        {"move_back", "Move back", PS2PadBindings::LeftStickDown, Stick},
        {"move_left", "Move left", PS2PadBindings::LeftStickLeft, Stick},
        {"move_right", "Move right", PS2PadBindings::LeftStickRight, Stick},
        {"jump", "Jump / evade", PS2PadBindings::Cross, Button},
        {"quick_attack", "Quick attacks", PS2PadBindings::Square, Button},
        {"launch_attack", "Launch attacks", PS2PadBindings::Triangle, Button},
        {"power_attack", "Power attacks", PS2PadBindings::Circle, Button},
        {"throw", "Throws, activate", PS2PadBindings::R2, Button},
        {"modifier", "Modifier (special moves)", PS2PadBindings::R1, Button},
        {"block", "Lock on / block", PS2PadBindings::L2, Button},
        {"fatality", "Fatality attack", PS2PadBindings::L1, Button},
        {"fatality_up", "Fatality input, map: up", PS2PadBindings::Up, Button},
        {"fatality_down", "Fatality input, map: down", PS2PadBindings::Down, Button},
        {"fatality_left", "Fatality input, map: left", PS2PadBindings::Left, Button},
        {"fatality_right", "Fatality input, map: right", PS2PadBindings::Right, Button},
        {"camera_up", "Camera up", PS2PadBindings::RightStickUp, Stick},
        {"camera_down", "Camera down", PS2PadBindings::RightStickDown, Stick},
        {"camera_left", "Camera left", PS2PadBindings::RightStickLeft, Stick},
        {"camera_right", "Camera right", PS2PadBindings::RightStickRight, Stick},
        {"camera_mode", "Camera mode", PS2PadBindings::R3, Button},
        {"camera_recenter", "Recenter camera", PS2PadBindings::L3, Button},
        {"pause", "Pause menu", PS2PadBindings::Select, Button},
        {"stats", "Stats menu", PS2PadBindings::Start, Button},
        {"menu_up", "Up", PS2PadBindings::Up, Menu},
        {"menu_down", "Down", PS2PadBindings::Down, Menu},
        {"menu_left", "Left", PS2PadBindings::Left, Menu},
        {"menu_right", "Right", PS2PadBindings::Right, Menu},
        {"menu_accept", "Accept", PS2PadBindings::Cross, Menu},
        {"menu_back", "Back", PS2PadBindings::Triangle, Menu},
        {"menu_delete", "Delete saved game", PS2PadBindings::Square, Menu},
        {"p2_move_forward", "Move forward", PS2PadBindings::LeftStickUp, Player2Stick},
        {"p2_move_back", "Move back", PS2PadBindings::LeftStickDown, Player2Stick},
        {"p2_move_left", "Move left", PS2PadBindings::LeftStickLeft, Player2Stick},
        {"p2_move_right", "Move right", PS2PadBindings::LeftStickRight, Player2Stick},
        {"p2_jump", "Jump / evade, accept", PS2PadBindings::Cross, Player2Button},
        {"p2_quick_attack", "Quick attacks", PS2PadBindings::Square, Player2Button},
        {"p2_launch_attack", "Launch attacks, back", PS2PadBindings::Triangle, Player2Button},
        {"p2_power_attack", "Power attacks", PS2PadBindings::Circle, Player2Button},
        {"p2_throw", "Throws, activate", PS2PadBindings::R2, Player2Button},
        {"p2_modifier", "Modifier (special moves)", PS2PadBindings::R1, Player2Button},
        {"p2_block", "Lock on / block", PS2PadBindings::L2, Player2Button},
        {"p2_fatality", "Fatality attack", PS2PadBindings::L1, Player2Button},
        {"p2_fatality_up", "Fatality input: up", PS2PadBindings::Up, Player2Button},
        {"p2_fatality_down", "Fatality input: down", PS2PadBindings::Down, Player2Button},
        {"p2_fatality_left", "Fatality input: left", PS2PadBindings::Left, Player2Button},
        {"p2_fatality_right", "Fatality input: right", PS2PadBindings::Right, Player2Button},
        {"p2_camera_up", "Camera up", PS2PadBindings::RightStickUp, Player2Stick},
        {"p2_camera_down", "Camera down", PS2PadBindings::RightStickDown, Player2Stick},
        {"p2_camera_left", "Camera left", PS2PadBindings::RightStickLeft, Player2Stick},
        {"p2_camera_right", "Camera right", PS2PadBindings::RightStickRight, Player2Stick},
        {"p2_camera_mode", "Camera mode", PS2PadBindings::R3, Player2Button},
        {"p2_camera_recenter", "Recenter camera", PS2PadBindings::L3, Player2Button},
        {"p2_pause", "Pause menu", PS2PadBindings::Select, Player2Button},
        {"p2_stats", "Stats menu, Start", PS2PadBindings::Start, Player2Button},
    };

    inline constexpr int kCount = int(sizeof(kActions) / sizeof(kActions[0]));

    inline std::string settingKey(const Action &a) { return std::string("controls.") + a.key; }

    inline std::string environment(const Action &a)
    {
        switch (a.kind)
        {
        case Menu: return PS2PadBindings::menuEnvironment(a.index);
        case Stick: return PS2PadBindings::kSticks[a.index].environment;
        case Player2Button: return PS2PadBindings::player2Environment(PS2PadBindings::kButtons[a.index].environment);
        case Player2Stick: return PS2PadBindings::player2Environment(PS2PadBindings::kSticks[a.index].environment);
        default: return PS2PadBindings::kButtons[a.index].environment;
        }
    }

    inline const char *defaults(const Action &a)
    {
        switch (a.kind)
        {
        case Menu:
            return PS2PadBindings::kButtons[a.index].menuDefaults ? PS2PadBindings::kButtons[a.index].menuDefaults
                                                                   : PS2PadBindings::kButtons[a.index].defaults;
        case Stick: return PS2PadBindings::kSticks[a.index].defaults;
        case Player2Button:
        case Player2Stick: return "none"; // none by default
        default: return PS2PadBindings::kButtons[a.index].defaults;
        }
    }

    inline bool player2(const Action &a) { return a.kind == Player2Button || a.kind == Player2Stick; }

    // whether action a's binding is live in the given context (false: play, true: a menu): a button the menus do not
    // rebind keeps its gameplay binding there; the keys on the sticks work in play only
    inline bool liveIn(const Action &a, bool menu)
    {
        switch (a.kind)
        {
        case Menu: return menu;
        case Stick:
        case Player2Stick: return !menu;
        case Player2Button: return true; // player 2's keys work in menus too
        default: return !menu || !PS2PadBindings::menuButton(a.index);
        }
    }
}
