# Progress

Where the port stands against what is planned for it ([QOL.md](QOL.md), the to-do list), and what is still open:
known issues and the tests not done yet. The chart is written by `python tools/progress.py` from QOL.md's ticked
items; the two lists below it are kept by hand, an entry struck out and dated when it is done (details in
[MKSM.md](MKSM.md)).

<!-- progress:start -->
**78% of the planned work done**: 46 of the 59 items of [QOL.md](QOL.md) (counted 2026-12-19; `python tools/progress.py` counts again).

| Section | Done | Progress |
|---|---|---|
| Graphics menu | 9 of 9 | `████████████████████` 100% |
| Frame rate | 3 of 3 | `████████████████████` 100% |
| Controls | 13 of 13 | `████████████████████` 100% |
| Game modes and content | 11 of 15 | `███████████████░░░░░` 73% |
| Audio and language | 3 of 7 | `█████████░░░░░░░░░░░` 43% |
| Game versions | 0 of 2 | `░░░░░░░░░░░░░░░░░░░░` 0% |
| Distribution | 7 of 10 | `██████████████░░░░░░` 70% |
| **All** | **46 of 59** | `████████████████░░░░` **78%** |
<!-- progress:end -->

## Open issues

- **A freeze while the new game's opening cutscene loads** (the "wide overwrite", 2026-12-13, 12-18, 12-19, rare): one
  heap pointer written over the CRI file system's callback slot `0x75C0D8`, the room's map word and the game-mode word;
  the screen goes black, seen after skipping the cutscene. Not reproduced in 100 runs on 2026-12-20; a trap of hardware
  breakpoints, on by default, logs the writer (`[mksm-guard] BAD`) the next time it happens.
- **A freeze at a Versus KO by Sub-Zero's slide** (2026-12-18, once): the fighter-angle function `0x2EF228` returned to
  `0x33C0`. Not reproduced in three later matches; a guard logs and repairs it (`MKSM_FIGHTER_ANGLE_GUARD`).
- **Discord**: the Discord application's pictures (`logo`, the small images), uploaded in the developer portal (the
  user's side).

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
- **Input devices**: Keyboard and mouse (no gamepad) in a run from the launcher (Controllers, the default, checked in
  scripted runs: no keyboard in the controller box, the only gamepad player 1's).
- **Player 2 on the keyboard** (with Input devices on all, player 2's keys set): player 2's keycaps in the two-player
  footers ("X/0 Accept", both players on the keyboard), the Select pause and the menus player 2 opens (written; a pad
  script cannot press player 2's keys, so a real run is needed). The controller box's numpad keycap is verified.
- **Stress tests for older hardware** (QOL.md, section 2).
