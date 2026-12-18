# The save file: a saved game's time and the unlocks (2026-12-18)

Sources: the pseudo-C in `..\mksm-decomp\pseudo`, `tools/ee_disasm.py` on `game\SLES_535.24`, the ELF's data, and the
real save `game\mc0\BESLES-53524\BESLES-53524` (5 used slots, an "unlocked" test save, see docs/MKSM.md 2026-12-07).
Nothing was run or built.

## 0. A correction first: where the unlocks are (certain)

The card loader `0x1A6BC0` (and the writer `0x1A6D68`) copies, by `memcpy 0x210058`:
- file 0x0004..0x0043 (0x40 bytes) <-> **0x5D8580**: the **unlock block** (512 bits, 16 words);
- file 0x0044..0x06A3 (0x660) <-> 0x5C3F80: the options;
- file 0x06A4..0x1327 (0xC84) <-> **0x5B9010** (not 0x5C9010 / 0x5E8580 as the 2026-12-10/12 notes say).

So the unlocks are the part `save_format.json` calls **"Header"**, not "World data". The port already uses it
(`kSurvivalUnlockFileOffset = 4 + 0x2C`, RAM `0x5D85AC`). The "World data" block is something else (section 3).

## 1. The Time of a saved game (certain)

- Field: slot **+0x00**, u32 little endian, **play time in 60 Hz frames** (ticks; 216000 = 1 hour).
- The Load Game list `0x12EC00` (front end) and the statue's Save Game list `0x1A4730` format it with
  `"%dh %dm"` (0x5735B8 / 0x577DE8): `t / 216000`, `(t % 216000) / 3600`. Minutes are not zero padded ("0h 5m").
- A detail box `0x1A4C08` (in play) prints it as `"%02d:%02d:%02d"` (0x577E28): h, m, `(t % 3600) / 60` s, after
  text id 0x1AD (429).
- The save writer `0x1D2618` also writes a card label at slot +0x04 (ASCII, NUL-ended): `"%s.%3d.%02d:%02d:%02d"`
  (fighter name upper case, map id, h:m:s) or `"Ko-op.%3d.%02d:%02d:%02d"`; it repeats the time in h:m:s.
- Check against the real save (frames -> list text, and the +0x04 label):
  | slot | +0x00 | list shows | +0x04 label |
  |---|---|---|---|
  | 1 | 1667 | 0h 0m | SCORPION. 96.00:00:27 |
  | 2, 3 | 48655 | 0h 13m | KUNG LAO.101.00:13:30 |
  | 4 | 180082 | 0h 50m | SCORPION. 64.00:50:01 |
  | 5 | 20924 | 0h 5m | SCORPION.144.00:05:48 |
  frames / 60 match the label's h:m:s in every slot (27.8 s, 810.9 s, 3001 s, 348.7 s). Plausible and consistent.
- Load Game's columns (`0x12EC00`, header line text id **0x5E9 = 1513**, drawn at y 0x7C/0x88): player at x 0x69
  (`0x1E7130(+0xCC)` = text 1660 + id, or Ko-op `"%s-%s"` initials of +0xCC/+0xD0 by `0x12E630`), level at x 0x136
  (`0x12E528(+0xC8)`, the room table name), progress at x 0x1B8 (`"%d%%"` of +0xDC), time at x 0x21C. No date.
- Unknown (guess): whether the counter ticks per vertical blank (then a save made in PAL 50 Hz mode, `MKSM_VIDEO=pal`
  or a real PAL console, would show 5/6 of the real time). The incrementer was not looked for; the game's own
  label and list use the same /60 divisor, so the launcher showing the same numbers matches the game either way.

## 2. The unlock block (file 0x04..0x43, RAM 0x5D8580)

Bit b is word `b >> 5`, mask `0x4D9B18[b & 31]` = `1 << (b & 31)`; as the words are little endian, it is also file
byte `4 + b/8`, bit `b % 8`. Accessors (all certain, from the code):

| bits | count | kind | test | set | script names (ELF strings) |
|---|---|---|---|---|---|
| 0..91 (id) | 92 ids, 8 used | characters, bit = character id | `0x1C1FC8(id)`, `0x1C22C8` | `0x1C1D00(id)` | `CharLocked`, command `unlockchar` (`0x1DE230`) |
| 92..99 (0x5C+i) | 8 | Movies | `0x1C2070`, `0x1C2378` | `0x1C1D50` | `MovieLocked`, `unlockmovie` (`0x1DE268`) |
| 101..164 (0x65+i) | 64 | Arena Art | `0x1C20C8`, `0x1C2270` | none named (see below) | `ArenaArtLocked` |
| 166..341 (0xA6+i) | 176 | Concept Art | `0x1C2120`, `0x1C2320` | `0x1C1E00` | `ConcptArtLocked`, `unlockartwork` (`0x1DE2A0`) |
| 343..358 (0x157+i) | 16 | Photos | `0x1C2178`, `0x1C2428` | `0x1C1E58` | `PhototLocked`, `unlockphotos` (`0x1DE2D8`) |
| 360..374 (0x168+i) | 15 | Maps: Versus arenas (arena select checks bit 0x168 + arena) | `0x1C2018`, `0x1C23D0` | `0x1C1CA8` | `MapLocked`, `unlockmap` (`0x1DE1F8`) |
| 382, 383 | 2 | the port's: Survival portal opened, Survival unlocked (file 0x30 bits 30, 31) | port | port | (not the game's) |
| word 12 (file 0x34) | flag | MK2 unlocked (Kontent's row 5 needs it: `0x1C1EC8` `== 1`) | | `unlockmk2` `0x1C2480`, cheat `0x1C1EB0`; set by default on PAL (`0x1C18C0`, `*0x4E5CAC`) | `unlockmk2` |
| word 13 (file 0x38) | flag | Scorpion playable in the story (`0x5D85B4`) | select `0x13B4C8` | ending `0x1D3710` (Kung Lao), cheat `0x1D9C78` (+ bit 88) | |
| word 14 (file 0x3C) | flag | Sub-Zero playable in the story (`0x5D85B8`) | select | ending (Liu Kang), cheat `0x1D9C48` (+ bit 82) | |
| word 15 (file 0x40) | flag | `0x5D85BC`: Ko-op may pick the same fighter twice | select `0x13BC10`, `0x13CCD0` | ending with 82/88 | |

Bits 2..81, 85..87, 91, 100, 165, 342, 359, 375..381 are not used by the game (likely; no accessor reaches them).
- Kontent's categories (screen `0x5CA608`, its +0x174 = category = the row 0..3, `0x1382E8`): category c has the list
  rebuilt by `0x13AB20` (c 0), `0x13ABF0` (1), `0x13ACC8` (2), `0x13AD88` (3) into `0x5CAEB0 + c*0x2C0`, counts
  `0x5CBC70 + 4c`, sizes `0x4AFD80` = {64, 176, 8, 16}; the title is text **1507 + c** (`0x5E3 + c`; 1509 for c 2),
  with `"%s -- %d / %d"`. So: **1507 Arena Art (64), 1508 Concept Art (176), 1509 Movies (8; its title prints "/ 4"),
  1510 Photos (16)** (names certain from the script strings and the bit ranges; the text words were not read, there is
  no text export on disk). Rows 4..6 are not lists: row 5 opens MK2 when word 12 is 1; rows 4 and 6 are a popup
  (`0x1313C0`) and Back (guess: Kredits is one of them, text 1512 is in the port's label table among Kontent's).
- Versus fighters: the select's roster `0x4B0A10` = ids 83 Baraka, 89 Kitana, 88 Scorpion, 1 Kung Lao, 0 Liu Kang,
  82 Sub-Zero, 90 Johnny Cage, 84 Reptile (name text 1660 + id). Bits 0 and 1 are set by default (list `0x579E10`);
  the other six need their bit. `unlockendofgame` (`0x1C2498`) sets 82 when player 1 is Liu Kang, 88 when Kung Lao.
- Defaults (`0x1C18C0`, a new file and every boot path `0x141648`/`0x141840`): bits 0, 1; maps 0..5; movies 4..7
  (word 3 bits 0..3); photos 0..15 (all); MK2 on PAL. So Photos are always complete and only 9 maps, 4 movies, 6
  fighters, 64 + 176 art are earned.
- Where they are earned (likely): a per-room table in the ELF at `0x579FB2`, 0x82 = 130 rooms (`0x1C3D48`) x 30
  bytes (0xFF = none): bytes 0..8 Arena Art, 9..16 Concept Art, 17 a character id, 18 a map, 19 a movie, 20..26 photos
  (`0x1C2570`/`0x1C2D80` test them: "is anything of this room still locked", used by the pause screens `0x19xxxx`,
  `0x1Axxxx`, `0x1Bxxxx`). Over all rooms it holds all 64 Arena Art, all 176 Concept Art, fighters {82, 83, 84, 88,
  89, 90}, maps 6..14, movies 0..2, no photos. Arena Art has no named setter: the actor message 0x215 in `0x1ABF80`
  calls the raw setter `0x1C1D00(bit)` (a pickup carrying an absolute bit: guess, that is how Arena Art is given).
- `0x1C1188` compares two unlock blocks over exactly these ranges (fighters 82..84, 88..90 as masks of word 2; maps
  6..14; movies; arena art; concept art; photos): "did anything unlock" (guess: the new-Kontent notice or save prompt).
- The real save: fighters 0, 1, 82, 88 (Sub-Zero, Scorpion: 2 of 6), maps 0..5 (6 of 15: none earned), movies 0, 1,
  4..7 (6 of 8), Arena Art 0 of 64, Concept Art 26 of 176 (22..28, 43..47, 51..53, 61..64, 110..113, 134, 160, 171),
  Photos 16 of 16, MK2 1, story flags Scorpion 1, Sub-Zero 1, same-fighter 0, port bits 382 and 383 set. Consistent
  with a debug-menu/cheat save (both story flags without the matching wins).

## 3. What the "World data" block really is (likely)

0x5B9010: up to 400 records of 8 bytes `{u32 room, u32 object name CRC}`, then the count (u32) at +0xC80 (file
0x1324). Filled by `0x11A9F8` (object scripts: breakables, containers, `breakcontainer`/`containervase`) when an object
with +0x18 set is broken or opened, looked up by `0x11B4F8`: the objects that stay broken or opened for good (the
containers that gave their Kontent, likely). Reset by `0x119B70(1, 0xFFFF)`. The real save: count 18, rooms 0x60,
0x62..0x65, 0x49, 0x40, 0x90, ... Unused records are not zero (cleared by `0x11B410`, not to 0), so read only `count`.
Proposed rename in `config/save_format.json`: "Header" -> "Unlocks", "World data (unlocks)" -> "Opened objects".

## 4. Proposal for the launcher

- **Time column**: `t = u32 at slot +0x00`; show the game's own `"%dh %dm"` (h = t / 216000, m = (t % 216000) / 3600)
  so it reads as the Load Game list does; a tooltip or detail line with h:mm:ss (`(t % 3600) / 60` for seconds), as
  the card label at +0x04 has it. Sort key for "most played": +0x00. No date exists; "last saved" can only be the
  file time (one for all slots) or the port's `continue.txt`.
- **Unlocks view** (read-only first; per file, not per slot: deleting a saved game keeps them):
  | group | source | count shown | real save |
  |---|---|---|---|
  | Fighters (Versus) | ids 82, 83, 84, 88, 89, 90 | n / 6 (+ Liu Kang, Kung Lao always) | 2 / 6 |
  | Arenas (Versus) | bits 366..374 (360..365 default) | n / 15 | 6 / 15 |
  | Movies | bits 92..99 | n / 8 | 6 / 8 |
  | Arena Art | bits 101..164 | n / 64 | 0 / 64 |
  | Concept Art | bits 166..341 | n / 176 | 26 / 176 |
  | Photos | bits 343..358 | n / 16 | 16 / 16 |
  | Extras | word 12 MK2; words 13, 14 Scorpion / Sub-Zero in the story | yes / no each | yes, yes, yes |
  | Wu Shi Recomp | bit 383 Survival Mode (bit 382 portal) | yes / no | yes |
  Fighter names from the roster ids (Baraka, Kitana, Scorpion, Sub-Zero, Johnny Cage, Reptile) are fine to write in
  the launcher; item names of the art and movies are not known (game text not exported, and the lists are pictures).
- **Reset the unlocks** becomes possible: write the defaults of `0x1C18C0` (bits 0, 1; 360..365; 96..99; 343..358;
  word 12 = 1 on PAL) and keep the port's bits 382/383 unless the user asks; the opened-objects block can stay (it
  only keeps containers open). Test on a copy of a real save before offering it.
- "Where to find" per level (the room table `0x579FB2`) is game data: read it from the player's ELF at run time if
  ever wanted, never commit it.

## Open

- The English words of texts 1507..1513 and of Kontent's rows 4 and 6 (an `MKSM_TEXT_EXPORT` run gives them).
- Whether +0x00 ticks per frame at 50 Hz in PAL mode.
- The exact giver of Arena Art (message 0x215 is a guess).

## Done (2026-12-18)

The parts are named Unlocks, Options and Opened objects (`config/save_format.json`, `launcher/src/save_format.h`); the
slot's time and the unlock groups are in both; the launcher's Saves page has a Time column ("0h 13m", h:mm:ss in a
tooltip) and an Unlocks section (n of total per group, the four flags); `tools/save_tool.py info` prints both.
