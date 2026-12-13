#pragma once

// The Controls page's rows: the game's actions, each bound to the pad button that does it (ps2_pad_bindings.h,
// patches/0096 and 0097). Gameplay actions are settings controls.<key> (PS2X_PAD_<BUTTON>), menu actions
// controls.menu_<key> (PS2X_PAD_MENU_<BUTTON>, used while a menu is open). The names are the game's own words (its
// tutorial and help text); the left stick's button does nothing in the game and has no row.

#include "ps2_pad_bindings.h"

#include <string>

namespace control_actions
{
    struct Action
    {
        const char *key;   // the setting is controls.<key>
        const char *label; // shown to the player
        int button;        // PS2PadBindings::Button
        bool menu;         // a menu action (PS2X_PAD_MENU_<BUTTON>)
    };

    inline constexpr Action kActions[] = {
        {"move_up", "Move up", PS2PadBindings::Up, false},
        {"move_down", "Move down", PS2PadBindings::Down, false},
        {"move_left", "Move left", PS2PadBindings::Left, false},
        {"move_right", "Move right", PS2PadBindings::Right, false},
        {"jump", "Jump", PS2PadBindings::Cross, false},
        {"quick_attack", "Quick attack", PS2PadBindings::Square, false},
        {"launch_attack", "Launching attack", PS2PadBindings::Triangle, false},
        {"power_attack", "Power attack", PS2PadBindings::Circle, false},
        {"special", "Special moves, wall run", PS2PadBindings::R1, false},
        {"throw", "Throw, pick up, activate", PS2PadBindings::R2, false},
        {"block", "Lock-on and block", PS2PadBindings::L2, false},
        {"fatality", "Fatality", PS2PadBindings::L1, false},
        {"camera_mode", "Camera mode", PS2PadBindings::R3, false},
        {"game_menu", "Game menu (moves list)", PS2PadBindings::Start, false},
        {"pause", "Pause", PS2PadBindings::Select, false},
        {"menu_up", "Up", PS2PadBindings::Up, true},
        {"menu_down", "Down", PS2PadBindings::Down, true},
        {"menu_left", "Left", PS2PadBindings::Left, true},
        {"menu_right", "Right", PS2PadBindings::Right, true},
        {"menu_accept", "Accept", PS2PadBindings::Cross, true},
        {"menu_back", "Back", PS2PadBindings::Triangle, true},
        {"menu_delete", "Delete saved game", PS2PadBindings::Square, true},
    };

    inline constexpr int kCount = int(sizeof(kActions) / sizeof(kActions[0]));

    inline std::string settingKey(const Action &a) { return std::string("controls.") + a.key; }

    inline std::string environment(const Action &a)
    {
        return a.menu ? PS2PadBindings::menuEnvironment(a.button) : std::string(PS2PadBindings::kButtons[a.button].environment);
    }

    inline const char *defaults(const Action &a) { return PS2PadBindings::kButtons[a.button].defaults; }

    // whether action a's binding is live in the given context (false: gameplay, true: a menu); a gameplay action of a
    // button the menus do not rebind is live in menus too
    inline bool liveIn(const Action &a, bool menu) { return a.menu ? menu : (!menu || !PS2PadBindings::menuButton(a.button)); }
}
