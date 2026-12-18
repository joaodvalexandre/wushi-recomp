# Ko-op: which player owns a button prompt (2026-12-18)

Read-only reverse engineering from Ghidra's pseudo-C export (`mksm-decomp/pseudo`) and the ELF. Nothing was run.
Each claim is marked **read** (seen in code) or **inferred**.

Shared facts used below:
- The players are objects in an array at `0x5E6E40`, stride `0x33C0`, 14 entries (players and other actors); an
  object's `+0x68` is its 1-based slot number in that array (`0x16E310` walks the array and matches entry `i` with
  `+0x68 - 1`) (read). `0x283E08(0x67C890, n)` returns the object of slot `n` (1-based) (read: `0x16E310` calls it with
  `index + 1`).
- `0x2C6F48(playerIndex)` returns that player's pad port from the table `0x50BEE0[index*2]` (`+4` a "pad checked"
  flag) (read).

## 1. Test Your Might

### The TYM state object `0x5CD1D8` (read)

A single global record (one TYM at a time), initialised by the static constructor `0x16E508`, which also registers
the script events `TYMWin`, `TYMWinID`, `TYMFailID`, `setTYMTID`, `TYMFail`, `TYMFailRST` (strings at
`0x576AC0..0x576B00`, handler records `0x5CD228..0x5CD278`).

| Address | Offset | Meaning |
|---|---|---|
| `0x5CD1D8` | +0x00 | cleared at the end (`0x16E310`) |
| `0x5CD1DC` | +0x04 | **player index of the TYM (0 = player 1, 1 = player 2)**: set at start to `player+0x68 - 1`; not cleared at the end (stale until the next TYM) |
| `0x5CD1E0`..`0x5CD1E8` | +0x08..+0x10 | meter min, max, scale (floats; `0x5CD1E8` = the target given by the script) |
| `0x5CD1F0` | +0x18 | frames since the last mash press |
| `0x5CD1F4` | +0x1C | **TYM running** (1 from the start until `0x16E310` clears it at win or fail) |
| `0x5CD1F8` | +0x20 | result decided (1) |
| `0x5CD1FC`, `0x5CD200` | +0x24, +0x28 | decay rate, gain per press (floats) |
| `0x5CD204` | +0x2C | frames left (`0x18CEA8` draws `frames/60` as the countdown) |
| `0x5CD208` | +0x30 | meter steps |
| `0x5CD20C` | +0x34 | meter value (float) |
| `0x5CD218` | +0x40 | success delay before the win event |
| `0x5CD21C` | +0x44 | over the line and confirmed this frame |
| `0x5CD220` | +0x48 | the player's `+0x1C` below `*0x4B7DA4` (hides the HUD, `0x18F900`) |

Accessors (read): `0x16FF80` returns `+0x04` (the index), `0x16FDC0` returns `+0x1C` (running), `0x16FF00` the frames
left, `0x16FF38` "meter over the target", `0x16FFA0` the player's `+0x1C` ratio.

### Start, update, end (read)

- **Start** `0x16FE00(player, steps, target, frames)`: only when the arming flag `*0x4B7D8C == 1` (then cleared);
  sets `+0x04 = player+0x68 - 1`, `+0x1C = 1`, resets the meter. Called only from the script interpreter `0x1ACA88`
  (a script command; `a0` is the player object).
- **Per-frame update** `0x16DF78(0x5CD1D8)` (through the thunk `0x16FD80`, called by `0x1D6C50`, the in-game tick):
  while `+0x1C != 0` it reads **only the TYM player's port**: `0x2C7570(0x6B4630, 0x2C6F48(+0x04))`; any face button
  (mask `0xF0`: Triangle, Circle, Cross, Square) is a mash press, L1/R1 (mask `0x0C`) confirms (win if over the
  target, else fail). Out of time: fail.
- **End** `0x16E310(state, index, event)`: event `0xD8` fail, `0xD7` win (after the `+0x40` delay); restores the
  player (`0x283E08(0x67C890, index+1)`), then clears `+0x00` and **`+0x1C`**.
- Reset `0x16FA08(0x5CD1D8)` from `0x18FA18` (the HUD reset, also clears `0x4BBDEC`, `0x4BBDF0`) and `0x1DEC70`.

### The HUD side (read)

- The TYM HUD widgets' callbacks: `0x18F848` shows its widget only when `0x16FF80() == 0` (player 1's side),
  `0x18F8A0` only when it is `1` (player 2's side), both through `0x18F900`, which also hides the widget unless the
  HUD's TYM flag `*0x4BBDC8 != 0`, the fade counter `*0x4BBDEC >= 2`, `0x16FF90() == 0` and `0x16FDC0() != 0`
  (running).
- The countdown text `0x18CEA8`: x = 0x2D (player 1) or 0x244 (player 2) by `0x16FF80()`.
- Other readers of the index: `0x183F60` (the meter drawing, also reads `0x16FFA0`).

### Answer

Per frame, no hook needed: **a TYM runs while `u32[0x5CD1F4] != 0`; its player index is `s32[0x5CD1DC]`** (0 or 1;
the pad port is `0x2C6F48(index)`, i.e. `u32[0x50BEE0 + index*8]`) (read). The HUD itself is visible a little later
and shorter (`0x4BBDC8`, `0x4BBDEC >= 2`), but the prompt owner is the same. Hook alternatives: `0x16FE00` (start,
`a0` = player object, index = `u32[a0+0x68] - 1`) and `0x16E310` (end, `a1` = index).

## 2. The "R2 Activate / Interact / Pick up" prompt

### How map triggers see the players (read)

The map trigger manager (`pxMapTrig.cpp`, object `0x738D70` through `*0x525530`; triggers 0x110 bytes each, count at
`+0xD480`; event handlers registered by name at `+0xD4B0` (`0x362FB8`), conditions at `+0x149B8`, entries from
`+0x149CC` (`0x362F88`)):

- Every frame `0x1C0AD8` registers each live character of the `0x5E6E40` array as an **activator** record with
  `0x35FEF8(mgr, "char", slotIndex, pos, prevPos)`: 0x60-byte records at `mgr+0x14220`, count `mgr+0x149A0` (cleared
  by `0x360D98` at the end of its pass). Activator layout: `+0x00` name ("char"), **`+0x10` id = the character's slot
  index (0 = player 1, 1 = player 2)**, `+0x20` position, `+0x30` previous position, `+0x40`, `+0x50`.
- `0x360D98` (the manager's per-frame update) runs `0x360A28(trigger, 0)` per trigger, which tests **every activator
  separately**: `0x3608D8` (filters: "char" only, character lists), `0x3603F8` (the volume test, box / sphere /
  mesh, on current and previous position; trigger flags `+0xC -> +0x70`: 4 on enter, 8 on exit, 0x80 while outside,
  0x8000 all players inside, default while inside), then `0x363948`, which evaluates the trigger's condition list
  (`0x360268`) with that activator and queues the activation `0x360F18(trigger+0x70, activator, delay)`. The queue
  keeps one entry per (name, id), so player 1 and player 2 are queued separately.
- `0x361158` fires a queued activation: for each event of the trigger `0x3652D8(event, entry+0x10, ...)` ->
  `0x364E50` -> the handler `vtbl+0xC` called as **`(a0 = handler object, a1 = event record, a2 = activator record,
  a3 = trigger data)`** (read in the disassembly at `0x364F1C..0x364F38`); the handler object's `+0` gets the trigger.
  Triggers fired by scripts (`activatetrigger`, `0x3619B0`, `0x361B30`) pass the dummy activator `0x74E0C0`
  (id -1).

### The prompt (read)

- The "messagetext" event (name `0x576F20`, handler object `0x5D19C0`, vtable `0x576F30`) has the handler
  **`0x180798(a0, a1 = event, a2 = activator)`**: it enqueues the message manager request from the event's data
  (`*(a1+8)`: `[0]` text id (60 Activate, 68 Interact, 1 Pick up), `[1]` kind (4), `[2]`,`[3]` x, y, `[4..7]`
  colour, ...). It ignores `a2`, but **`u32[a2 + 0x10]` is the slot index of the player standing in the trigger**
  (-1 when a script fired it).
- With both players in range the trigger fires twice in the frame (one queue entry per activator); the message
  manager merges the second into the same kind-4 slot (re-arms `+0x714`), so the screen shows one prompt.
- The other enqueue path, script command `0x20A` (`0x180668(id, kind)` inside `0x1ACA88`), is the characters'
  **animation-script** interpreter: `0x1ACA88(a0 = character object, a1 = command, a2 = args)`, so there the player
  is `u32[a0+0x68] - 1` (read; which prompts use this path is in the data, inferred rare for R2 prompts).

### Which player's R2 activates (read)

The R2 activation is a trigger **condition**, "actionButton" (name `0x56C760`, condition object `0x5B28F0`, vtable
`0x56C7C0`, registered by `0x10D910`): **`0x10DC08(a0, a1 = activator, a2 = trigger data)`**:
- index = `u32[a1+0x10]`; unless `0x125458(0x5BB5B0, player)` says the character is busy, it sets
  **`*0x4A88EC |= 1 << index`** (the "player is in an R2 trigger" mask), then passes only when **that player's own
  port** (`0x2C7570(0x6B4630, 0x2C6F48(index))`) has R2 (`0x0002`) in its pressed word, no TYM runs (`*0x5CD1F4 == 0`)
  and the character's state `player+0x1E14` is idle-like (< 2, 0x69, 0x76, 0xC6, 0xC7).
- So only the player standing in the trigger activates it, with his own R2; if both stand in it, either one's R2
  works (each activator is tested on its own).
- The mask is used by the characters' input update `0x1EB198` (called per character by `0x1EB5E0`): while its bit is
  set, R2 (`0x2`) is removed from the player's input words `+0x3370`, `+0x3374`, `+0x264` (R2's normal action is
  blocked in range). Accessors: `0x10DB78(index)` returns the bit, **`0x10DB90` clears the mask**, called once per
  frame by `0x1EB5E0` after the character loop.

### Answer

- **Per-frame state for "who can press R2 here": `u32[0x4A88EC]`, bit 0 = player 1, bit 1 = player 2** (read). It is
  set during the trigger pass and cleared by `0x10DB90` after the character update, so sample it in a hook on
  `0x10DB90` (before the clear) and keep that value for the frame (at most one frame late).
- **Who the prompt is for: hook `0x180798`, player index = `s32[a2 + 0x10]`** (0/1; -1 = scripted), text id
  `u32[u32[a1+8]]`, kind `u32[u32[a1+8]+4]`; collect the indices seen each frame (a set: both players when both stand
  in range). For script-command prompts, hook `0x1ACA88` with `a1 == 0x20A`: index `u32[a0+0x68] - 1`.
- Alternative hook for the R2 test itself: `0x10DC08`, index `u32[a1+0x10]`.
- The prompt trigger and the actionButton trigger are probably separate map triggers over the same area (the prompt
  shows without a press) (inferred; it is level data). Both report the same players in practice.
- Room changes (doors, portals) and shrines that take R2 probably go through the same actionButton condition
  (inferred: it is the only R2 condition among the registered condition names; the other pad readers were not
  all checked).
