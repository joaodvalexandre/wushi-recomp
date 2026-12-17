# Controls: the button mapping table

Every button of the PS2 pad, with the button at the same place on each controller and what presses it on the
keyboard. The game's prompts show the icon of the controller in use (`controls.prompts`: auto, `playstation`, `xbox`,
`nintendo`, `keyboard`). A Nintendo pad is mapped by the buttons' places, not their letters: the PS2's Cross is the
bottom face button, which is B on a Nintendo pad and A on an Xbox pad.

The keyboard columns are the default bindings; every action can be rebound on the launcher's Controls page
(`controls.<action>` in `settings.ini`). The menus have bindings of their own (the arrows and WASD move there). Esc is
not bindable: it opens the pause menu in play (Select) and goes back in menus (Triangle). Gamepad buttons are bound by
position (`PAD_SOUTH` is the bottom face button on any pad). The glyph in brackets is the character the game's fonts
draw as that button in a prompt. In the menus the mouse points too (`controls.menu_mouse`): a left click accepts (Cross), a right
click goes back (Triangle), the wheel moves up and down; in play it turns the camera (the right stick).

The table is written from the code: `src/button_map.h` (the names and icons), the default bindings of the runtime's
`ps2_pad_bindings.h` and the actions of `launcher/src/control_actions.h`, by `tools/tests/button_map_test.cpp --write`
(the test fails when this page and the code differ). Icons: Julio Cacko's Input Prompts (CC0), `assets/prompts`.

<!-- button-map:begin (written by tools/tests/button_map_test.cpp --write) -->
| PS2 button | PlayStation | Xbox | Nintendo (by place) | Gamepad binding | Keyboard in play | Keyboard in menus | In play | In menus |
|---|---|---|---|---|---|---|---|---|
| Cross (`=`) | <img src="../assets/prompts/playstation/T_P5_Cross_Color.png" height="24" alt="T_P5_Cross_Color"> Cross | <img src="../assets/prompts/xbox/T_X_A_Color.png" height="24" alt="T_X_A_Color"> A | <img src="../assets/prompts/nintendo/T_S_B.png" height="24" alt="T_S_B"> B | `PAD_SOUTH` | X, Space | X, Space | Jump / evade | Accept |
| Circle (`\|`) | <img src="../assets/prompts/playstation/T_P5_Circle_Color.png" height="24" alt="T_P5_Circle_Color"> Circle | <img src="../assets/prompts/xbox/T_X_B_Color.png" height="24" alt="T_X_B_Color"> B | <img src="../assets/prompts/nintendo/T_S_A.png" height="24" alt="T_S_A"> A | `PAD_EAST` | C | C | Power attacks | - |
| Square (`*`) | <img src="../assets/prompts/playstation/T_P5_Square_Color.png" height="24" alt="T_P5_Square_Color"> Square | <img src="../assets/prompts/xbox/T_X_X_Color.png" height="24" alt="T_X_X_Color"> X | <img src="../assets/prompts/nintendo/T_S_Y.png" height="24" alt="T_S_Y"> Y | `PAD_WEST` | Z, Num 0 | Z, Num 0 | Quick attacks | Delete saved game |
| Triangle (`~`) | <img src="../assets/prompts/playstation/T_P5_Triangle_Color.png" height="24" alt="T_P5_Triangle_Color"> Triangle | <img src="../assets/prompts/xbox/T_X_Y_Color.png" height="24" alt="T_X_Y_Color"> Y | <img src="../assets/prompts/nintendo/T_S_X.png" height="24" alt="T_S_X"> X | `PAD_NORTH` | V, Num 1 | V, Num 1 | Launch attacks | Back |
| L1 (`@`) | <img src="../assets/prompts/playstation/T_P5_L1.png" height="24" alt="T_P5_L1"> L1 | <img src="../assets/prompts/xbox/T_X_LB.png" height="24" alt="T_X_LB"> LB | <img src="../assets/prompts/nintendo/T_S_LB.png" height="24" alt="T_S_LB"> L | `PAD_L1` | Q | Q | Fatality attack | - |
| R1 (`$`) | <img src="../assets/prompts/playstation/T_P5_R1.png" height="24" alt="T_P5_R1"> R1 | <img src="../assets/prompts/xbox/T_X_RB.png" height="24" alt="T_X_RB"> RB | <img src="../assets/prompts/nintendo/T_S_RB.png" height="24" alt="T_S_RB"> R | `PAD_R1` | E | E | Modifier (special moves) | - |
| L2 (`#`) | <img src="../assets/prompts/playstation/T_P5_L2.png" height="24" alt="T_P5_L2"> L2 | <img src="../assets/prompts/xbox/T_X_LT.png" height="24" alt="T_X_LT"> LT | <img src="../assets/prompts/nintendo/T_S_LT.png" height="24" alt="T_S_LT"> ZL | `PAD_L2` | Left Shift | Left Shift | Lock on / block | - |
| R2 (`^`) | <img src="../assets/prompts/playstation/T_P5_R2.png" height="24" alt="T_P5_R2"> R2 | <img src="../assets/prompts/xbox/T_X_RT.png" height="24" alt="T_X_RT"> RT | <img src="../assets/prompts/nintendo/T_S_RT.png" height="24" alt="T_S_RT"> ZR | `PAD_R2` | Right Shift | Right Shift | Throws, activate | - |
| L3 | L3 | LS (press) | LS (press) | `PAD_L3` | Grave (below Esc) | Grave (below Esc) | Recenter camera | - |
| R3 | R3 | RS (press) | RS (press) | `PAD_R3` | - | - | Camera mode | - |
| Select | Select | View | Minus | `PAD_SELECT` | Tab | Tab | Pause menu | - |
| Start | Start | Menu | Plus | `PAD_START` | Enter | Enter | Stats menu | - |
| Up | D-pad up | D-pad up | D-pad up | `PAD_UP` | Up | Up, W | Fatality input, map: up | Up |
| Down | D-pad down | D-pad down | D-pad down | `PAD_DOWN` | Down | Down, S | Fatality input, map: down | Down |
| Left | D-pad left | D-pad left | D-pad left | `PAD_LEFT` | Left | Left, A | Fatality input, map: left | Left |
| Right | D-pad right | D-pad right | D-pad right | `PAD_RIGHT` | Right | Right, D | Fatality input, map: right | Right |
| Left stick (`]`) | <img src="../assets/prompts/playstation/T_P5_L.png" height="24" alt="T_P5_L"> Left stick | <img src="../assets/prompts/xbox/T_X_L.png" height="24" alt="T_X_L"> LS | <img src="../assets/prompts/nintendo/T_S_L.png" height="24" alt="T_S_L"> LS | the left stick | W / S / A / D | - | Move forward; Move back; Move left; Move right | - |
| Right stick (`` ` ``) | <img src="../assets/prompts/playstation/T_P5_R.png" height="24" alt="T_P5_R"> Right stick | <img src="../assets/prompts/xbox/T_X_R.png" height="24" alt="T_X_R"> RS | <img src="../assets/prompts/nintendo/T_S_R.png" height="24" alt="T_S_R"> RS | the right stick | I / K / J / L | - | Camera up; Camera down; Camera left; Camera right | - |
<!-- button-map:end -->
