# Scorpion's combat voice takes: where the PS2 game picks and plays them (2026-12-14)

Static reading only (disassembly of `game/SLES_535.24`, the private Ghidra export in `mksm-decomp`); nothing was run.
Goal: a port option "Scorpion Unfiltered" (OpenShao's idea): favour the two rare explicit takes.

## 1. The four takes

Sound ids (CRC-style 32-bit hashes of the sound names, as the game's sound calls take them). Facts from OpenShao's
Xbox port; the ids are expected to be identical on the PS2 (the hash is of the name):

| index | id | kind (OpenShao) | seen in the PS2 ELF |
|---|---|---|---|
| 0 | `0x12F19BF6` | common (the first queued sound; the spear/"get over here" line) | yes: `lui 0x12F1 / ori 0x9BF6` at 0x34A3B4/0x34A3BC |
| 1 | `0x24E7FCEE` | common | no |
| 2 | `0xB9A3E56F` | rare (explicit) | no |
| 3 | `0xFE039FBF` | rare (explicit) | no |

Only `0x12F19BF6` is a constant in the ELF (searched as lui/ori pairs and as raw words, all four, little endian).
The other three are not in the code: they come from the animation event data of Scorpion's moves, inside the
`GAMEDATA.WA?` archives (not searched; not plain text). UNCERTAIN: that ids 1 to 3 are the same on the PS2, and which of
the four sit together in the queue (below).

OpenShao's pick (fact): when enabled, at six combat sound call sites, if the id being played is one of the four,
replace it by index 0/1/2/3 with 5% / 5% / 50% / 40%.

## 2. How the PS2 game plays and picks

Container: `FUN_00347dc0` (0x347DC0 to 0x34CC10, 12440 bytes, an animation event dispatcher; a switch on the event
type 0x100 to 0x127; `$s2` = the actor, event parameters in saved registers). It is in the map's gap
"PxCharacterProxy.cpp .. MapAnimation.cpp".

The 3D sound call is `sub_0031B150` (0x31B150, `Paradox/General/Sound.cpp`). Arguments seen at every call site:
`$f12` 1.0, `$f13` 0, `$f14/$f15` globals 0x5190AC/0x5190B0, `$a0` = 0x6FA978 (sound system), `$a1` = -1 (owner),
**`$a2` = the sound id**, `$a3` = position vector (stack) or 0. Returns the handle in `$v0`.

Call sites of `sub_0031B150` inside the dispatcher (return address = site + 8):

| site (jal) | event | register holding the id before it | source of the id |
|---|---|---|---|
| 0x349D70 | 0x115 | `$s1` (moved to `$a2` at 0x349D5C) | event parameter, played as is |
| 0x34A198 | 0x120 | `$s3` (0x34A188) | event parameter, played as is (after a percent roll) |
| 0x34A24C | 0x122 | `$s3` (0x34A238) | event parameter |
| 0x34A30C | 0x121 | `$s3` (0x34A2F8) | event parameter |
| **0x34A59C** | **0x10A / 0x10C** | **`$s0` (`move $a2,$s0` at 0x34A58C)** | **picked from the actor's queue** |

Event 0x116 and 0x11F play through `sub_00120D80` (jal at 0x349DB4 and 0x34A1FC), a different (non-3D) path, id also
the event parameter. OpenShao has six hooked sites on the Xbox; the PS2 has the five above (the Xbox site at 0x17E956
with the "spear queue" check matches the queue site 0x34A59C: both are the last one).

The queue (this is the Scorpion take list, UNCERTAIN that it is only Scorpion's):
- event 0x10B appends ids: up to two per event, `count = lbu 0x236B($s2)`, entries `lw 0x2404+4*i($s2)`
  (0x34A340-0x34A390).
- event 0x10A/0x10C plays one of them: code 0x34A398-0x34A5A8.

The game's own pick (0x34A3B4-0x34A528), with a play counter `lbu 0x2351($s2)` and the game's random `sub_0037B690`
(returns `rand()`-like; the code takes it modulo 100 / the count with signed `div`):
- If queue entry 0 is `0x12F19BF6` (0x34A3C0 `bne $s0,$v0`): counter < 6: play entry 0 and count up (0x34A4EC).
  Counter >= 6 (0x34A3D0 falls through): roll `rand % 100`; below 0x51 (81 of 100): keep entry 0 and clear the counter
  (0x34A4E0); else (19%): `queue[rand % count]` (uniform over the whole queue, entry 0 included), counter cleared.
  So entry 0 is played in 6 of 7 uses outright; of the 7th, 81% plus 19%/n. With n = 4 that is about 98% entry 0 and
  0.7% each for the others (UNCERTAIN: n and the order of the queue are in data, not read).
- Else if entry 0 is one of `0x31CC1B2D`, `0xDAEAA0E8`, `0x38DB101C`, `0xF40CB131` (other fighters' lines, ELF constants
  at 0x34A438-0x34A46C): counter < 5: entry 0; else (0x34A478-0x34A4E0) the range is `count` when `rand%100 < 31` and
  `count-1` otherwise, then `queue[rand % range]`, counter cleared.
- Else (0x34A4FC): uniform random `queue[rand % count]`.
- 0x34A528 joins all paths: `$s0` = the id to play. The queue count is cleared after the call (`sb $zero,0x236B($s2)`
  at 0x34A5A4).

## 3. Smallest place to change the pick

Option A (closest to OpenShao, one wrapper): replace/wrap `sub_0031B150` (override module `replaceFunction`, or a
`bindAddressHandler`), act only when the return address (`$ra`) is one of 0x349D78, 0x34A1A0, 0x34A254, 0x34A314,
0x34A5A4; if `$a2` (r6) is one of the four ids, substitute by the 5/5/50/40 draw (own PRNG, not `sub_0037B690`),
call the original, no restore needed in guest registers beyond `$a2`. The id substituted must be playable (the sound
bank has it; OpenShao checks the definition exists). For the queue site additionally require the queue's entry 0 to be
`0x12F19BF6` (the actor is not in a register inside the wrapper; at the wrapper `$s2` is not the actor, so this check
needs Option B).

Option B (the queue site only, the cleanest): intercept at 0x34A58C (`move $a2,$s0`, `$s0` already the game's pick,
`$s2` = actor, `lw 0x2404+4*i($s2)`, count `lbu 0x236B($s2)`). Condition: entry 0 == `0x12F19BF6`. Then replace `$s0`
with the draw among the queue entries equal to the four ids (skip a take that is not in the queue). Alternatively
replace the whole picker by redirecting the branch at 0x34A3C0 (entry 0 case) to run the draw instead of the 6-then-81%
logic.

Recommendation: Option B at 0x34A58C for Scorpion's spear/line queue; add Option A on the other four sites only if
the ids 1 to 3 are found to arrive there (see 4).

## 4. Uncertain / to verify

- Ids `0x24E7FCEE`, `0xB9A3E56F`, `0xFE039FBF` are not in the ELF; confirm by a one-off trace of `$a2` at 0x34A59C (and
  the queue contents at 0x34A58C: entries of `0x2404($s2)`) while Scorpion throws the spear, or by decoding the
  animation events in the WAD. Which of the four are in the queue, and its order, is unknown.
- That the PS2 ids equal the Xbox ones is inferred from the shared `0x12F19BF6`, not proven for the rest.
- Whether only the queue site 0x34A59C carries the four takes on the PS2, or the single-event sites (0x349D70 etc.)
  also do (the Xbox hooks all six); a trace of `$a2` at each site settles it.
- Whether the queue is only Scorpion's (the check on entry 0 being `0x12F19BF6` makes it his).
- The "5% / 5% / 50% / 40%" mapping to common/rare is OpenShao's; the PS2's own distribution above is computed from the
  code, not measured.
