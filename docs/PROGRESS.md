# Progress

Where the port stands against what is planned for it ([QOL.md](QOL.md), the to-do list), and what is still open:
known issues and the tests not done yet. The chart is written by `python tools/progress.py` from QOL.md's ticked
items; the two lists below it are kept by hand, an entry struck out and dated when it is done (details in
[MKSM.md](MKSM.md)).

<!-- progress:start -->
**67% of the planned work done**: 35 of the 52 items of [QOL.md](QOL.md) (counted 2026-12-18; `python tools/progress.py` counts again).

| Section | Done | Progress |
|---|---|---|
| Graphics menu | 9 of 9 | `████████████████████` 100% |
| Frame rate | 2 of 3 | `█████████████░░░░░░░` 67% |
| Controls | 10 of 10 | `████████████████████` 100% |
| Game modes and content | 10 of 14 | `██████████████░░░░░░` 71% |
| Audio and language | 2 of 7 | `██████░░░░░░░░░░░░░░` 29% |
| Game versions | 0 of 2 | `░░░░░░░░░░░░░░░░░░░░` 0% |
| Distribution | 2 of 7 | `██████░░░░░░░░░░░░░░` 29% |
| **All** | **35 of 52** | `█████████████░░░░░░░` **67%** |
<!-- progress:end -->

## Open issues

- **A freeze at a Versus KO by Sub-Zero's slide** (2026-12-18, once): the fighter-angle function `0x2EF228` returned to
  `0x33C0`. Not reproduced in three later matches; a guard logs and repairs it (`MKSM_FIGHTER_ANGLE_GUARD`).
- **Discord**: the stale Discord entry of QOL.md to rewrite and tick; the Discord application's pictures (`logo`, the
  small images) are on the application's side.

## Tests not done yet

- **Discord**: a new game with the movies on (the movie's cutscene line); Survival ("Survival - Level n"); a real
  boss defeat seen in full ("Defeated Sub-Zero" for 30 s); a Versus mirror match ("Sub-Zero (P1) 1 - 0 Sub-Zero
  (P2)", built, not seen); the rounds kept on the way out of a match (built, not seen).
- **Prompts**: the Survival Ko-op character select's two-player footer ("X/A Accept").
- **Test Your Might**: Nintendo's puck, the retro keyboard cap (game's textures).
- **Ko-op prompts**: the Start menu, the Select pause and the statue's Save Game with each player's controller; the
  Interact prompt for one player and for both ("RT/R2"); the load boxes' two-player footers.
- **The controller-disconnected box**: Shao Kahn's taunt in Kahn's Arena (room 73, the only room with his voice
  loaded); the rotation and the sound are verified.
- **Controllers**: Ko-op and Versus with the last two gamepads used as players 1 and 2; a key pressed while the
  gamepad is lost (with Input devices on all); a gamepad connected in a slot past the fourth (GLFW's 16 slots).
- **Input devices**: Controllers (the default: no key, Esc or mouse in the game, no keyboard in the controller box,
  no keycap prompts) and Keyboard and mouse (no gamepad) in a run from the launcher.
- **Player 2 on the keyboard**: the controller box's numpad keycap; player 2's keycaps in the two-player footers and
  the Select pause (not done: they show player 1's style there).
- **Stress tests for older hardware** (QOL.md, section 2).
