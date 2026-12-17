#pragma once

// The button mapping table: every button of the PS2 pad, with its name on each controller (PlayStation, Xbox, and
// Nintendo by the buttons' places: the PS2's Cross is the bottom face button, B on a Nintendo pad), the gamepad
// button that presses it (by position, ps2_pad_bindings.h), the glyph the game's fonts draw for it in a prompt and the
// prompt icons (assets/prompts, Julio Cacko's Input Prompts). The prompts (mksm_overrides.cpp) read it; the keyboard
// keys come from the bindings' defaults (ps2_pad_bindings.h) and the game's actions from launcher/src/control_actions.h.
// docs/CONTROLS.md is written from these three by tools/tests/button_map_test.cpp (--write), which checks it too.
// No Windows dependencies.

#include "runtime/ps2_pad_bindings.h"

#include <cstddef>

namespace button_map
{
    struct Row
    {
        int button;              // PS2PadBindings::Button, or -1 for a stick (its prompt only)
        int stick;               // PS2PadBindings::Stick of a stick row (its up direction), else -1
        char glyph;              // the prompt character in the game's text ('=' Cross ...), 0 when none
        const char *pad;         // the gamepad button that presses it (ps2_pad_bindings.h's name)
        const char *playstation; // the button's name on each controller
        const char *xbox;
        const char *nintendo;
        const char *playstationIcon; // assets/prompts/<style>/<file>.png, nullptr when none
        const char *xboxIcon;
        const char *nintendoIcon;
    };

    inline constexpr Row kRows[] = {
        {PS2PadBindings::Cross, -1, '=', "PAD_SOUTH", "Cross", "A", "B", "T_P5_Cross_Color", "T_X_A_Color", "T_S_B"},
        {PS2PadBindings::Circle, -1, '|', "PAD_EAST", "Circle", "B", "A", "T_P5_Circle_Color", "T_X_B_Color", "T_S_A"},
        {PS2PadBindings::Square, -1, '*', "PAD_WEST", "Square", "X", "Y", "T_P5_Square_Color", "T_X_X_Color", "T_S_Y"},
        {PS2PadBindings::Triangle, -1, '~', "PAD_NORTH", "Triangle", "Y", "X", "T_P5_Triangle_Color", "T_X_Y_Color", "T_S_X"},
        {PS2PadBindings::L1, -1, '@', "PAD_L1", "L1", "LB", "L", "T_P5_L1", "T_X_LB", "T_S_LB"},
        {PS2PadBindings::R1, -1, '$', "PAD_R1", "R1", "RB", "R", "T_P5_R1", "T_X_RB", "T_S_RB"},
        {PS2PadBindings::L2, -1, '#', "PAD_L2", "L2", "LT", "ZL", "T_P5_L2", "T_X_LT", "T_S_LT"},
        {PS2PadBindings::R2, -1, '^', "PAD_R2", "R2", "RT", "ZR", "T_P5_R2", "T_X_RT", "T_S_RT"},
        {PS2PadBindings::L3, -1, 0, "PAD_L3", "L3", "LS (press)", "LS (press)", nullptr, nullptr, nullptr},
        {PS2PadBindings::R3, -1, 0, "PAD_R3", "R3", "RS (press)", "RS (press)", nullptr, nullptr, nullptr},
        {PS2PadBindings::Select, -1, 0, "PAD_SELECT", "Select", "View", "Minus", nullptr, nullptr, nullptr},
        {PS2PadBindings::Start, -1, 0, "PAD_START", "Start", "Menu", "Plus", nullptr, nullptr, nullptr},
        {PS2PadBindings::Up, -1, 0, "PAD_UP", "D-pad up", "D-pad up", "D-pad up", nullptr, nullptr, nullptr},
        {PS2PadBindings::Down, -1, 0, "PAD_DOWN", "D-pad down", "D-pad down", "D-pad down", nullptr, nullptr, nullptr},
        {PS2PadBindings::Left, -1, 0, "PAD_LEFT", "D-pad left", "D-pad left", "D-pad left", nullptr, nullptr, nullptr},
        {PS2PadBindings::Right, -1, 0, "PAD_RIGHT", "D-pad right", "D-pad right", "D-pad right", nullptr, nullptr, nullptr},
        {-1, PS2PadBindings::LeftStickUp, ']', "left stick", "Left stick", "LS", "LS", "T_P5_L", "T_X_L", "T_S_L"},
        {-1, PS2PadBindings::RightStickUp, '`', "right stick", "Right stick", "RS", "RS", "T_P5_R", "T_X_R", "T_S_R"},
    };
    inline constexpr std::size_t kRowCount = sizeof(kRows) / sizeof(kRows[0]);

    // the row of a prompt character, nullptr when it is none
    inline const Row *byGlyph(char c)
    {
        if (c == 0)
            return nullptr;
        for (const Row &row : kRows)
            if (row.glyph == c)
                return &row;
        return nullptr;
    }

    // the row of a pad button
    inline const Row *byButton(int button)
    {
        for (const Row &row : kRows)
            if (row.button >= 0 && row.button == button)
                return &row;
        return nullptr;
    }
}
