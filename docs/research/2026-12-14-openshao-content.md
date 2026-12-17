# OpenShao content and saves: what to learn for the PS2 port (2026-12-14)

Read-only research. OpenShao (`D:\Projects\Recomps\OpenShao-main`, GPL-2.0-or-later) is inspiration only: nothing here is
copied, mechanisms are described in our words and the OpenShao files are named as references. Its addresses are Xbox
ones and are not repeated; hooked routines and data are described by role.

Confidence tags: **[code]** read in OpenShao's code; **[inf]** inferred (from comments, naming, or from our own PS2 notes).
PS2 anchors come from `docs/MKSM.md`, `docs/research/2026-12-10-main-menu-continue.md`, `docs/map/inventory.md`,
`tools/save_tool.py` and a string scan of `game/SLES_535.24` (done for this note).

## 0. Ground truth shared by the two versions (why most of this transfers)

- **The campaign state record is the same structure.** [code][inf] OpenShao's per-slot record (0x51AC bytes on Xbox, ours
  0x5430) has the used flag at +0x84, the Ko-op/mode word at +0x88 (0 solo, 1 Ko-op, 2 Versus), the two fighter ids at
  +0xCC/+0xD0, the difficulty at +0xD4, the empty marker (-1) at +0xD8, health-pickup tier at +0xE0 and the skill ranks at
  +0x1C4. These offsets are the very ones our notes found on the PS2 (+0x84, +0x88, +0xC8 map, +0xCC/+0xD0, +0xD4 difficulty,
  +0xD8). The two games share the engine and the save design; only the tail of the record differs in size.
- **Live record plus checkpoint record.** [code] The Xbox keeps two records back to back (live, then the checkpoint copy used by
  death/retry). Our notes show the same: `*0x4D8E70` is "a heap block of two records" and `0x1D2B20` saves the checkpoint copy
  at `cur + 0x5430`. This is the hook for anything that must survive a retry (Monk's totem rule, section 2).
- **Room ids are `area * 32 + map`** on both. [code][inf] OpenShao's room numbers (Foundry 64.., Wu Shi 96.., Forest 136/142,
  Evil Monastery 194, Survival 161..) match the PS2 debug Map Select table in the ELF. A scan of the ELF found the table
  (string pairs "This is map N" followed by the name): map 161..166 = "Survival 2".."Survival 7", 167 "Vs 8", 168 "Practice
  Map 9", 169 "Survival 10", 186 "Survival 27", 187 "Survival 28", 188 "Survival 29", 189 "Survival 31", 191 "Survival 32",
  194 "Evil Monastery - Map 3". **Room 190 (OpenShao's Survival level 9) is not in the PS2 debug list** (it exists in the
  area but is not listed): check that it loads.
- **Script names are CRC-32 ids** (triggers such as the arena exit button, voice banks, sounds) on both. [code][inf] Our
  `MKSM_TRACE_ROOM` and the room tools can reuse OpenShao's observed CRCs as search keys in the PS2 data.
- **Roster, unlock words.** [code][inf] OpenShao's character select keeps a 12-byte-per-slot table (state, name text, id),
  an unlock-key table, a mask table and a block of 13 progress words (0x34 bytes) whose bits are the Versus unlocks. Our
  `installUnlockAll` already works on the PS2 equivalent: table `0x4B0A10` (12 bytes a slot: state, name text, character id),
  words `0x5D8580`, masks `0x4D9B18`, setup `0x13B4C8`. Same design.
- **Retail leftovers shared by both.** [code][inf] An unused unlock-all routine, a hidden 7-row "Nexus" debug list in the
  Select pause, a native difficulty setter that accepts 0, 1, 2 (the menu offers only Normal and Hard), and the nine-plus
  Survival arenas with authored "Level 1..9" banner messages.

## 1. Eight-fighter campaign selection (fighter_selection, campaign_finishers, campaign_moves*, fighter_proportions)

### 1.1 fighter_selection.cpp / .h  (QOL: Eight-fighter campaign selection, Nine-level Survival)

- **Feature.** Single Player and Ko-op open the 8-portrait roster of Versus; the playable set follows the unlocks
  (Kung Lao and Liu Kang always; Sub-Zero from his story flag, Scorpion from his; Baraka and Kitana need the Sub-Zero flag,
  Johnny Cage and Reptile the Scorpion flag; red koin Versus unlocks count for Survival and for Versus). A locked portrait
  shown with Accept opens a small framed popup that says how to unlock it. [code]
- **How.** [code]
  - The roster is the Versus screen driven in "mode 2" (the Versus portraits) while the real Solo/Ko-op mode is kept in a
    private variable; the game's mode word is rewritten only at the moments the callbacks need it (popup Accept/Back, the
    two game-start callbacks). The main menu's highlight and transition clip indices are remapped so Single Player/Ko-op
    animate correctly while the shared roster is up.
  - To make the native roster builder show only the eligible fighters, OpenShao temporarily rewrites the progress-word bits
    (the Versus unlock bits) around the native "accept" call and restores only the changed bits afterwards; it then
    compacts the roster's id list and count and zeroes the state of the others.
  - Story eligibility reads two single-byte flags at the end of the progress block (Sub-Zero and Scorpion), "the same flags
    the story completion and the original character cheats set". The flag test is the whole unlock logic.
  - The difficulty popup is the shared Versus popup, hooked at its builder (identified by return address) so the character
    screen stays drawn behind it. Locked-fighter hint text is drawn by the difficulty module over the native frame.
  - Ko-op confirms the controller port of the player who pressed Accept (port 0 for keyboard-only solo).
- **PS2 find first.** The Versus select object and its table (`0x4B0A10`, setup `0x13B4C8` known); how the select returns the
  chosen ids and the mode word; the main menu's Single Player/Ko-op accept (`0x12F728`-style per-screen input handlers, the
  screen stack at `0x755C98`, the row at `main+0x34` per our Continue note); the two game-start callbacks that read the
  chosen ids (`0x130470` is the Load path; New Game's analog is the difficulty popup callback); the two story flag bytes
  (find by diffing a save after unlocking Sub-Zero and Scorpion, `tools/save_tool.py diff`); the per-fighter unlock bit
  for Versus (`0x5D8580` words, id bit).
- **Cost/risk.** The roster and hint part is low risk and cheap: all in the front end, no gameplay. Playing the campaign
  with an extra fighter is the expensive part (1.2 to 1.4).

### 1.2 campaign_finishers.cpp  (the story gates for extra fighters)

- **Feature.** The story's two Fatality-meter "tutorial" encounters (Evil Monastery Map 3, room 194; Living Forest, room 142)
  need the lead monks' own finisher moves, which the four extra fighters do not have. OpenShao rewrites those encounters so
  extras can finish them: with all players extra, the Multality/Brutality coin pickups upgrade the Fatality meter by a
  tier, the encounter clears when its squads are dead, and the gate opens; in a mixed Ko-op party the story fighter does
  the finisher first and the extra gets the meter afterwards. [code]
- **How.** [code] A small state machine ("attempt") is created when the pickup trigger fires, checked each gameplay update
  (state record, world pointer, both fighter ids, mode word must still match or it resets). Hooks on: the script action
  runner (skips, delays or replaces specific actions of named triggers such as the pickup, tutorial, gate, aftermath),
  the trigger "condition" evaluators (forcing the tutorial and full-meter conditions, suppressing respawns), the
  "set fatality level" helper (called directly to award the tier), the trigger timeline (shortens delays), a pause lock
  (Start/Select removed while the gate sequence runs so a pause cannot leave the gate drawn closed but without collision),
  and a voice cue for the extra fighter. Squad defeat is read from a 20-entry squad history table; the priest's health
  from the room actor table.
- **Maps to.** The campaign-extras item (QOL "Eight-fighter..." says "the Multality and Brutality coins grow the Fatality
  meter and clearing the encounter opens the gate"; this is exactly that).
- **PS2 find first.** The same two rooms' scripts and trigger names (look the CRCs of `_d_multal*`, `_d_fatlvl3_*`,
  `_d_gate01_off`, `_d_complete`, `_d_fat_full`, `_d_respawn16`, `_d_spawn17/18` up in the PS2 trigger tables); the script
  action runner and the condition evaluators; the helper that sets a player's Fatality level; the squad history table.
- **Cost/risk.** High cost, high risk (scripted story). Defer until extras can play a plain room.

### 1.3 fighter_proportions.cpp

- **Fix.** Story animation clips are authored for Liu Kang's skeleton and write his bone translations into other skeletons:
  Kitana's neck and forehead stretch and Johnny Cage's sunglasses collapse. After the actor's per-frame update and before
  the pose is rebuilt, OpenShao restores the fighter's own rest offsets for a short list of named bones (Kitana: chest,
  neck, head, eyebrow, eyelids, jaw; Cage: the sunglasses object, only when collapsed below a quarter of the rest length).
  Only in Solo/Ko-op (not Versus). [code]
- **Maps to.** It is a necessary companion of eight-fighter campaign play on the PS2 too (same animation sharing).
  [inf]
- **PS2 find first.** The skeleton/bone structures (the stride and the name field of a bone; the local translation and the
  rest translation fields) in the PS2 `cPxCharacter::Update`/pose rebuild; our map has `Ps2_Renderer_Character_*` notes in
  `..\mksm-decomp\maps`.

### 1.4 campaign_moves*.cpp / campaign_moves_catalog.h / campaign_moves_database.cpp  (the Moves page for extras)

- **Feature.** The pause menu's Moves page lists the extras' basic attacks, specials, throws, combos and Fatality commands
  (from the Prima guide; reference only, no XP upgrades or video previews); long text is scaled to fit. [code]
- **How.** [code] The game's moves tree is a binary database (magic "M&PD", 0x20 header, 0x30-byte nodes, child lists;
  node types Fighter, Section, Button, Leaf) loaded from a resource event. OpenShao hooks the loader: it parses the file,
  appends four new fighter subtrees (ids in a private range) built by re-using existing localized label/description CRCs
  and adding host-text labels for the rest (a private id range resolved after import), allocates a bigger block from the
  same heap pool (checking free space), and lets the native importer run on the extended copy. Further hooks swap the
  "root" node shown for the active hero, mark guide leaves as reference-only (purchase/learn handlers reject them),
  suppress the cursor for them, and make the skill-rank getters return the Versus tier grants (Versus startup grants attack
  tiers and combo skills; read, never written to the save) so an extra's combos work in the campaign. A caption corrector
  fixes some disc text errors (scene names for Cage's fatality clips; a Reptile throw input repeating the launcher input).
- **Maps to.** The Moves-page part of the Eight-fighter item; it also touches "Restored dialogue" only through text.
- **PS2 find first.** The moves database resource and its loader (search the PS2 data for the "M&PD" word; none was found
  in the ELF itself, so it is a file in the WADs), the node layout, the Moves page code (pause menu is `PauseMenu.cpp`,
  `0x19E098`-`0x1A414C` in our map), the skill-rank getters.
- **Cost/risk.** Medium-high, low gameplay risk (a menu), but needs the extras to be playable first; skip for now.

### 1.5 What the extras need besides the roster (from the hooks above)

- Skill ranks for Versus-only combos: Versus startup grants them; the campaign must grant them through the same getters,
  not through saved progress. [code]
- Actor type must match the selected id at room-ready before any extra-specific rule is applied (OpenShao waits until the
  selection and the loaded actor agree; "the disc callback can run before the actor type reflects this selection"). [code]
- Ids: story fighters 0 (Liu Kang), 1 (Kung Lao), 82 (Sub-Zero), 88 (Scorpion); extras 83 Baraka, 84 Reptile, 89 Kitana,
  90 Johnny Cage. [code] PS2 ids likely the same (the engine's actor type word); check against the ids in the `0x4B0A10`
  table.

## 2. Difficulty (difficulty.cpp/.h, difficulty_hooks.inl, difficulty_progress.cpp)  (QOL: Difficulties Easy, Normal, Hard and Monk)

- **Feature.** The new-game and Survival popup offers four rows: Easy, Normal, Hard, Monk. Easy/Normal/Hard are the game's
  own native values 0/1/2; the retail menu shows only two rows (the popup scrolls two at a time). Monk is Hard plus tuned
  rules. The save lists get a Difficulty column. [code]
- **Easy.** The native setter already takes 0 (the PS2 note: setter `0x1DB300(cur+0xD4)` selects the tuning table at
  `0x682B80` for 0, 1, 2). So Easy is a menu problem, not a gameplay one; OpenShao also scales incoming damage by 0.6 on
  Easy on top of the native tuning. [code][inf]
- **Monk rules.** [code] Native value 2 plus: incoming damage on the heroes x1.6 (guarded chip damage left native, so blocking
  stays the defense); healing x0.2 (pickups and kill rewards, full restores cancelled, revivals native); experience x0.35
  (setter, kill chain, combo bonus, Ko-op team attack, the pickup popup shows the scaled value); the AI's shared
  attack-admission delay and history expiry (two globals) changed; extra enemies appended to the spawn manager's encounter
  records (never in the tutorial room, Tombs Map 8, or beyond what the actor pool and the object heap can take;
  a heap check reads the heap's free list); return points: no map checkpoint until the first "totem" (save shrine)
  save, death/retry restores totem health and rolls back the visited-room set.
- **Storage.** [code] Monk is stored as difficulty 3 in the save record (the native loader does not know it), normalized to
  2 right after the record is copied into the live state, and re-stamped to 3 in the slot after a native write (before
  the CRC/signature is computed, since both hooks run around the native copy-in/copy-out). The totem data (rooms cleared,
  heroes' health) is kept in a sidecar next to the saves, keyed by global slot and a hash of the record (so a copied or
  edited save loses its clearance instead of mis-restoring). Format: 8-byte magic, count, hash, then fixed entries; a
  damaged file is renamed aside.
- **How (hook points by role).** Difficulty setter; the 4-row selector builder; popup input/draw; damage dealing function;
  health setter and add-health function; experience setter and the direct-gain sites; encounter activation (the
  callspawn family funnels through one function); slot copy-in and copy-out; checkpoint restore; the "map checkpoint"
  function; the save-list row text draws (identified by return address).
- **PS2 find first.** (1) The popup builder and its row table (the new-game "Select difficulty (Normal, Hard)" screen of
  our notes) and what callback passes row to `0x1DB300`; (2) the tuning table at `0x682B80` (confirm entry 0 is a sane Easy);
  (3) the damage function (hit applied to a hero), the health setter, the experience setter; (4) the spawn manager and the
  encounter activation function. Reuse `0x1DAA18` (copy slot to live) and `0x1D2618`/`0x1D2B20` (save) as the Monk hooks.
- **Cost/risk.** Easy visible: low cost, low risk (a table and a callback). Monk: medium cost, medium risk (the
  enemy reinforcement part is the risky one: heap and actor pool limits; start without it).
- **Our bug exposure.** Writing a difficulty of 3 without normalizing would index outside the tuning table. [inf] Never store a
  value the native code does not read.

## 3. Ed Nexus (ed_nexus.cpp, ed_nexus_hooks.inl, ed_nexus_progress.cpp, ed_nexus_sequence.h) and the Survival modules

### 3.1 Ed Nexus: the hidden Nexus list and "Kontent unlocked"

- **What it is.** [code] A hidden ten-button sequence on the main menu (hold the modifier shoulder, Up x4, Down x4, then two
  buttons) unlocks, for the session, the game's own leftover seven-row Nexus list in the Select pause menu, to which
  OpenShao appends rows: "Unlock Kontent" (everything in the extras gallery), a player damage multiplier x1/x2/x4/x8, a
  health refill, and a debug Player 2 toggle (applied at the next map load). The "Unlock Kontent" view makes the progress
  readers (single unlock bit, unlocked item count, the frontend unlock lists) see a prepared "all unlocked" copy of the
  progress block (made by running the game's unused unlock-all routine once), while every save serializer sees the real
  progress again (the `Restore` helpers remove only the forced bits and keep anything changed meanwhile). The gallery
  predicates (arenas 64, concept art 176, movies 8, photos 16) are overridden to true.
- **Maps to.** None of our QOL items directly. It is a developer/cheat tool and the "Enhancements menu" item uses the pause
  list cloning technique (clone the native rows, append rows, per-row label ids from a private range, handler intercepted by
  the list pointer and the cursor row). [code]
- **Useful for us.** The view-scope trick (give readers the unlocked copy, give writers the real copy) is the clean way to
  do `MKSM_UNLOCK_ALL` without it leaking into saves; ours sets the bits "in memory" and notes that a later save keeps them
  (`installUnlockAll`). [code][inf]
- **PS2 find first.** The unused unlock-all routine (look in the PS2 `Gamecode/unlockables` range `0x1C0158`-`0x1C40A4`, 80
  functions), the gallery predicates, the Select pause list builder (`PauseMenu.cpp`). The PS2 has the debug menu already
  (`MKSM_DEBUG_MENU`), so the Nexus list may be the same leftover.
- **Cost/risk.** Low value for players; skip unless Kontent unlock-all is wanted.

### 3.2 survival_levels.cpp, survival_mode.cpp, survival_session.cpp  (QOL: Nine-level Survival Mode)

- **Feature.** Game Mode > Survival Mode, single player or Ko-op, a Versus-unlocked fighter, a difficulty, then nine
  arenas in a row; framed rules are shown inside Level 1; a Level N banner per arena; congratulation when the ninth
  arena's exit opens, then back to the main menu. [code]
- **Level order.** [code] Rooms 161, 162, 163, 164, 165, 166, 187, 191, 190 (not the debug table order: "the authored Level
  1..9 messages give this order"). On the PS2 the debug list names them "Survival 2" to "Survival 7" (161..166), "Survival
  28" (187), "Survival 32" (191), and 190 is unlisted. [inf]
- **How the session works.** [code]
  - Entry: a new row under Game Mode on the main menu ("Modes" and "Players" pages drawn over the Main menu's own rows with
    the same animation and sparkle; the row is greyed while locked) leading to the shared fighter roster (1.1) with the
    "Survival" purpose; the two start callbacks then call `Start`: it sets the current-room and next-room variables to level
    1's room, so the normal level start loads the arena.
  - Per-room: hooks around the room loader (every room change passes one function) call "room loading" and "room ready".
    At room ready the heroes are upgraded once per room load: all story skill ranks set through the native "set rank"
    helper (skills 0..10 and 13..22, ranks taken from a table, Versus and Ko-op-only skills left alone), Fatality level 3
    through the helper that does not charge the meter, the base-health pickup tier forced to the maximum (the state field),
    the health base recomputed and then refilled. A "same heroes" test avoids upgrading twice on a retry.
  - Progress: the room-exit routine is observed; for levels 1..8 it overwrites the next-room variable with the next level's
    room; at level 9 the exit open event (the arena's exit-button trigger enabled) shows a framed message with the world
    paused and, once accepted, returns to the main menu with the game's own helper.
  - Banner/rules plumbing: messages go through the game's message queue (15 slots, 0x40 bytes each; type 2 + text id 155+N
    are the authored level banners; own host text ids from a private range, resolved by hooking the text lookup).
    The first level is held (world paused with a black fade) while the rules frame is up; music requests are deferred.
    The native voice call plays the "mode announce", "rules" and "challenge" lines.
  - Pause: Start is converted to Select while a session is active so the pause menu is the standard one.
- **Survival 5 recovery** (survival5_recovery_hooks): the Xbox's room A4 scene export is incomplete, so OpenShao loads the
  Pit arena resources and textures instead, teleports the hero to a fixed start and patches the second camera's bounds.
  [code] Our PS2 room pass shows Survival 2-7 load and draw correctly, so this is likely Xbox-only. [inf]
- **PS2 find first.** (a) That rooms 161-166, 187, 191 (and 190) load standalone and carry a working exit; (b) the exit routine
  and its next-room variable (the debug menu's Map Select writes room variables: a small hook of it shows both); (c) the
  fighter ids and the "set rank"/"set fatality level"/"set health tier" helpers; (d) the main menu's Game Mode page (we
  have the Continue/Quit rows done: the same Main-row override trick works); (e) the message queue and the text lookup.
- **Cost/risk.** High cost (dozens of small pieces) but each is simple; risk medium (Ko-op hero 2 health component arrives a
  frame late; the heap and actor pool limits).

### 3.3 survival_unlock*.cpp/.h  (Survival unlock persistence)

- **Feature.** Survival is locked at first. A secret in the Foundry (room 64: statues enable the portal's exit button, the
  button's destination is Survival level 1) is intercepted: instead of loading Survival 1, a framed message announces the
  unlock; the unlock becomes permanent for all saves only after a real Save Game, written as a sidecar file next to the
  saves (a signature-only file). [code]
- **How.** [code] The room loader is hooked: when the current room is in the Foundry's range (64..95), the destination is
  Survival 1 and no session is active, the load is cancelled (return) and a notice is shown ("new", "pending save",
  "saved"). The native save-write is wrapped: confirmation requires the slot to have been prepared by the copy-out hook,
  that the caller is the real Save Game path (return address), and that the write succeeded. The sidecar is read
  once per save directory.
- **Maps to.** QOL: "It starts locked: a secret found in Story Mode and a save unlock it for every save."
- **PS2 find first.** The statue/exit-button script (CRC `_d_exit02` hash is in the Xbox code; look it up in the PS2 room 64
  script data), the room-loader destination argument, the save-write caller. **Store the flag outside the save folder:** our
  notes say any extra file beside the save file in `mc0\BESLES-53524` makes the game report the save as corrupt; use
  `settings.ini` or a file in the repository-side saves folder.
- **Cost/risk.** Low-medium, low risk (persistence is small).

## 4. Saves (save_pages.cpp/.h, save_pages_book.cpp, save_storage.cpp/.h)  (QOL: Ten pages of save slots)

- **Feature.** The Load Game list and the in-game Save list show "page N of 10" with the triggers (L2/R2 equivalents) turning
  pages; X deletes the highlighted slot after a question (delete is also in our build, Square). 90 slots instead of 9. [code]
- **How.** [code]
  - The game's save buffer is one object holding header, options and the nine slot records (Xbox slots start at 0x131C,
    0x51AC each; ours 0x1328, 0x5430, file 198,876 bytes). **Page 1 is the native file; pages 2..10 are sidecar files**
    (magic, page number, size, 64-bit hash, then the 9-record region; a damaged page is renamed aside and replaced).
  - The "book" object keeps which page the in-memory buffer holds, caches the others and the page the player wants. Before
    any native code reads or writes slot records (Load Game list draw, copy slot to live, copy live to slot, the in-game
    list, the icon builders) the wanted page's region is swapped into the slot area of the buffer ("Ensure"). Before a native
    save write, the region temporarily gets page 1 back, the native writer runs (checksum recomputed around it), and the
    shown page is written to its own sidecar atomically; a native file read resets the cache. A failed read puts page 1
    back first.
  - Paging input uses the pad's raw triggers with edge detection (a button held when the list opens is ignored until
    released); the delete question swallows A/B/X from the game until released; native dialogs above a list block paging
    (a counter around the two confirm dialogs).
  - Delete: page 1 is cleared through the native writer (checksum, signature); other pages in their own file. The cleared
    slot is "never used" (zeros with -1 at the empty marker) as the native empty builder does.
  - Storage helpers (save_storage): atomic writes, flush to disk, a rotating backup (3 versions) of every save file written,
    a one-time migration of a legacy save folder with verification, and a lock file so two instances cannot share a folder.
  - Global slot key = (page-1)*9 + slot is used by the Monk sidecar and the Survival unlock is global.
- **Maps to.** QOL "Ten pages of save slots". Also `tools/save_tool.py`/`launcher/src/saves.cpp` could manage pages 2..10 too.
- **PS2 find first.** The save buffer object (`*0x5D5750`), the file read/write helpers that the memory-card layer calls
  (`0x1A7B28` CRC path, `0x1A7600`), `0x1DAA18` (slot to live), `0x1D2618`/`0x1D2B20` (live to slot), the Load Game list
  draw (`0x12EC00`, selected row `0x5CA3BC`), the in-game list (`0x1A44B8`-`0x1A4568`), and where the buffer is freed (it is not
  resident at the main menu). We already wrap Load Game's Square to delete: that hook is the starting point.
- **PS2-specific risk.** The card folder: **any file beside the save in `game\mc0\BESLES-53524` is read as damage**
  (AGENTS/MKSM notes). Page sidecars must live elsewhere (e.g. `game\mc0-pages\` or a `saves\pages` folder named in
  `settings.ini`). The Continue feature (`continue.txt`) must then record the page too.
- **Cost/risk.** Medium cost; medium-high risk (save corruption is the worst bug class). Keep our existing backup rules; copy
  the delete/rollback discipline: write the page file first, then the native file, never both at once.

## 5. Dialogue (dialogue_queue.h, dialogue_recovery_catalog.h, dialogue_restore.cpp)  (QOL: Restored dialogue; Separate voice language)

- **Feature.** "Restored missing and unused dialogue using only the original recordings"; optional (a setting). Lines whose
  original trigger was lost are placed by their map, scene and script context. [code]
- **Core mechanism (the one worth studying first).** [code] The script voice command ("vosound") **drops a request when its
  single voice slot is busy**. OpenShao keeps a 4-entry queue of the rejected requests (identity: sound, bank, player,
  world, room, actor binding) and replays them when the slot frees, with limits: a request ages out after 4 s of waiting
  or 8 s blocked by loading, a deferred native request after 2 s of lateness, and a restored line is separated from other
  speech by a silence gap (0.8 s after speech, 1.5 s after a scene) and from cinematics (cut). Native requests go ahead of
  OpenShao's own additions ("optional").
- **Restoration catalog.** [code] Per-room, per-actor "families" of unused takes keyed by the sound CRCs (Kitana laugh
  variants in Evil Monastery rooms, Baraka late reactions, Cage's wheel remarks, Kano and Reptile and Scorpion taunts,
  Mileena Ko-op address, Liu/Kung projectile lines, Shao Kahn Ko-op commands, Ermac's phase lines, Orochi feasting,
  Foundry camera cues, Forest Map 9 acid hints, a Soul Tombs entrance caption and a Wall Climb hint with a matching
  recording, Raiden's first totem prompt, furnace/gate warnings). Selection uses the game's own RNG and a per-attempt
  "heard" set (cleared by a death/retry restore). The textual banks are searched by hashes; localized banks keep their own
  voices (a voice-language "bank" argument is resolved through the sound manager).
- **Maps to.** QOL "Restored dialogue" and, because voices are read from the voice bank in use, "Separate voice language"
  (OpenShao selects text and voice languages independently and overlays a voice pack on the English record).
- **PS2 find first.** The `vosound` script command and its single-slot check; the sound manager's loaded-bank list (24-byte
  entries) and sound definition table (28 bytes each); the message queue for captions. Whether the PS2 banks contain the
  same unused takes: our PS2 disc has the GAMEDATA.WAD/WAE.. banks; test by looking the CRCs up. The PS2 build
  has `vo_rdn_help_gl_ps2_13` in its names (a PS2-specific line), so some "missing" lines are PS2 originals.
- **Cost/risk.** Generic queue: low-medium cost, low risk, and it fixes lines that never play (likely on PS2 as well:
  design shared). The catalogue is a very long tail with high cost per line; do it by room as data. [inf]

### Fatality music (also in dialogue_restore.cpp)

- **Retail bug 1.** [code] Cinematic fatalities request "silence" for music through the music-start call while a stinger
  is buffered, so some fatality scenes had no music. OpenShao rewrites the request to the right track at two call sites,
  and keeps music on when the scripted musicenable runs during the stinger.
- **Retail bug 2 (Xbox port only).** [code] Twelve fatality scene sounds had their category/voice type changed by the Xbox
  port (to a category that silences music); the code restores the PS2 category. So the PS2 data is the reference and this
  specific bug does not exist on PS2. [code][inf] Bug 1 may exist on both; check with a scene with `MKSM_TRACE_AUDIO`.

## 6. Scorpion preview and voice (scorpion_voice.cpp, scorpion_preview_audio/adx/mix.cpp)

- **Feature.** The setting "Scorpion Unfiltered" ("makes Scorpion's rare explicit lines more frequent"). Scorpion's combat
  voice group has two common and two rare take sounds; the hook intercepts the 3D sound call at its six call sites in the
  combat dispatcher, and when enabled picks randomly 5% / 5% / 50% / 40% instead of the native distribution. Only for the
  recognized event ids and (for the spear queue) when a valid queued sound is present. [code]
- **Preview.** A settings page can play the four lines: the code reads the voice bank straight from the game's volume
  files (the AFS volume, GAMEDATA.WAD..WAK, bank 7027 for Scorpion), decodes the CRI ADX clips itself and mixes them on
  the output device after the guest audio. The same decoder serves authored campaign cues (e.g. the Monastery gate voice
  of an extra fighter). [code]
- **Maps to.** No QOL item (a candidate: one setting row). On the PS2 the voice banks are the PS2's (VAG/ADX style),
  so the preview would need our own decoder; skip the preview.
- **PS2 find first.** The 3D sound play function and its Scorpion call sites (look up the four event CRCs); then the toggle is a
  one-argument rewrite before the call. Cost: very low; risk: very low.

## 7. restart*.cpp and async_load_guard.h

- **restart (language change without leaving).** [code] To apply a changed text/voice language, OpenShao starts a copy of
  itself with "resume main menu" arguments, waits for the child to prove it can load its resources (a readiness handshake),
  then closes the parent window; the child skips the two boot movies, forces the "skip title" route flag for one call, runs
  the profile setup, copies the options block (a 0x660-byte snapshot, the same size as ours, 0x664 with the header word)
  to the native Cancel snapshot, applies brightness, and lands on the main menu. The two save/data directories are
  passed on the command line and the parent's locks are released first. For us it is only needed if a language switch in
  the launcher or in game must apply without a full relaunch (`MKSM_LANGUAGE` is read at start today). Low priority. [code]
- **async_load_guard.** [code] A bounds helper (are these guest pages committed?) used by the strip-orientation
  loader hooks to stop with a diagnostic instead of corrupting memory when the original allocator returns an invalid
  buffer. Xbox specific context, but the habit (validate buffer and destination before an EWDF-style decompress and stop
  loudly) would help our "load never ends" investigations. Low priority. [inf]

## 8. Game bugs OpenShao fixes that likely exist on the PS2 too

| Bug | OpenShao fix | PS2 likelihood | Confidence |
|---|---|---|---|
| Script voice requests dropped when the single voice slot is busy | queue and replay | likely (same engine and script) | [code] fix, [inf] PS2 |
| Cinematic fatality scenes silent music | rewrite music request, keep music enabled during the stinger | possible; the category part is Xbox-only | [code]/[inf] |
| A script action without the once flag requeues a voice each tick (the Wu Shi Map 03 moon trigger) | set the once flag | possible, data bug | [inf] |
| Forest Map 9 acid hint repeats every 800 updates | once per visit per monk | possible | [inf] |
| Pausing during the gate sequence leaves the gate drawn closed but without collision (the extra-fighter path) | pause lock | only if we add extras | [code] |
| Stretched Kitana neck/forehead and collapsed Cage sunglasses when story clips drive extras | bone rest offsets restored | yes if extras play story clips | [code]/[inf] |
| The voice array has no bounds check for caption text ids | reject host ids | n/a (private ids) | [code] |
| Co-op hero 2's health component appears one frame after room ready | wait for it | possible | [inf] |
| Spawn actors can exhaust the object heap (Monk reinforcements, heap checks) | free-list measurement and cap | our own black-cutscene heap shortage note (2026-12-08) is the same family | [code]/[inf] |
| Xbox Survival 5 (A4) has an incomplete scene export | resource swap, camera patch | no, Xbox only | [code]/[inf] |

## 9. Ranked table (gain / cost / risk), what to find in the PS2 code first

| # | Feature (QOL item) | Gain | Cost | Risk | What to find in the PS2 code first |
|---|---|---|---|---|---|
| 1 | Easy shown in the difficulty popup (Difficulties) | medium | low | low | The popup builder and its 2-row table behind "Select difficulty (Normal, Hard)"; the callback that passes row to `0x1DB300`; check entry 0 of the tuning table `0x682B80` |
| 2 | Scorpion Unfiltered setting (new) | low-medium | very low | very low | The 3D sound-play call sites in Scorpion's combat dispatcher and the four event CRCs |
| 3 | Locked-fighter hint + roster logic (Eight-fighter, front end only) | medium | low-medium | low | Select object and `0x4B0A10`/`0x13B4C8`; the two story flag bytes (diff a save around Sub-Zero/Scorpion unlock); extra mode word handling |
| 4 | Ten pages of save slots | medium | medium | medium-high | `0x1DAA18`, `0x1D2618`/`0x1D2B20`, the save buffer `0x5D5750` and the file read/write helpers, Load Game list `0x12EC00`/`0x12F728`, in-game list `0x1A44B8`; sidecar folder outside `mc0\BESLES-53524` |
| 5 | Monk difficulty (Difficulties) | medium-high | medium | medium | Hero damage function, health setter, experience setter; normalise difficulty 3 around `0x1DAA18`/`0x1D2618`; start without reinforcements |
| 6 | Nine-level Survival Mode | high | high | medium | Rooms 161-166, 187, 191, 190 standalone; exit routine and next-room variable; "set rank", "set fatality level", health tier helpers; the Foundry room 64 portal script and room-loader destination; Game Mode row on the main menu |
| 7 | Eight-fighter campaign selection (playing extras in the story) | high | very high | high | Actor creation by id for ids 83, 84, 89, 90 in a story room; skill-rank getters; bone proportions; finisher encounters in rooms 194 and 142; the Moves database loader |
| 8 | Moves page for extras | medium | medium-high | low | The moves database file/loader and the Moves page code in `PauseMenu.cpp` (`0x19E098`) |
| 9 | Generic voice queue (Restored dialogue, part 1) | low-medium | medium | low | The `vosound` script command handler and the single-slot check; voice handle ownership |
| 10 | Restored dialogue catalogue (rest) | medium | very high (long tail) | low | Sound bank/definition tables; per-room CRC lookups; message queue |
| 11 | Enhancements menu/Nexus list tricks | low-medium | medium | low | Select pause list builder and row table; the unused unlock-all in `0x1C0158`-`0x1C40A4` |
| 12 | Language apply without relaunch (restart) | low | medium | low | Boot movie wrapper, the title route flag, options snapshot copy |
| 13 | Async-load guard idea | low | low | very low | Decompress/allocation call sites in the load path |

Suggested order: 1, 2, 3 in one slice (front end, no gameplay change); then 4 (saves) and 5; then 6 using extras limited to
the two story fighters (Liu Kang and Kung Lao, so no finisher or proportion work is needed); 7 and 8 last, because they
pull in the story scripts.

### 3.4 The game's own Survival unlock, from a player's guide (added 2026-12-18)

The user's notes (a step-by-step video guide, PS2): all in the Foundry. 1. Through the door next to the room where
Scorpion is found, Wall Climb the "ladder", take the big axe that smashes the crystals. 2. Throw an enemy into the
left wall of the Foundry corridor (it opens the lava room with Scorpion for Versus on its ledge), then jump into the
lava and back out. 3-9. Smash barrels with Circle in this order: the end of the Oni tunnel right of the save statue;
the landing left of the lobby ramp, the nearest barrel on the right; the back barrel of the small room with the kama;
the barrel left of the Test Your Might cubby at the end of the rock-crusher corridor; the kama room's other barrel; the
landing's last barrel. 10. A ground smash (hold Circle) shows a green swirling portal behind the barrels (smash again
if not). 11. R2 in it enters Survival Mode. The Cutting Room Floor also notes the mode was unfinished and removed from
the menu (first stage Baraka, Nomads, Masked Guards; the second Demons).
The port's rule (the user, 2026-12-18): Survival unlocks once a saved game has both beaten Shao Kahn and opened this
portal (shown; entering it is not needed).
