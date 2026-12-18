# The controller-disconnected box: flow, sounds, Shao Kahn's voice (2026-12-18)

Static reading only (disassembly of `game/SLES_535.24`, the private Ghidra export in `mksm-decomp`); nothing was run,
nothing built. Goal: (a) the paused world behind the "Controller %d has been disconnected" box, (b) a game sound when it
appears, (c) a Shao Kahn taunt when it appears.

## 1. The flow

### Detection (high)

- `scePadGetState` stub `0x206CC0` has one caller: the pad driver's per-port update **`0x273200`** (the "shellPad"
  object; `+0x118/+0x11C` port/slot, state machine at `+0x124`, the pad kind at `+0x12C`: state 0 or 7 (disconnected)
  clears `+0x124` and `+0x12C`).
- The game's "is this port connected" test is **`0x2C71D8(0x6B4630, port)`** (pad manager object `0x6B4630`): returns 0
  when the port's bit in the manager's connected mask (`*(0x2C7920() + 0xC)`) is clear **and** the port's miss counter
  (byte `0x6B4630 + port*0x98 + 0x2F`) is above 5 (so a few frames of grace). Port 2 means "any" (its own counter at
  `+0xA`). The manager is updated by `0x2C6B40(0x6B4630)`.
- The places that call `0x2C71D8` and open the box when it returns 0:
  - `0x190588` (the in-game menus' input, pause list etc.): player 1's port (`0x2C6F48(0)`), then player 2's in a
    two-player mode (`0x1666F8`, `0x2C7098(1) == 1`).
  - `0x2C6F48(player)` (the player -> port getter, used everywhere in play): when the player's port is assigned
    (`*0x50BEE4[player*2]`) and not connected it polls the manager 5000 times and, still disconnected, opens the box.
    This is the path of normal play. (`0x2C65C0` is the same for the "press a button to choose the pad" state.)
  - `0x13xxxx` front end (`FUN` around pseudo_0013 line 5555, screen `0x5CA578` with `*0x5CA5AC` 1 or 2: ports 0, 1),
    `0x378AF0` (the screen manager, front end): **the box also opens in the front end**, where there is no world.

### The box (high)

**`0x2C5C18(player, port)`** (end `0x2C6148`, first word `0x27BDFC10` `addiu sp,sp,-0x3F0`), the modal
controller-disconnected box. One call = one box: it does not return until the pad is back and Cross is pressed and
released. Its steps (return addresses = jal + 8):

| jal | call | what |
|---|---|---|
| 0x2C5D30 / 0x2C5D3C (loop x4) | `0x2416A0`, `0x24C510` | 4 empty frames (the frame renderer, the packet send): the dark void starts here |
| 0x2C5D80..0x2C5D98 | `0x225128`, `0x226E88`, `0x305490` | display mode reset (pending `*0x6F6340`), set-up |
| 0x2C5DC0 / 0x2C5DCC (loop x4) | `0x2416A0`, `0x24C510` | 4 more empty frames (only when `*0x4E5CAC == 0 && *0x52B010 == 0`) |
| 0x2C5E2C / 0x2C5E54 | `0x475BC8` (sprintf) | system message 1 (`*0x4E5CAC == 0`) or 2 (else), `%d` = port + 1 |
| 0x2C5F48 | `0x1A2D30` | returns `*0x4C4C88`, the world's pause flag |
| 0x2C5F5C | `0x1A2C90` | only if the world was not paused: pauses it (`*0x4C4C88 = 1`), **stops the SPU sound effects** (`0x37BA90` -> `0x2721E8`, two "all voices" commands to the SFX driver), pauses the streams (`0x34D560(1)`), the ambient emitters (`0x317868(0x6FA960, 2)`), `0x120EC8(0x5BB1E0)`, `0x318D38` |
| 0x2C5F64 | `0x212AD8` | stops the vibration |
| 0x2C5F88 | `0x378530` | opens the screen manager's clip (the box's 2D), `*0x513D34 = 0x378440` (the 2D callback of `0x2F8F98`) |
| **0x2C6020** | **`0x2F8F98`** | **the per-frame loop: the box frame** (rect 0x96, 0x82, 0x168, 300) |
| 0x2C602C | `0x2C6B40(0x6B4630)` | pad manager update |
| 0x2C6048 / 0x2C6060 | `0x2C71D8`, `0x2C7570` | connected? and Cross edge (`& 0x40`) |
| 0x2C6074 | **`0x12AAF8`** | the accept sound (id `0xCC85FB4A`) when Cross is taken |
| 0x2C6094 | `0x319CB8(0x6FA978)` | the sound system's update (when `*0x4F4E70 == 0`) |
| 0x2C60B4 | `0x2C7628` | waits for Cross to be released |
| 0x2C60D0 | `0x3784D0` | closes the clip, `*0x513D34 = 0` |
| 0x2C60E0 | `0x1A2D00` | only if it paused the world: resumes the streams (`0x34D560(0)`), `*0x4C4C88 = 0` |
| 0x2C60F4 | `0x2C7930` | clears the port's button words |
| 0x2C610C | `0x306900` | (restores the display; not read) |

### Its frames: the same path as the save box (high)

The loop's frame is drawn by **`0x2F8F98`**, the same system dialog drawer as the save box (`0x216B70 -> 0x2F8F98`).
Inside it the frame renderer is called once, **`jal 0x2416A0` at `0x2F974C`, returning to `0x2F9754`**, then the 2D
callback (`jalr $a0` at 0x2F9774: `*0x513D34` = `0x378440`, the screen manager's clip render), `0x20F0A0`, the packet
`0x24C510` (0x2F97A0). So **the return address is the same `0x2F9754`** as for the save box; the port's
`frameRendererBefore/After` (`kBoxFrameReturn`) and `drawSaveBackdrop` (hook on `0x378440`) only need a second
condition besides `g_cardWriting`: "inside `0x2C5C18`".

Two things differ from the save box:

- The box also opens **in the front end** (callers `0x378AF0`, the `0x13xxxx` screen, front-end Options): there the
  world must not be drawn. Use the port's `kFrontEndRunning` (`*0x52B01C == 1`) to skip, or only when the box was
  opened from play (`*0x4C4C88` was 0 at entry, i.e. `0x1A2C90` ran, or the room watcher says a room is loaded).
  UNCERTAIN which is cleaner; `kFrontEndRunning` is what the presence already trusts.
- The 8 empty frames before the loop (`0x2416A0` called directly from `0x2C5D30` and `0x2C5DC0`, returns
  `0x2C5D38` / `0x2C5DC8`) are not box frames; they draw nothing but the frame (the void flashes for 4-8 frames).
  The world steps can be run after those calls too (return addresses `0x2C5D38`, `0x2C5DC8`) to hide the void
  completely; the 2D clip is not open yet then, so no darkening there unless drawn by the port. Note the second group
  follows `0x225128`/`0x226E88`/`0x305490` (display reset); UNCERTAIN whether the world draws correctly right after it.

### Hook points

- **"The box has just appeared"**: entry of `0x2C5C18` (`$a0` player, `$a1` port) is the earliest, once per box.
  For a sound, **not at the entry**: `0x1A2C90` at 0x2C5F5C stops every SPU sound effect a few frames later (and
  pauses the streams). Play it after that: e.g. at the entry of `0x212AD8` with `$ra == 0x2C5F6C`, at `0x378530` with
  `$ra == 0x2C5F90`, or on the first `0x2F8F98` call with `$ra == 0x2C6028` (the first box frame: the box is on
  screen). The latter is the visually right moment.
- **"The box closed"**: exit of `0x2C5C18` (its `jr $ra` at 0x2C6140; a GuestHook with end `0x2C6148` gives an
  "after"), or `0x3784D0` with `$ra == 0x2C60D8` (clip closed, before the world resumes).
- Suggested: `GuestHook{0x002C5C18, 0x002C6148, 0x27BDFC10, "the controller-disconnected box"}` with before/after
  counting an atomic like `g_cardWriting`, and the existing frame renderer / clip hooks testing either counter.

## 2. A sound when the box appears

### The game's 2D sound call (high)

**`0x31C600`**: `$a0` = `0x6FA978` (the sound system), `$a1` = the sound id, `$a2` = 0 (position: none),
`$f12` = 1.0 (volume), `$f13` = `$f14` = `$f15` = 0, **`$f16` = -1.0** (read as "no volume override": for an SPU sound a
negative value becomes 1.0; a value >= 0 takes other paths), `$f17` = 0. Returns the handle in `$v0`, 0 when nothing
played. It looks the id up in the **definitions of every loaded bank** (see 4) and plays it through `0x31A108` (an SPU
sample on the SFX player `0x757590`, or a stream on `0x757180`). It does nothing while `*0x4F4E70 != 0` (sound off,
e.g. during a load), and an SPU sample also not while `*0x4F4E74 != 0`.

The game's one-line wrappers (`0x12A9F0`..`0x12AD70`, each `0x31C600(0x6FA978, id, 0)` with the floats above) are
front-end sounds; three of them are also the in-game menus' sounds (`0x190588`, the pause list's input, plays them
directly): **`0x52885F7B`** move (`0x12A9F0`), **`0xCC85FB4A`** accept (`0x12AAF8`, `*0x52ACF8`), **`0x87F33932`**
back (`0x12AB50`, `*0x52ACFC`). `*0x52AD00` (move) points to `0x12AA48` (`0xFA86B039`) or `0x12AAA0` (`0x9015361D`).
`0x12ACB0` = `0x4B3EB1CB` (kept in `*0x4AE940`, stopped by `0x12ADD0`).

Caution for the port's `callGameFunctionF`: it sets `$f12` and `$f13` only. `0x31C600` reads `$f14..$f17` too, so set
`f14 = f15 = f17 = 0` and `f16 = -1.0` (and restore them) or call a wrapper that sets them (only the ids above have
one).

### Recommended sound: the in-game message box's "appear" sound `0xC3745D1C` (high that it is that; medium-high that it is resident in every level)

The in-game message manager (`0x5D0E20`; tutorial bands, the game-over Continue/Quit box, the "Activate" prompts)
plays **`0xC3745D1C`** through `0x31C600` when a message box comes up: in its update `0x17DE08` (pseudo line: when
`+0x6BC == 1` and `+0x6C8 == 1`, after stopping the voice slot with `0x318D38`) and in `0x17E968` (when the box opens,
`+0x6CC == 0`), and in `0x1DD700` (a timed notice ending). It is the game's own "a box has appeared in play" sound,
used in every level that shows a message, so it is in a bank loaded in play (UNCERTAIN which one; most likely
`SOUND_BANK_SHARED`; check with the lookup in 4). Call: `0x31C600(0x6FA978, 0xC3745D1C, 0)`, floats as above.

Other in-play candidates: `0xCC85FB4A` (the in-game menu accept, already played by the box itself when Cross is taken,
`0x2C6074`), `0x52885F7B` (menu move), `0x34710DBA` (the Moves page's purchase / pickup chime, `0x19DA20`,
`0x120C70`). In the front end the same box can open; `0xC3745D1C` may not be loaded there (then `0x31C600` returns 0
and nothing plays, no harm) and the front-end wrappers (`0x12AAF8` accept etc.) are.

When to call: after `0x1A2C90` (it stops every SPU sound effect: `0x37BA90` -> `0x2721E8`), so on the first box frame
(`0x2F8F98` entered with `$ra == 0x2C6028`) or at `0x212AD8` with `$ra == 0x2C5F6C`. The loop runs the sound system's
update `0x319CB8(0x6FA978)` every frame, so a sound started there plays out.

## 3. Shao Kahn's voice

### Where the game's voices live (high)

The sound system `0x6FA978` has named bank slots (names hashed by `0x20CB98`: CRC-32 with the standard reflected
table at `0x4EEA90`, initial value 0, no final xor; e.g. `SOUND_BANK_NULL` = `0x871111EC`):

| slot name (ELF strings 0x484CC0..0x484E10, 0x48E100, 0x48E318) | hash |
|---|---|
| SOUND_BANK_SHARED | `0xA72E311B` |
| SOUND_BANK_SHARED_VS | `0x739BD55A` |
| SOUND_BANK_FRONTEND | `0x662B367D` |
| SOUND_BANK_PLAYER_1 / _2 | `0x81AEE00C` / `0x18A7B1B6` |
| SOUND_BANK_ARENA | `0x8A803821` |
| SOUND_BANK_ARENA_MUSIC | `0x5DA6A07C` |
| **SOUND_BANK_ARENA_VO** | **`0xAECADCD8`** (the level's voice bank) |
| SOUND_BANK_SHARED_MUSIC | `0x68765D43` |
| SOUND_BANK_SHARED_VO | `0x679A8915` |
| SOUND_BANK_ENEMY_1..4 | `0x48BBDD89`, `0xD1B28C33`, `0xA6B5BCA5`, `0x38D12906` |
| SOUND_BANK_SCORPION | `0x497F52A7` |
| SOUND_BANK_CHAR (pseudo slot: the actor's own bank) | `0x2E24BA3C` |
| SOUND_BANK_NULL (no bank: search all) | `0x871111EC` |

The level scripts' voice command is **`vosound`** (name at `0x58D120`, handler **`0x3192C8`**; `soundeffect` at
`0x58D110` -> `0x319168`): parameters sound id, bank name hash, actor flag. If no voice is playing (`*0x518C08 == 0`,
the single voice slot) it sets `*0x52C124 = 1`, resolves the bank (`SOUND_BANK_CHAR` -> the actor's bank index byte at
actor `+0x5809` (`0x5E9289 + index*0x33C0`), else `0x31C3E0(0x6FA978, nameHash)`, -1 for NULL or a missing slot) and
plays: bank < 0 -> `0x31C600(0x6FA978, id, 0)`; else **`0x31AA00(0x6FA978, bank, id, 0)`** (same floats: f12 1.0,
f13-f15 0, f16 -1.0, f17 0); the handle goes to `*0x518C08`, then `*0x52C124 = 0` (disassembly 0x3193E4..0x31946C).

**The game's own random picker (high): `0x31AA00`** resolves `id` as a **variation group** of the bank `bank`: the bank
entry's `+0xC` points to `{count, records...}`, a record is `{group id, takes n, cursor, take ids[n]}` (12 + 4n bytes).
It plays `takes[cursor++]`; when the cursor reaches n it shuffles the takes with the game's `rand` (`0x37B690`) and
makes sure the first of the new round is not the take just played (a shuffle bag), then looks the chosen take up in the
same bank's definitions and plays it through `0x31A108`. So calling `0x31AA00` with Shao Kahn's taunt group id and its
bank index plays a random take exactly as the game does. `0x31C600` does **not** know groups (definitions only).

### Shao Kahn's ids (from OpenShao's Xbox research; the ids are name hashes, Scorpion's `0x12F19BF6` matches on both, so these are expected on the PS2: UNCERTAIN until checked in a run)

None of them is a constant in the PS2 ELF (searched in the whole pseudo-C): they come from the level data (scripts,
animation events), inside the compressed `GAMEDATA.WA?` files (a raw byte search found only chance matches in audio).
All belong to **Kahn's Arena, room 73**:

| id | what (OpenShao) | how played | bank |
|---|---|---|---|
| **`0xFEDCADEA`** | **Shao Kahn's battle taunt group** ("first taunt ... with its gesture": his taunt animation) | a banked voice request (`0x31AA00`-type: group) | the bank given by the event; UNCERTAIN: his character bank (`SOUND_BANK_CHAR` -> an `ENEMY_n` slot) or `ARENA_VO` |
| `0xAE718768`, `0x9311AED8` | two unused "challenge" taunt takes (definitions in the same bank, outside the group) | OpenShao substitutes them once | same bank as `0xFEDCADEA` |
| `0x213172C8` | "get up" taunt (while the hero is knocked down) | OpenShao substitutes at a taunt cue | same bank |
| `0x56E516CA` | a Shao Kahn group played by the script `vo_shang` (vosound, bank `ARENA_VO` `0xAECADCD8`, actor flag 62) | vosound -> `0x31AA00` | `SOUND_BANK_ARENA_VO` |
| `0x8D3BE233` | the same family, actor flag 58 | vosound | `SOUND_BANK_ARENA_VO` |
| `0x584D7D7D`, `0xC4F60FC3`, `0xEA6DA16D`, `0xD9F33F7B` | unused Ko-op "Shao Kahn commands" takes (address both monks) | OpenShao adds them | `SOUND_BANK_ARENA_VO` |

The whole list of the taunt group's takes is not readable statically (bank data); at run time it is the record of
`0xFEDCADEA` in its bank's group list (section 4). No game table of Shao Kahn taunts exists in the ELF; the "list" is
that group record and the game's picker is `0x31AA00`.

Related, not Shao Kahn (UNCERTAIN who speaks): OpenShao's Survival plays announcer-style lines by plain id
(`0x6B3A3469` mode announce, `0x5AFBC61B` "How long will you survive", `0x396797D8` "Survive this", `0xD5FEA8B2` level
one) in the Survival rooms only.

### Residency: only in his arena (high for the mechanism, medium for the exact banks)

`ARENA_VO` and the enemy banks are per level: they are loaded with the room set of Kahn's Arena (room 73) and replaced
in other levels; the shared banks (`SHARED`, `SHARED_VO`) are the only ones loaded everywhere in play, and none of the
ids above is known to be in them. So **a Shao Kahn taunt is playable only while Kahn's Arena (and possibly a Versus
match with Shao Kahn, if his character bank is the fighter's bank there: not checked) is loaded**. Elsewhere the play
call returns 0 and nothing sounds (no crash: both lookups simply fail).

Options for every level, by cost:
1. Fallback: play the taunt group when it is found (4), else the message box sound `0xC3745D1C` (2).
2. Bring the voice in: decode the clips from the disc at install (the banks of room 73 in `GAMEDATA.WA?`, compressed;
   format not studied) and play them on the host's audio, beside the game. Not a game call; large work.
3. Nearest in-game alternative always resident: none found with a villain's voice. The narrated message voices
   (`0x1E71B8(textId)` = `*(*0x5E3A6C + 4*textId)`, the voice of a caption text) and the tutorial lines are per level
   too.

## 4. Telling whether a sound or group is playable now (high)

Walk the sound system as `0x31C600` / `0x31AA00` do (all guest reads):

```
sys = 0x6FA978; n = *(sys + 0xC); banks = *(sys + 0x14)          // n slots of 0x18 bytes
slot i: e = banks + i*0x18
   *(e+0)   slot name hash (table in 3)
   *(e+4)   header (0 = nothing loaded in the slot); definition count = *(header + 0x18)
   *(e+8)   definitions, 0x1C bytes each: +0 id, +4 sample/stream index, +8 volume (float), +0x10 category,
            +0x15 SPU sample flag (0 = streamed), +0x16 stream kind, ...
   *(e+0xC) groups: word count, then records {id, n, cursor, takes[n]} (12 + 4n bytes)
```

- A plain id is playable with `0x31C600` when some slot with a header holds a definition with that id.
- A group is playable with `0x31AA00(sys, i, groupId, 0)` when slot i (header nonzero) has a record with that id; its
  takes must be definitions of slot i.
- `0x31C3E0(0x6FA978, nameHash)` returns a slot's index by name (-1 if none or `SOUND_BANK_NULL`).
- The port can read the takes of `0xFEDCADEA` from the record and pick itself, but calling `0x31AA00` with the group
  keeps the game's own shuffle.

Voice etiquette (as vosound does): play only when `*0x518C08 == 0` (no voice in the slot; the box's `0x1A2C90` calls
`0x318D38`, which stops that stream (`0x2710D0`: `0x41C738(h)` then `0x41C780(h, 0)`; `0x41C780(h, 1)` is the pause
used by `0x34D560`) without clearing `*0x518C08`, so the slot may still read non-zero for a moment: UNCERTAIN, check,
or skip the test), set `*0x52C124 = 1` around the call (a tag the stream creation `0x270D50` passes on; UNCERTAIN meaning,
probably the voice category), store the handle in `*0x518C08` only if the game should treat it as its voice (then
`0x318D38` and the next vosound see it), else keep it to yourself. The box's `0x1A2D00` resumes the streams of the table
`0x723D38` only (not a stream started during the box), so a long taunt keeps playing after the box closes: harmless.

## Summary

- Box: `0x2C5C18(player, port)` (end `0x2C6148`, first word `0x27BDFC10`), opened by `0x2C6F48` / `0x190588` / the
  front end when `0x2C71D8(0x6B4630, port)` returns 0. Its frames go through `0x2F8F98`, whose frame renderer call
  returns to `0x2F9754`, the same as the save box: gate the existing world/darkening hooks on "inside 0x2C5C18" too,
  and not in the front end (`*0x52B01C == 1`). Its 8 lead-in frames (`0x2416A0` returning to `0x2C5D38`, `0x2C5DC8`)
  are bare.
- Appeared: first `0x2F8F98` call with `$ra == 0x2C6028` (after `0x1A2C90` stopped the SFX). Closed: `0x2C5C18`'s exit.
- Sound: `0x31C600(0x6FA978, 0xC3745D1C, 0)`, f12 1.0, f16 -1.0, others 0: the in-game message box's own appear sound.
- Shao Kahn: taunt group `0xFEDCADEA` (+ takes `0xAE718768`, `0x9311AED8`, `0x213172C8`), ARENA_VO groups
  `0x56E516CA`, `0x8D3BE233` and Ko-op takes; all only loaded in Kahn's Arena (room 73). Play a group with the game's
  shuffle picker `0x31AA00(0x6FA978, slot, groupId, 0)` after finding its slot (section 4); elsewhere fall back.
