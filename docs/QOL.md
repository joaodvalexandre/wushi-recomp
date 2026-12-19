# Quality-of-life and enhancement to-do list

Features to add once the room-by-room pass is done, built from the user's own requests. The user fine-tunes the order and the
scope; nothing here is started yet unless the status says so. Movies come last (they are skipped for testing).

Status: **have** = exists (often only as an environment variable), **part** = a piece exists, **new** = nothing yet.
A finished item is ticked and its title crossed out (the user, 2026-12-10).

## 1. Graphics menu (first, the user's priority)

Inside the game's own Options menu: resolution, quality, HD textures on or off. One settings file next to the game
keeps the choices; the environment variables stay as overrides for testing.

- [x] ~~**Settings menu in the game**~~ (also reachable from the Select pause menu) - done (2026-12-14).
  Decided (the user, 2026-12-10): native, inside the game's own menus, in its font, so that a text pack translates
  every word. Done: the Select pause menu has a row "PC Settings" after Options (2026-12-14), which opens the Game
  Options box with the PC rows instead of the game's six (Options keeps the game's own page as it was);
  the main menu's Options has a fourth row "PC Settings" opening a page of the same rows in the game's own Gameplay-page layout (its animations, value boxes, side bar
  and selection marks; four rows at a time); both
  apply every row live (super-sampling, progressive and skip movies live since 2026-12-11, `patches/0077`); the
  language is the launcher's only, with no in-game row (the user, 2026-12-14); both work as the game's own settings
  pages (since 2026-12-17, the user: one scheme for every settings menu): Left and Right change a value, Cross
  ("Accept") keeps the values in `settings.ini` beside the game folder (`src/z_settings.cpp`), Triangle ("Cancel",
  "Exit") restores them, and on the main menu's page Square ("Default") puts every row back to its default, as on the
  Audio and Gameplay pages, whose footer it shows. The front end's label
  pictures are drawn in the font too (`MKSM_FONT_LABELS`, below). The F2 overlay (`src/z_settings_menu.cpp`,
  `patches/0076`) stays as a fallback with the volume row. A volume row in the native pages is built (2026-12-10, not
  yet checked on screen).
- [x] ~~**Menu labels in the font**~~ (2026-12-10): every label picture of the front end (main menu, Options and its
  pages, Kontent, the select screens' and Load Game's titles) is hidden and its word drawn in the game's font with
  the pictures' glow, at the picture's place and fade; words are the disc's strings where it has them, port strings
  (`label_*`) otherwise. New menu entries need no pictures. Disc languages other than English keep their pictures
  unless a text pack is loaded.
- [x] ~~**Resolution / render scale**~~ - done (2026-12-14; v0.1.1 for paraLLEl-GS): Resolution 1x/2x (`display.resolution`,
  `patches/0083`): 2x is a 1280x448 picture still woven from the two fields, without the old progressive option's
  jumps (docs/research/2026-12-11-resolution.md). More than 2x needs work inside paraLLEl-GS (its scanout doubling
  is fixed). The native renderer (`patches/0102`, in development, the launcher's Renderer row) draws at the screen's
  resolution (`display.screen_resolution`, 1x) or twice it scaled down (2x), progressive (2026-12-13: no shake, each
  display buffer keeps its field; menu and level checked). 2026-12-14: CLAMP's region modes (`patches/0121`; none in the
  recorded scenes); the depth read as a texture left out: in the recorded level it only writes alpha bit 7 of the frame,
  which nothing reads afterwards (the glow blends by FIX, the orb's DATE writes its own mask), and an exact copy needs
  the GS memory's layouts (a 320-wide Z24 copy read as a 640-wide depth buffer); the blobs look the same (the user).
- [x] ~~**Quality**~~ - done (2026-12-14). Super-sampling (`PS2X_GS_SSAA` 1/2/4/8/16), the window filter (`MKSM_FILTER`); the weave
  is always on with paraLLEl-GS (the user, 2026-12-11), the native renderer is progressive. Anisotropic filtering:
  done for the native renderer (`display.anisotropy` 2/4/8/16, the launcher's row, `patches/0122`; the HD textures,
  with their mipmaps, gain the most); paraLLEl-GS samples like the GS.
- [x] ~~**HD textures on/off**~~ (2026-12-13) - done: texture replacement packs (a PNG per texture, named by its hash; `Packs/replacements`, never committed) replace
  the game's textures in both renderers (paraLLEl-GS `patches/0087`, the native renderer `patches/0102`, alpha on the
  PS2's scale), at 60 fps in a level with the pack on and off. The Classic / HD choice is the
  launcher's only (Mods page, "Textures", enabled once a pack is installed; the user, 2026-12-13): it is read as the
  game starts, and Classic leaves the pack unopened (nothing loaded, matched or kept in memory). Downloading a pack is
  offered by the launcher only. Left as ideas: the pack as a zip without unpacking, the packs' region files.
- [x] ~~**V-Sync and frame-rate limit**~~ (2026-12-10) - done: a row "Frame Rate Limit" (the pause menu's PC rows, the
  main menu's PC Settings page, the F2 overlay; `display.framerate`, `MKSM_FRAMERATE`): 60 (the default: one window
  frame per vertical blank of the game, with vertical sync, section 2), 120, 240 or Monitor (every refresh, vertical
  sync). A limit above the monitor's refresh rate draws without vertical sync (may tear). The game runs at 60 and 100 %
  speed with every choice (measured in a level, walking and fighting); the higher limits draw its pictures more often.
- [x] ~~**Widescreen with the 2D kept in shape**~~ (added 2026-12-13, the user's request: study first, implement later) - studied:
  a research note (2026-12-13) maps an aspect logic (2D in a 4:3 box with a short list
  of exceptions: full-screen fades and shades to the edges, backdrops covering, the HUD anchored by each sprite's
  callback, the tutorial band, movies at their own shape, a scissor on the box) onto the PS2 code, with an order of
  work: fades and full-width fills, movies at 4:3 (`0x272740`), the HUD by callback (`+0x204`), HUD text by producer,
  the tutorial band, the scissor, the backdrops. In work: fades and fills to the edges, the clip player's scissor in
  the box and the movies at 4:3 are done (`docs/MKSM.md`, 2026-12-13); the HUD corners by callback in one-player play
  (2026-12-14); the HUD text by producer (step 4 of the map, 2026-12-14: the name and experience by the bar widget,
  the OSD widgets, and the "Activate" prompt in the bottom right corner, checked in Wu Shi Map 06 at 16:9). Evening
  of 2026-12-14: the Ko-op and Versus HUD by callback (Ko-op's shared top bar stretched from both edges, each
  player's pieces and text at their side; Versus's two bars at their sides, the timer in the middle; checked at 16:9
  in Wu Shi Map 06 in Ko-op and on the Rooftops in Versus), and the tutorial band (`0x196AA0`: the band from the
  left edge to the portrait's panel, the panel at the right edge, the text at the left edge; checked at 16:9 against
  4:3 on the first tutorial of a new game, 2026-12-14). Done (late night of 2026-12-14): the front end's backdrops
  and the screen changes' pictures cover the picture (step 7: kept as wide as the picture, cropped top and bottom; the
  logo, rows and dialogs stay in the box; `MKSM_WIDE_COVER=0` keeps them boxed); the scissor (step 6) needs no more
  work: the clip player's scissor is in the box since 2026-12-13, and the overhangs the map names (the HUD's slide-ins,
  the portrait past 640) are placed off the picture by the edge anchors. Not done, optional extras of the map's step
  8: the gallery and Level Select walls mirrored to the edges, artwork fit, a cinematic bars option.
- [x] ~~**Widescreen and ultrawide, 4:3 default**~~ (2026-12-10) - done: the Aspect ratio row (4:3, 16:10, 16:9, 21:9,
  Fill window; `display.aspect`, `MKSM_ASPECT`), the Fullscreen row
  (`display.fullscreen`, `MKSM_FULLSCREEN`) fills the monitor (F4 and F11 for debugging only since 2026-12-14). The 3D view widens; every 2D screen keeps its 4:3
  shape (`MKSM_WIDE_2D=stretch` stretches it instead): pictures such as the boot's legal text and the loading screen
  in the middle, the menus' rows and logo at their 4:3 distance from the left edge, details on the right, dialogs
  whole in the middle, backgrounds stretched whole, the brightness frame joined, the Options value boxes in place,
  the character select's characters together in the middle (Versus too). The HUD keeps each player's part at its
  edge; in Ko-op the two bars stretch to meet in the middle. Checked on screenshots at 16:9 (fullscreen 1920x1080)
  and at the maximized window's shape. 2026-12-10/11: the boss bar keeps its place apart from the player's; the
  in-level Start screen (map, stats, moves) is stretched to fit with its corners in shape and its tabs at the left,
  its frame pieces meeting at their edges. Still open: the Moves page's middle joints (`docs/MKSM.md`, 2026-12-10/11).

- [x] ~~**The scene behind the save box**~~ (asked 2026-12-16, done 2026-12-17): while the save file is written, the
  game's own world drawing runs in the box's frames, so the "Saving data" box stands over the paused scene, darkened to match the overwrite question (in place
  of the #0F0F0F fill of 2026-12-16; native and paraLLEl-GS, `docs/MKSM.md`, 2026-12-17). See it with
  `PS2X_MC_DELAY=200` (the save is too quick to see otherwise).

## 2. Frame rate

Tools for this phase (2026-12-10): `MKSM_FRAME_INFO=1` draws a frame panel (game flips and window presents, timed on
the host: `patches/0079`); kept as a diagnostic (F3 hides it). The window title is now "WuShi Recomp" alone.

Measured again (2026-12-15, native renderer, HD pack): every room of the Wu Shi area holds 60 after its load (Map 09
no longer drops); a room change stalls 4-6 s (the first level 8 s), the same without the HD pack, with the game
thread mostly waiting and the disc reads instant, so the load time is the game's own pacing; the other areas and the
load waits are the next step (`docs/MKSM.md`, 2026-12-15).

- [x] ~~**Output above 60 fps (up to 240) with the simulation at 60 Hz**~~ - decided (2026-12-10): dropped. Frame
  generation from the pictures (GPU block matching, frames at any phase between the game's last two) was built and
  ran at 143 fps on a 144 Hz monitor with the game at 60, but the user saw many glitches (the menus, the blinking
  "Press Start", in the levels); true interpolation in the game would take months. Replaced by the game's own 60
  frames paced on the monitor (next item). `docs/MKSM.md` has the details.
- [x] ~~**Even pacing of the 60 frames on high-refresh monitors**~~ (2026-12-10, the user's choice) - done: the window
  draws once per vertical blank of the game, with vertical sync and no frame cap (`patches/0080`; `MKSM_PACING=timer`
  keeps raylib's 60 Hz timer). Smooth on a variable-refresh (FreeSync, G-Sync) or 120 Hz monitor; on a fixed 144 Hz
  one frames last two or three refreshes, without tearing.
- [x] ~~**Stress tests for older hardware**~~ (the user, 2026-12-18) - done (2026-12-18, `docs/research/2026-12-18-stress-tests.md`). Run the game under load to find what older
  PCs need: the heaviest rooms and fights (Forest Map 9, crowds of enemies, Ko-op, Versus, the bosses), the loads, the HD
  pack on and off, both renderers, with the CPU limited (fewer cores, affinity, a lower clock) and a weaker GPU
  setting; record the frame panel's numbers (`MKSM_FRAME_INFO=1`, the threads' CPU) and the sound's holds, and from
  them the minimum and recommended specifications and the settings that help most.
  - [x] the frame panel shows the threads the game may use, its RAM and video memory, and the PC (processor, GPU,
    RAM, Windows, renderer, textures).
  - [x] the simulated PCs (affinity and a CPU rate cap: an i5 and an i3 of 2016, an i3 and a Core 2 Duo of 2010, one
    thread, a PS2), HD and classic, memory limits, on the route `forest_map9`
    (`docs/research/2026-12-18-stress-tests.md`): 60 on a 2016 quad core, 40-58 on a 2016 dual core.
  - [x] two cores: the waits spin only with processors to spare, the window waits for the vertical blank (toolkit
    `ca5d51c`): 1-3 frames a second more on the dual cores.
  - [x] profiled on two cores: every thread mostly waiting, the process out of its CPU budget; the frame panel's
    sampler (12 % of a thread, now 1-2) and the window's busy wait above 60 (now a sleep, toolkit `43a8929`) were the
    waste: the i3 2016 at 57-60 in most rooms, 45-56 in Forest Map 9. A final pass of every profile, HD and classic.

## 3. Controls

- [x] ~~**Remappable controller, keyboard and mouse**~~ (primary and alternate key per action) - done (2026-12-13,
  finished 2026-12-18): keyboard and gamepad remappable (`patches/0096`, `0097`; keys and a gamepad button per game action in
  `settings.ini`, gameplay and menu controls apart, the launcher's Controls page); the keyboard and the gamepad press
  together; player 2 on the second gamepad; the sticks on keys (`move_*`, `camera_*`), the mouse's buttons and wheel
  as keys, the mouse camera's rows, Recenter Camera. The controls stay in the launcher only, not in the game's menus
  (the user, 2026-12-18); the whole table is `docs/CONTROLS.md`.
- [x] ~~**Button prompts of the player's own controls**~~ (added 2026-12-13, the user's request) - done 2026-12-18 (2026-12-13:
  key names on the keyboard, Xbox names on other pads, `patches/0100`, `controls.prompts`; 2026-12-14: icon pictures
  on the large font and the HUD atlas, `patches/0101`; 2026-12-17: the normal font's page (the Start menu's lists); seen in play 2026-12-17: Raiden's first tutorial band with
  Xbox icons and with keycaps; 2026-12-18: the "Activate" prompt (RT, ZR), and the native renderer paints the icons
  too (it showed the PS2's until then); the Start menu's Fatalities list with Xbox icons ("> > > > X", the arrows the
  font's own, the same on every controller); the fatality prompts over an enemy in a fight, seen by the user the same
  day (the HUD atlas's L1 pill painted as the others); earlier note: icon pictures, the
  Xbox version's from a player's copy, keycaps for the keyboard in the same style). The icons in the
  game's text and HUD (Cross, R2 Activate, the pause menu's footer) show the controller in use (Xbox or PlayStation
  icons) or, on the keyboard, the bound key's name. Research: docs/research/2026-12-13-ingame-messages-and-prompts.md; the icons (Julio Cacko's
  Input Prompts, CC0, chosen 2026-12-13): docs/research/2026-12-13-prompt-icons.md.
- [x] ~~**In-game messages answered with the menu controls**~~ (added 2026-12-13, the user's request) - done (2026-12-13,
  seen 2026-12-16): Raiden's hints, unlock notices and "Press X to continue" boxes during play take Accept from the menu
  controls, not Jump (the message manager's waiting box marks a menu), and so do the menus of play (the statue's Save
  Game, the Yes/No questions, the pause pages, the Start menu: their menu update `0x190AC0`).
- [x] ~~**Mouse in the game's menus**~~ (added 2026-12-09, the user's request) - done 2026-12-17 for the front end's
  label menus (main menu, Options and its pages, PC Settings, Kontent: hover, click, right click, wheel), Load Game's
  saved games and the No/Yes dialogs, the pause menu, Game Options and its PC page, the statue's Save Game, the wheel
  and right click in every menu, a click on a waiting box of play (`controls.menu_mouse`, `src/menu_mouse.h`), the
  questions of play (Yes/No side by side: Left and Right) and the Start menu (its tabs by L1/R1, the Moves tab's lists). Pointer hover highlights an entry,
  left click accepts, right click goes back, wheel scrolls lists (Load Game, Kontent). The menus are tables of
  {text id, handler} driven by pad state, so the simplest route is to map the pointer to the same inputs the pad
  gives: find each menu's entry rectangles (from the draw calls or the tables), move the cursor index on hover and
  inject cross/circle on click. Needs the window-to-game coordinate mapping (aspect, letterbox, `MKSM_ASPECT`), a
  visible pointer only while the mouse moves, and care that the mouse never fights the pad or keyboard.
- [x] ~~**Controller prompts that follow the controller in use**~~ (added 2026-12-09, the user's request) - done with the
  item above (2026-12-13/14, `patches/0100`, `0101`: Xbox or PlayStation icons for the pad in use, keycaps for the keyboard,
  the HUD atlas's button pictures); 2026-12-17: the Nintendo layout (Switch icons by the buttons' places,
  `controls.prompts = nintendo`, a pad named Nintendo, Switch, Joy-Con or Pro Controller), the normal font. The
  game draws PlayStation button icons (cross, circle, square, triangle, L1/R1...) in its HUD, menus and tutorials.
  Detect the active device (raylib/GLFW gamepad name or SDL mapping: DualShock/DualSense, Xbox, Nintendo Switch,
  generic, keyboard) and switch the icon set as the player changes device, as modern games do. Needs: the icons
  found in the game's textures (a texture replacement at upload in the GS backend, section 1, keyed by hash, or the
  game's own font/sprite sheet), art for each family (drawn by us, never copied from a vendor), and the text
  prompts ("Press X") that are in the text tables (a text pack per family, or placeholders expanded at draw time).
  Beware the Nintendo layout: the A/B and X/Y positions are swapped relative to Xbox, so the prompt must follow
  the physical position of the button the game reads, not the letter. The mapping of the pad to PS2 buttons stays
  as in the remapping item above.
- [x] ~~**Enhanced Camera**~~ (solo play): angle hold, camera speed, smoothed tracking; **recenter** on L3 or the key
  below Esc, rebindable as "Recenter Camera" - done 2026-12-18: Camera Hold, Camera Speed, Camera Smoothing
  (`enhancements.camera_*`, the launcher's Enhancements group and the PC Settings page, off in Classic mode) and
  `controls.camera_recenter` (L3, GRAVE); research 2026-12-17 (docs/research/2026-12-17-enhanced-camera.md:
  the stick only adds a one-frame look-aside to rail and fixed cameras, so the hold is the port's own offset in
  `0x14C468`'s wrapper; the smoothing factors go through `0x36DFB8` / `0x36DFF0`; L3 is free); next: build it.
- [x] ~~**Mouse camera**~~ - done (2026-12-13, `patches/0111`): a click in play takes the mouse, whose speed pushes the
  right stick (the game's own camera turns); `controls.mouse_camera`, `mouse_sensitivity`, `mouse_invert_y`. A camera
  driven directly (no stick) belongs to the Enhanced Camera above.
- [x] ~~**Local Ko-op with two controllers, or keyboard and mouse plus a controller**~~ - done (2026-12-13,
  `patches/0112`): player 2 on the second gamepad, or on the first when it is the only one, player 1 on the keyboard
  (`controls.player2 = auto | pad2 | pad1`).
- [x] ~~**The controller-disconnected box, finished**~~ (the user, 2026-12-18) - done (2026-12-18). Player 1's
  gamepad lost in one-player play pauses with the game's own box (system message 1/2, reworded; the toolkit's
  `Player1Pad`), the paused scene darkened behind it, its button icon rotating every 6 s, always the keyboard's key,
  Xbox, PlayStation, Nintendo (the south button: X, A, ×, B), the game's message box sound when it appears and, where
  his voice is loaded (Kahn's Arena), a random one of Shao Kahn's taunts (`docs/MKSM.md`; the research:
  `docs/research/2026-12-18-pad-disconnect-box.md`). The taunt in room 73 is not verified yet.
- [x] ~~**The controller box in every mode of play**~~ (the user, 2026-12-18) - done (2026-12-18). The disconnected
  box in play shows each player's controllers as pictures (Kenney's Input Prompts, CC0; HD and retro), one side in
  one-player play (Story, Survival) and two in Ko-op, Versus and Survival's Ko-op; "Press X to confirm" stepping
  through the connected kinds; only Cross confirms; only the player whose controller is gone is asked, the other's
  controller not offered.
- [x] ~~**Player 2 on the keyboard**~~ (the user, 2026-12-18) - done (2026-12-18): player 2's own keys
  (`controls.p2_*`, none by default, the launcher's "Player 2 keyboard" tab), chosen in the controller box.
- [x] ~~**Controllers only**~~ (the user, 2026-12-18) - done (2026-12-18): the launcher's "Input devices" row
  (`controls.input_devices`): Controllers (the default), Keyboard and mouse, or both.
- [x] ~~**Test Your Might's button**~~ (the user, 2026-12-18) - done. The puck of the controller in use (PlayStation
  keeps the game's; Xbox, Nintendo and the keyboard's cap with the bound key, smooth with the HD pack and retro with
  the game's textures, `Packs/prompts/might/`); in Ko-op the puck of the player testing his might.

## 4. Game modes and content

- [ ] **Online mode** (added 2026-12-09, the user's request; options brainstormed 2026-12-15) - new, research first,
  large; **next after the rest of this list** (the user, 2026-12-18: the game playable online, in a way that works
  nicely). The PS2 game has no online play, so everything is new. Ko-op (two players, same campaign) is the natural
  first target, Versus second. Nothing is decided; the options below are for the user to weigh.
  - **The research task** (first step, before any code): answer with measurements, in
    `docs/research/<date>-online-mode.md`, then bring the user a recommendation to decide on.
    1. Determinism: two instances fed the same inputs by the pad script (worker threads off, then on), a checksum of
       the game's state compared every frame for minutes, in a room, a fight, a cutscene and a load; what diverges
       and why (the blockers below), and what it takes to make each deterministic.
    2. Rollback's cost: the size of a save state (EE, VU, IOP and sound memory, the GS state), the time to save and
       restore it, and the time to run a frame without drawing or sound: whether going back several frames fits in
       one 16.7 ms frame.
    3. Feel: the input delay that lockstep would need at typical distances (same country, across Europe), and
       whether Ko-op and Versus stay pleasant with it; how the game's own pause, loads and menus behave when one
       side waits.
    4. Connection: direct with hole punching, a relay, invites (a launcher lobby, Discord's "Ask to join" through
       the Rich Presence the port already has); what needs hosting and what it costs.
    5. The recommendation: the design for Ko-op and for Versus, the order of the work, what goes in ps2x-toolkit
       (generic) and what in the game module and launcher, and the risks.
  - **Designs.**
    1. **Lockstep input sync**: both machines run the whole game; each frame's pad input is sent to the other side,
       played a few frames later on both (a fixed input delay), and a machine waits when the other's input is late.
       The simplest netplay; a beat 'em up like Ko-op tolerates the delay. Needs a deterministic simulation.
    2. **Rollback** (GGPO-style): the remote input is guessed, and on a wrong guess the game goes back to a saved
       state and runs the missed frames again within one frame. Feels the best (Versus), but needs fast save states
       of the EE, VU and IOP memory and the GS state every frame, re-runs that draw only the last frame and play no
       sound twice, and determinism too. The hardest option with the runtime's threads and renderer.
    3. **Host streaming**: one machine runs the game and streams its picture and sound (a hardware video encoder);
       the friend only sends a pad. No determinism, works for every mode, but adds the stream's latency and needs
       upload bandwidth. A streaming tool (Parsec and similar) already does this with no code: useful to try Ko-op
       online today, and a built-in version mainly saves the friend installing anything.
    4. **Game-state sync**: send only the game's own state (fighters, enemies, health) and run each side's part.
       Fully game-specific and very large; listed only for completeness, not recommended.
  - **Where the code goes.** ps2x-toolkit (generic, useful to any game): a deterministic mode, the input
    exchange (the remote pad enters where the pad script does, the pad override state of `scePadRead`), the
    connection, desync checks (a checksum of guest RAM per frame), save states (rollback) and the streaming option.
    The game module and launcher (MKSM): when online play is allowed (Ko-op, then Versus) and how Player 2 joins,
    the same starting state on both machines (save, settings, language), which RAM to checksum (game state, not
    buffers), any game randomness to seed alike, the in-game messages ("Waiting for Player 2", disconnects), and
    the launcher's lobby page.
  - **Determinism blockers to check** (the runtime follows the host clock on purpose today; the patch numbers are
    of the old PS2Recomp patches, now in ps2x-toolkit): the EE clock catching up with the host (`0005`), the IOP on
    the host clock (`0062`), the worker threads (VIF1/VU1 `0059`, the GS thread `0047`/`0114`, the IOP thread
    `0062`), faster loads (`PS2X_LOAD_TURBO`: vertical blanks sooner), disc read completion times, sound callbacks, reads of the host
    clock by the game (time, random seeds), and skipped or doubled frames when the host is slow. A netplay mode
    would step all of them on the game's frame instead.
  - **Connection options.** Direct (UPnP or hole punching, fails behind some routers); a relay for when direct
    fails (needs hosting: a small server, a VPS or the user's Raspberry Pi; a Vercel function cannot hold the
    connection); a small signalling service for invite codes (could live on Vercel). Invites: a code in the
    launcher's lobby page, or Discord's "Ask to join" if its Rich Presence still offers it. Steam's networking and
    relays need a Steamworks app ID, which a fan port does not have.
  - **Session rules to decide.** Both players need the same build, disc version and gameplay settings (checked
    when joining); the host's saved game is sent to the friend; loading screens and the pause menu wait for both;
    a disconnect returns both to the menu (or the host keeps playing alone); no voice chat (Discord does it);
    spectators later.
  - **Order (suggested).** 1. The determinism test: two instances fed identical inputs by the pad script, worker
    threads off (`PS2X_IOP_THREAD=0`, `PS2X_VIF1_THREAD=0`, `PS2X_GS_THREAD=0`), a RAM checksum compared every
    frame for minutes; also time a save and restore of the guest memories (decides whether rollback is possible).
    2. If it holds: lockstep Ko-op, direct connection and an invite code. 3. A relay. 4. Rollback for Versus.
    If determinism cannot be reached: host streaming.
- [ ] **Nine-level Survival Mode** (single player or Ko-op, shared difficulty) - new; the survival maps exist in the
  room table (area 5: Survival 2 to 32). A "Survival Mode" row on the main menu under Versus Mode (the user,
  2026-12-18; greyed while locked), then One Player or Ko-op, a fighter from the unlocked Versus ones, then the
  difficulty (Normal, Hard, Immortal); the framed rules are confirmed inside Level 1. It starts locked and unlocks
  for every save once a saved game has both beaten Shao Kahn and opened the Foundry's Survival portal (the user,
  2026-12-18: the portal shown, entering it not needed; the game's own steps in
  docs/research/2026-12-14-openshao-content.md, 3.4). Status 2026-12-18: the unlock and the row are done and seen
  (the user opened the portal with the axe and the barrels; the row greyed and passed by with the save from before,
  chosen with the save after). 2026-12-17: the session: Cross asks One Player or Ko-op, the game's character select
  and Select Difficulty follow and its start goes to Survival 2 (room 161), the heroes upgraded in each arena, the last
  arena's exit back to the main menu; seen in a test run up to Level 1 (Liu Kang, Normal). Later 2026-12-17: straight
  to the character select with Survival's own menu animations, back on the Survival row, and the select shows the
  Versus roster (Baraka played Level 1 in a test with every fighter unlocked); the nine levels, Ko-op, the extras'
  moves and the end still to be played (the user will test the whole game).
- [ ] **Difficulties Normal, Hard and Immortal** - part (the game's own levels; Immortal is new, named on
  2026-12-15 by the user; no Easy, the user on 2026-12-18: the game is meant for Normal or Hard), always offered when
  starting a campaign or Survival. 2026-12-18: the new game's "Select Difficulty" popup lists Normal, Hard and Immortal,
  all three at once in the game's own box (it showed Normal and Hard; `MKSM_DIFFICULTIES=0` and Classic mode keep the
  two rows). Immortal is Hard plus the heroes taking 1.6 times the damage, health pickups healing a fifth and
  experience at 0.35, kept in the save (a marker in the slot's unused label buffer). Seen: hits 10 -> 16, 3 -> 5 and
  15 -> 24 (the user's game), kill experience +350 -> +122, a marked save loaded as Immortal; still to see: a pickup's
  heal, an Immortal save reloaded; Survival's popup later.
- [x] ~~**Enhancements**~~ (the user, 2026-12-15: no menu of its own) - done 2026-12-18. An Enhancements group in the PC Settings page
  (main menu's Options and the Select pause menu) and an Enhancements page or section in the launcher: cinematic bars,
  Enhanced Camera, the cutscenes without the letterbox below; off in Classic mode. Done 2026-12-17: the launcher's
  Enhancements group and the PC Settings page's last row, both "Cinematic Bars" (the PC page has no rows in Classic
  mode); 2026-12-18: the Enhanced Camera's three rows beside it in both.
- [x] ~~**Cutscenes without the letterbox**~~ (added 2026-12-14, the user's request) - done 2026-12-17: `enhancements.cinematic_bars`
  (`MKSM_CINEMATIC_BARS`, off by default: no bars; the launcher's Enhancements group; Classic mode keeps them): the bars are two
  sprites over a 3D picture of the full height, skipped when drawn; its row "Cinematic Bars" in the PC Settings page
  too (On/Off, at once). The request: a setting (launcher and PC rows,
  off in Classic mode) that removes the black bars of the in-game cutscenes, so the scene fills the picture (with a
  wide aspect, the whole width). First find how the game draws them (fills over the 3D at the end of the frame, or a
  narrowed 3D view: then the view is widened back too, not only the bars skipped); the movies are not touched.
- [x] ~~**Saved games kept loaded**~~ (added 2026-12-10, the user's request) - done another way: the card answers at once
  here, the time went into the checks' waits for the console's card (10 and 20 vertical blanks before each step, 60
  frames of box). Those are skipped: Load Game's check takes 15 ms (was 0.85 s, the menu stood still), the boot's
  0.05 s (was 0.7 s). Keeping the file in memory would gain nothing visible.
- [x] ~~**Continue**~~ (added 2026-12-10, the user's request) - done. A first entry on the main menu that loads the most
  recently played save (the newest written) straight into its level. The user's layout: the whole menu moves down
  one row and Continue goes above Single Player; with no save to continue it is greyed out, as Load Game is when
  there is no save data. Load Game stays for the others. Research: `docs/research/2026-12-10-main-menu-continue.md`.
  Done (2026-12-10): the row, the moved rows and side bar, the star on it; Cross loads the last loaded or saved slot
  (`continue.txt` beside `settings.ini`), else the one-player save with the most play time. Verified: it loaded saved
  game 2 into Wu Shi Map 06. Reworked the same day (the user's notes): Cross on Continue runs the Load row's steps
  itself (card read, select animation, Load background) with the cursor left on Continue, never on Load Game; the
  close animation shows Continue; while it is highlighted, the saved game's character, area and progress follow it,
  smaller ("KUNG LAO  GORO'S LAIR  7%", as the Load Game list shows them). Verified with saves (loads saved game 2) and without (greyed,
  skipped by Up and Down).
- [x] ~~**Load Game with no saved game**~~ (added 2026-12-10, the user's request) - done. Deleting the last saved game
  on Load Game goes back to the main menu; Load Game is greyed and skipped by the cursor while no slot is used (the
  game itself never greys it: it opens an empty list), and the cursor comes back on Single Player. Verified: both
  saves deleted in a row, back on the menu with Single Player highlighted.
- [x] ~~**Quit Game on the main menu**~~ (added 2026-12-10, the user's request) - done. A last row under Kontent
  (port string `label_quit_game`, translatable), the side bar's lower half two steps down; Down from Kontent and Up
  from Continue (or from Single Player without Continue) reach it, Down from it goes to Continue; Cross opens a No/Yes
  box "Quit the game?" (the delete box with its own title; No chosen), Yes closes the game, No or Triangle goes back to
  Quit Game. The menu stays drawn under the box. Verified: the navigation both ways, No, Triangle and Yes.
- [x] ~~**The main menu starts on Continue**~~ (added 2026-12-10, the user's request) - done. At the boot, from the
  title screen or after a game, when a saved game can be continued; Single Player otherwise. Back from one of its
  own screens the menu keeps the row it left.
- [x] ~~**A shorter screen title over the delete box**~~ (added 2026-12-10, the user's request) - done: while the
  delete box is up, the title at the top of the screen reads "Delete Game" (port string `delete_screen_title`); the
  box keeps "Delete saved game?".
- [x] ~~**Continue, improved further**~~ (added 2026-12-17, the user's request) - done 2026-12-17: the row's details
  (character, area, progress) at the picture's right edge, larger and outlined; Cross asks "Continue last saved
  game?" in the main menu's No/Yes box (Yes chosen), with the character, area, progress, difficulty (Immortal too)
  and experience under the title.
- [x] ~~**Fix Photo Mode**~~ (the user, 2026-12-19) - done 2026-12-19 (66f8745, f2dd389, 9540fd2; the user: "looks good"). The user found it in need of fixes
  after v0.2.0's preparation; what is wrong is to be described by the user (or seen in a run: the pause menu's
  Photo Mode row, the free camera, the panel, the filters, the saved PNG). The user's report: the camera turned
  past a point flipped (the heading overflowed the game's sine range) and moved against the stick, the right stick's
  up looked down; wanted: a first-person camera, a range without the bound around the player (Unlimited, the default
  for now), the limited ranges keeping the view to a cone around the game's camera. Next: limits as Super Smash
  Bros.' photo mode has them, so the void outside the room never shows.
- [x] ~~**Photo Mode**~~ in the campaign and Survival, solo and Ko-op (not in Versus or Fatality scenes) - new. From the
  Select pause menu: left stick moves, right stick turns, triggers zoom, two buttons raise and lower; accept takes a
  photo, one button hides the controls, back returns to the pause menu; an options page (filter, intensity,
  vignette, tilt, quality, camera range, Reset Defaults). Photos as PNG in Pictures\<game>. No screenshot key outside
  Photo Mode (the user, 2026-12-17: F keys stay debug-only, and Steam's overlay has its own). Phase 1 done
  2026-12-17: the row (after PC Settings), the frozen scene without the menu and the HUD, the free camera (L1/R1 down
  and up, the D-pad tilts, Up resets), Cross saves a PNG at the picture's resolution in Pictures\WuShi Recomp, Square
  hides the text, Triangle/Circle back (`game.photo_mode`, the launcher's row). Phase 2 done 2026-12-17: the options
  as a small panel in the top left corner worked with the D-pad while the sticks keep the camera (the user's layout):
  filter and intensity, vignette, tilt, quality, camera range, Reset Camera, Reset Defaults; the filter changes the
  world only (the native renderer filters before the game's text; the panel and the controls in the game's font).
- [ ] Debug and cheat options (the user's list: free camera, enemy spawner, game modes, freeze) - part:
  `MKSM_DEBUG_MENU=1` opens the game's debug menu (map select, god mode, warp, reload). The hook menu (`MKSM_HOOK=1`, L3) has the
  rest: free camera and FOV, the game modes, the enemy spawner (its freeze fixed 2026-12-17: two Tarkata spawned and
  fought), freeze characters, the debug menu row; its hints show the controller's button icons (the user,
  2026-12-17). Verified 2026-12-17: the free camera (moved, turned, back) and Ko-op mode (Liu Kang joined, both life
  bars). A secret set up in the launcher only (the user): settings.ini shows neither switch before the launcher's code
  is entered. Versus mode switches the HUD to the fighter's bar; Practice mode in a campaign room sends the camera
  away and hides the HUD (likely the game's own; not compared with PCSX2). The character select swap works (player 1
  in every select, player 2 on Versus' only); Freeze Characters stops the heroes, the enemies keep moving (the game's
  flag).

## 5. Audio and language

- [ ] **Mono, stereo and discrete 5.1** - part (stereo 48 kHz). 5.1 would decode the game's matrix surround, if it
  has one. 2026-12-18, recorded (`PS2X_AUDIO_WAV`) with the game's own Output setting (Options > Audio, the launcher's
  Sound page): Mono gives two identical channels; Stereo and Surround are the same in the menus and differ a little in
  play: Surround is CRI's Dolby Pro Logic II encoding of the positioned sounds into the stereo pair (the ELF's "Fail to
  attach Dolby Pro Logic II"; the four story movies also carry AC-3 tracks, used with Digital). Discrete 5.1 is
  possible as a Pro Logic II decoder on the host (the Surround stereo pair into six channels on a 5.1 device), to
  decide by ear on real speakers.
- [x] ~~**Text packs (translations)**~~ - have (2026-12-09). `MKSM_LANGUAGE=<code>` reads `Packs/lang/<code>.txt`, a
  UTF-8 file of `<number> = <text>` lines over one of the disc's sets; strings can be any length; `MKSM_TEXT_EXPORT`
  writes the complete template. How-to for translators: [`docs/TRANSLATING.md`](TRANSLATING.md). Into the settings
  menu and the launcher later (a language list).
- [x] ~~**Disc languages**~~ - done (2026-12-18): the PAL disc has English, French, Italian, German and Spanish
  text, picked by the launcher's Language row (`MKSM_LANGUAGE=fr|it|de|es`), and the same five dubbed voice sets, by
  its Voices row (`MKSM_VOICE_LANGUAGE`).
- [x] ~~**Language choice in the settings menu**~~ - done (2026-12-13): the launcher's Language row lists the disc
  languages and the packs found in `Packs/lang`; the language is chosen there only, no in-game row (the user, 2026-12-14).
- [ ] **Three language settings in the launcher: audio, menu and UI, subtitles** (the user, 2026-12-17) - part
  (2026-12-18: the voices done: the disc has the story lines, the announcer and the four story movies dubbed in all five
  languages (`docs/research/2026-12-18-voices-and-subtitles.md`); `game.voice_language` (`MKSM_VOICE_LANGUAGE`), the
  launcher's "Voices" row beside Language, picks them apart from the text; Classic mode: the Language's. Seen in runs
  with French voices: the voice archives and the opening movie's track read in French; the lip movements' reader not
  reached in Wu Shi Map 06. The Subtitles row too (`game.subtitles`, below); left: the subtitle packs). Audio:
  the voices (from the disc's sets, if it has more than English: research first); Menu and UI: the text (the disc's
  five languages or a text pack); Subtitles: the subtitles' language. Each chosen apart. In Classic mode a single
  choice, English, Spanish, Italian, French or German, sets all three together (no packs, not apart).
- [ ] **Voice mods** (the user, 2026-12-17) - new, research first. Players bring their own voices: a pack of
  replacement voice files in a folder of `Packs` (beside the HD textures), used over the disc's, line by line, with a
  row on the launcher's Mods page (off in Classic mode). First find how the game stores and plays its voices (the
  files, their format and ids, the streams of the cutscenes and the lines in play), then a pack format (named files
  in a common format, converted when loaded) and a how-to for modders.
- [ ] **Subtitles for the game and its cutscenes** (added 2026-12-14, the user's request) - part (2026-12-18: the
  game side done: `game.subtitles` (`MKSM_SUBTITLES`, the launcher's "Subtitles" row, off in Classic mode) shows the
  lines of a pack `Packs/subtitles/<lang>.txt` while the streamed voice line plays (in-game cutscenes and play),
  centred at the bottom in the game's font, two lines at most, hidden under the tutorial band; seen in a run of
  Wu Shi Map 01 with a pack of the file names. The texts: drafts by speech-to-text (faster-whisper on this PC) of the
  five dubbed sets, written into packs by `tools/subtitle_pack.py`, then read through by hand; the packs go to the
  private `mksm-mods` with a launcher download (game content). Later 2026-12-18, English done (the user: English
  first, the other languages translated later): the 732 lines and the 290 in-game cutscene tracks drafted, the names
  fixed, every cue timed by the speech in its file (on when the voice starts, off when it stops), long lines cut into
  one-line pieces at the pauses, the speaker named where the file tells it ("Raiden: ..."), grunts and laughs left out
  (about 1,400 cues); the game reads the pack again when it is saved (times tuned while it runs); the launcher's "Download
  the subtitles" (Mods page, from the `mksm-mods` release, like the HD pack). Left: a read-through of the draft, the
  cutscene tracks' speakers (by voice), the other four languages, the movies' subtitles, the PC Settings row. Set aside
  for now (the user, 2026-12-18): the launcher shows the row and the download greyed, "Coming in a later version", and
  the game reads the setting only with `MKSM_SUBTITLES_TEST=1`). The
  spoken lines shown as text: the in-game cutscenes, the movies (Sofdec, `patches/0072`) and the lines spoken in play
  (Raiden's hints, the bosses, the characters' combat lines), in the game's font at the bottom of the picture, in the
  Subtitles language (above; English first, the text packs can carry them). A setting (launcher and PC rows, off in Classic
  mode). First find whether the disc already has the lines as text (the text tables of each language, the cutscene
  scripts) and how a line is started (the sound or stream call, its id), so each subtitle shows while its line plays;
  lines without text need a transcript, kept as a pack of id = text lines.

## 6. Game versions

- [ ] **Any release of the game: US, EU (PAL) and Japanese** (the user's request) - new. The port is built for the
  PAL disc (`SLES-53524`); the US release (`SLUS-21087`) and the Japanese one (to check first that a Japanese PS2
  release exists, and its serial) would each need their own recompiler
  configuration (`config/recomp.toml`: function list, entry points, stubs), their own addresses in the override
  module (every hook checks the words it expects, so a table per release), their own VU program images
  (`config/vu1_images.txt`, `vu0_images.txt`), and their save name (`BESLES-53524` for the PAL one). The build would
  detect the release from `SYSTEM.CNF` / the ELF name. Known help: the US addresses of several features are known,
  and the PAL code sits 0x2D0 higher in places. To decide: one runner per release, or one runner with all three compiled in.
  `tools/mc_import.py --as` already converts a US save.
- [ ] **Every PS2 version of the game, if possible** (the user's request) - new, research first. Beyond the three
  regions: reprints (Greatest Hits, Platinum), other European or Australian discs, and demo discs (magazine demos
  of the first level), each a different ELF. The port would identify the ELF by a hash rather than its name, say
  plainly when a version is not supported yet, and share everything that is the same code at other addresses
  (reprints are often the same build: then they need nothing new). Step one: a list of the known PS2 releases with
  their serials and ELF builds (cloud task 17 starts it).

## 7. Distribution

- [ ] **Discord Rich Presence** - part (2026-12-18: everything but the application's pictures, which are uploaded in
  the Discord developer portal by the user: `logo`, and `story`, `koop`, `versus`, `survival` for the small images).
  Talks to the local Discord client over its IPC pipe (no network
  of its own, nothing happens when Discord is not running), from a host thread, never from the game thread. Needs a
  Discord application (its ID, name and icon come from the Discord developer portal).
  - [x] **First, simple:** "Playing Mortal Kombat: Shaolin Monks" with the game's icon and the time played, set once at start.
    Written (`src/z_discord_presence.cpp` on the toolkit's `runtime/ps2_discord_rpc.h`, started by
    `MKSM_DISCORD_APP_ID`); seen in the user's Discord profile (2026-12-17, the user's application).
  - [x] **Later, detailed:** the area and room being played (the room manager at 0x5E32C0 holds the current map; the room table at 0x4E1260 has its name, as Map Select shows it), the fighter, the mode (Story, Ko-op, Versus,
    Survival); updated a few times a minute at most; a switch in the settings menu.
    Written 2026-12-17 by an agent, then merged, reviewed and run (docs/MKSM.md, "Discord Rich Presence, detailed"):
    - [x] the toolkit's client: a small image, `Client::update()` from any thread, at most one activity every 15 s
      (the newest), the current one again after a reconnect, READY waited for with a time limit (toolkit
      `dfbdc71`; its tests pass, the fake Discord now also on Windows).
    - [x] the wording, `src/presence_state.h` (`presenceText`), redone with the user on 2026-12-17: the game's name
      (the application's), the characters ("Kung Lao"; Ko-op "Liu Kang & Kung Lao", player one first; Versus
      "Scorpion 1 - 0 Sub-Zero"), the level by the room as the Load Game list groups them ("Goro's Lair",
      "Wu-Shi Academy", ..., the arenas by name, "Survival - Level 3"); what the player is doing ("Wasteland -
      Exploring", "Fate unfolds" and the other lines of `config/discord_lines.json`, which the user edits and the
      build compiles in; none on the loading screen), "Fighting Sub-Zero" while the game's boss bar shows, "Defeated Sub-Zero"
      for 30 s after the fight's cutscene starts (not after the player's death); several bosses named together); no mode, no pause, no Photo
      Mode; tested by `tools/tests/presence_test.cpp`. Seen in the user's Discord profile, the boss line too.
    - [x] what the game is doing, read by the room watcher: the front end (`*0x52B01C == 1`), the heroes (the
      record's `+0xCC`, `+0xD0`, names in title case), the mode word, paused (a menu of play), Photo Mode; a state
      shown once it has held 3 s, the menus kept while the first room loads. Seen with `MKSM_TRACE_DISCORD=1`:
      menus, "Wu Shi | Kung Lao - Story", Photo Mode, "(paused)", "Liu Kang & Kung Lao - Ko-op".
    - [x] the setting `discord.presence` (`MKSM_DISCORD`, on by default) and the launcher's row "Discord Rich
      Presence" on the Game page.
    - [x] the application's id: `kDiscordAppId` in `src/z_discord_presence.cpp`, in the repository (an application
      id is no secret, the user, 2026-12-18; until then a git-ignored file); `MKSM_DISCORD_APP_ID` still wins; a run
      with Discord open sent every state.
    - [ ] the Rich Presence assets: `logo` and, for the small images (`kDiscordSmallImages`), `story`, `koop`,
      `versus`, `survival`.
- [x] ~~**A report form in the launcher**~~ (the user, 2026-12-19) - done (2026-12-19): players report a problem
  straight to GitHub's issues: the form (Game files page, and the crash prompt) asks the kind (crash or freeze,
  graphics, sound, controls, saved games, launcher, something else), a title, what happened and how to make it happen
  again, and opens GitHub's new-issue page filled in with them and the redacted support report (in the clipboard when
  too long for a link). Nothing is sent by the launcher and it holds no key: the player sends the issue with a GitHub
  account (a key in the launcher could be read out of it and used by anyone). Tested by `launcher_tests`.
- [x] ~~**Remapping for the keyboard only**~~ (the user, 2026-12-19) - done (2026-12-19): with Input devices on
  Controllers the Controls page's table is greyed ("nothing to remap"), with the keyboard read only the keys are
  remapped; the gamepad's column is shown, fixed.
- [x] ~~**The mods' downloads held back**~~ (the user, 2026-12-19) - done (2026-12-19): the HD pack comes at a later
  date: its download button is greyed with that note, as the subtitles' (a pack put in `Packs` by hand still works).
- [x] ~~**Versus on Discord: fatalities only**~~ (the user, 2026-12-18) - done (2026-12-18). Versus has fatalities
  and no brutalities: the `versus_brutality` lines are gone (`config/discord_lines.json`, `src/presence_state.h`, the
  build's list, `presenceWatch`), a finisher in Versus takes a `versus_fatality` line.
- [x] ~~**Launcher with "Add to Steam"**~~ (added 2026-12-09, the user's request) - done (2026-12-11): the launcher's
  Steam page adds "Mortal Kombat: Shaolin Monks" to the signed-in account with pictures made from the HD pack,
  closing and reopening Steam when it runs; tried by the user on their library (docs/MKSM.md). The description below
  was the plan. A small launcher window (or a
  first-run page) with a button that adds the game to the player's Steam library as a non-Steam game, complete
  with artwork. How: write the entry into Steam's per-user `userdata/<id>/config/shortcuts.vdf` (a binary VDF:
  app name, exe, start dir, launch options, tags; the app id is a CRC of exe and name), ask the user to close or
  restart Steam since it rewrites the file, and copy the images into `userdata/<id>/config/grid/` named by app id:
  `<id>p.png` (portrait capsule 600x900), `<id>.png` (wide capsule/banner 920x430), `<id>_hero.png` (1920x620),
  `<id>_logo.png` (transparent logo), `<id>_icon.png`. The artwork must be our own (a banner and logo made for the
  port; never extracted from the game or copied from the publisher). Back up `shortcuts.vdf` before writing, work
  from the Steam folder found in the registry, handle several Steam users, and offer the Steam Deck / controller
  layout (the game should start in Big Picture without the console window). The tool could also live as a script
  first (`tools/add_to_steam.py`, testable on synthetic VDF files on Linux).
- [ ] **Save manager in the launcher** (added 2026-12-11, the user's request; later) - part (2026-12-13: copy a saved
  game to another slot or out of a backup, export and import one saved game (`.mksmslot`), the parts' check sums, no
  writes while the game runs; 2026-12-18: a Time column and an Unlocks section with counts per group, the parts
  named after what they hold, `docs/research/2026-12-18-save-time-and-unlocks.md`; left: editing the unlocks, if wanted). The game keeps more than
  the gameplay saves: one file holds the nine saved games and another part (or file) the settings, the unlockables
  and the rest of the profile (the world data and header table, docs/research/2026-12-11-sound-options-and-language.md
  A4). A manager page that shows both: each saved game (character, progress, as the Continue row reads them), the
  settings and unlockables apart, with back up, restore, delete and copy per part, built on `tools/save_tool.py`'s
  knowledge (CRC, slots) and the launcher's Saves page. Find first where the settings and unlockables live (the same
  `BESLES-53524` file or another in `game\mc0`).
- [ ] **Launcher** (languages, mods, automatic updates) - part (2026-12-11): `launcher/` (docs/MKSM.md, 2026-12-11) has
  Play, the settings pages, the first-run install from the disc image, the saves page (list, delete, back up, restore,
  import from a memory card image), Add to Steam and the update check; second round (2026-12-11): the game's sound settings,
  Classic mode, the text-only language, the games folder, a single exe, updates of the changed files only, installing
  mods, the HD pack download (from `joaodvalexandre/mksm-mods`), compact pages; third round (2026-12-11): the releases
  (the exe and a launcher-only package of the files, range downloads, a release checksum, v0.1.0 published); still to
  do: the HD toggle (with the game's support), the hook menu. Started first on 2026-12-11 (the user), not last. Mods start with the texture packs; a
  settings-recovery path ("Restore defaults" for the video settings) is worth having. The HD texture pack's download
  lives here (the user, 2026-12-10), never in the game: the game only detects a pack already placed (section 1).
  Scope asked for on 2026-12-10 (the user): check for updates (and install them), configure the graphics (aspect,
  fullscreen, frame-rate limit, resolution and quality once done) and the other settings (`settings.ini`: sound,
  language, PC text, Continue row, ...), manage the saves (list, back up, restore, delete, import from a memory card image:
  `tools/save_tool.py` and `tools/mc_import.py` already do the work), the HD pack (download, enable), and a hook
  menu of debug and cheat features (free camera, FOV, game mode, enemy spawner, freeze) in the recompiled game, as
  overrides, turned on or off from the launcher. Merges with the "Add to Steam" item above.
- [x] ~~**Delete the disc image after the install**~~ (added 2026-12-12, the user's request) - done (2026-12-18: step 4
  checked: every test run since 2026-12-12 ran without the image, on the disc map: 31 rooms in all seven areas, one
  player, Ko-op, Versus and Survival, and the boot movies, with no unresolved read). Before: (2026-12-12 night: steps 1-3 done,
  `patches/0094` and the launcher; step 4 checked up to Wu Shi Map 06 only, see `docs/MKSM.md`). The image is large and
  the install has already extracted its files, so the launcher offers to delete it to free the space. Today the image
  is still kept on purpose: the launcher sets `game.iso` (`MKSM_ISO`) to it after the install, and the runtime reads
  from it the sectors the game asks for outside the files it searched by name (`readCdSectors`, `Support.h`: a sector
  of a file never passed to `sceCdSearchFile`, or a sector outside any file). No such read was seen in the runs of
  2026-12-12 up to the first level (none logged `sceCdRead unresolved LBN` without the image), which is not proof
  for every room, mode and movie. Plan, so the image is no longer needed at all:
  1. At install, the launcher also writes the disc's map beside the files: each file's first sector and length (it
     reads them already, `launcher/src/iso9660.h`), and the few sectors that belong to no file (system area, volume
     descriptors, path tables, directory records: a few hundred KB) into one small file.
  2. At start, the game registers every file of the map by its sectors (not only the ones searched by name) and
     serves the other sectors from the small file, so no read needs the image; `MKSM_ISO` stays as an override.
  3. After a verified install (every file's size checked against the map), the launcher asks once "Delete the disc
     image to free <n> GB?", No by default; only an image inside its `games` folder or the one picked for the install,
     never another file, and `game.iso` is cleared. An install made before the map existed offers to write the map
     first (it needs the image, so it is asked before the image is gone).
  4. Check: a long run without the image (every area by Map Select, a movie, Ko-op) logs no unresolved read.
- [x] ~~Movies~~ - done (2026-12-09): the CRI Sofdec movies play, decoded by FFmpeg (`patches/0072`, `0073`, now
  the toolkit's), with their sound; `MKSM_SKIP_MOVIES=1` skips them for test runs.
