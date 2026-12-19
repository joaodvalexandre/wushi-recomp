# Button prompt icons

The pictures in this folder are from **Input Prompts** by Julio Cacko
(<https://juliocacko.itch.io/free-input-prompts>), released under
[CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/): free to use, change and share, no attribution
required. We credit the author anyway.

- `playstation/`: the "Default" PlayStation set, with the face buttons in colour (`T_P5_*`).
- `xbox/`: the "Default" Xbox set, with the face buttons in colour (`T_X_*`).
- `nintendo/`: the "Default" Nintendo Switch set (`T_S_*`): A, B, X, Y, L, R, ZL, ZR and the sticks. The game's
  buttons are shown by their place: Cross is the bottom button (B on a Nintendo pad), Circle the right one (A),
  Square the left one (Y), Triangle the top one (X).
- `keyboard/`: the "Dark" keycaps (`T_<key>_Key_Dark`), and the mouse's left, right and middle buttons and wheel
  (`T_Mouse_*_Key_Dark`).

The game paints them over the glyph cells of its fonts and over the button pictures of its HUD
(`patches/0101-texture-overlays.patch`, `src/mksm_overrides.cpp`, `registerPromptIcons`). A release puts this folder
in `Packs/prompts`.

## Controller pictures

`devices/` holds the controllers of the controller-disconnected box (Xbox, PlayStation, Nintendo, keyboard, and
`none` for a player without one), from **Input Prompts** by Kenney (<https://kenney.nl>, version 1.5), released under
[CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/): `controller_xboxseries`, `controller_playstation5`,
`controller_switch_pro`, `keyboard` and `controller_disconnected`, rendered from their SVGs at 256 pixels (`<name>.png`,
with the HD pack) and on a 32-pixel grid (`<name>_retro.png`, with the game's own textures).

## Test Your Might pucks

`might/` holds the blank pucks of Test Your Might (`round_*` for a gamepad, `key_*` for the keyboard, pressed and up),
the button's symbol painted on their top face by the game. They are the project author's own pictures, free to use
with the project, in two looks: smooth (`<name>.png`, with the HD pack) and `_retro` (with the game's own textures).
