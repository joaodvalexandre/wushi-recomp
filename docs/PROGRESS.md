# Progress

Where the port stands against what is planned for it ([QOL.md](QOL.md), the to-do list), and what is still open:
known issues and the tests not done yet. The chart is written by `python tools/progress.py` from QOL.md's ticked
items; the two lists below it are kept by hand, an entry struck out and dated when it is done (details in
[MKSM.md](MKSM.md)).

<!-- progress:start -->
**63% of the planned work done**: 32 of the 51 items of [QOL.md](QOL.md) (counted 2026-12-18; `python tools/progress.py` counts again).

```mermaid
xychart-beta
    title "Items done per section (%)"
    x-axis ["Graphics menu", "Frame rate", "Controls", "Game modes and content", "Audio and language", "Game versions", "Distribution"]
    y-axis "Done (%)" 0 --> 100
    bar [100, 67, 80, 71, 29, 0, 17]
```

| Section | Done | Progress |
|---|---|---|
| Graphics menu | 9 of 9 | `████████████████████` 100% |
| Frame rate | 2 of 3 | `█████████████░░░░░░░` 67% |
| Controls | 8 of 10 | `████████████████░░░░` 80% |
| Game modes and content | 10 of 14 | `██████████████░░░░░░` 71% |
| Audio and language | 2 of 7 | `██████░░░░░░░░░░░░░░` 29% |
| Game versions | 0 of 2 | `░░░░░░░░░░░░░░░░░░░░` 0% |
| Distribution | 1 of 6 | `███░░░░░░░░░░░░░░░░░` 17% |
| **All** | **32 of 51** | `█████████████░░░░░░░` **63%** |
<!-- progress:end -->

## Open issues

- **A freeze at a Versus KO by Sub-Zero's slide** (2026-12-18, once): the fighter-angle function `0x2EF228` returned to
  `0x33C0`. Not reproduced in three later matches; a guard logs and repairs it (`MKSM_FIGHTER_ANGLE_GUARD`).
- **The controller-disconnected box**: the game's own box shows on a dark void (the paused scene not drawn behind it,
  as the save box was); its button icon, a sound and a Shao Kahn taunt are planned (QOL.md, section 3).
- **Discord**: the stale Discord entry of QOL.md to rewrite and tick; the Discord application's pictures (`logo`, the
  small images) are on the application's side.

## Tests not done yet

- **Discord**: a new game with the movies on (the movie's cutscene line); Survival ("Survival - Level n"); a real
  boss defeat seen in full ("Defeated Sub-Zero" for 30 s); a Versus mirror match ("Sub-Zero (P1) 1 - 0 Sub-Zero
  (P2)", built, not seen); the rounds kept on the way out of a match (built, not seen).
- **Prompts**: the Survival Ko-op character select's two-player footer ("X/A Accept").
- **Test Your Might**: its button picture follows the controller in use (to do, QOL.md section 3).
- **Controllers**: Ko-op and Versus with the last two gamepads used as players 1 and 2; a key pressed while the
  gamepad is lost (the keyboard plays on); a gamepad connected in a slot past the fourth (GLFW's 16 slots).
- **Stress tests for older hardware** (QOL.md, section 2).
