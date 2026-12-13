# OpenShao presentation modules mapped onto the PS2 port (2026-12-14)

Read-only study of OpenShao (`D:\Projects\Recomps\OpenShao-main`, GPL-2.0-or-later, recompilation of the Xbox
release) presentation modules, in `src/`: `native_frames.cpp`, `frame_clock.h`, `frame_rate.*`, `frame_status.h`,
`render_frame_state.h`, `model_instances.cpp`, `menu_frames.h`, `aspect_hooks.inl`, `aspect_ratio.*`, `camera_*`,
`brightness.*`, `photo_mode*`, `window.*`, `d3d_reset.inl`, `windows_gpu_select.cpp`, `raster_compat.*`,
`shadow_*`, `bloom_effect_*`, `portal_effect*`, `strip_orientation*`, `wasteland_house_opacity_data.inc`,
`graphics_cache.*`, `pipeline_*`, `linux/vk/vk_backend.cpp` (scale handling), `docs/GRAPHICS_DIAGNOSTICS.md`.

Inspiration only: the mechanisms are restated in my own words; no code is copied. Xbox addresses are useless here
and are not quoted except as a function role. The PS2 addresses quoted are ours (PAL ELF `SLES_535.24`), from
`docs/research/2026-12-12-native-renderer-map.md`, `2026-12-13-openshao-aspect-map.md` and checks made for this note
with `tools/ee_disasm.py` (marked "checked now"). Nothing was built or run.

Confidence: **[code]** read in OpenShao's or our code; **[inferred]** deduced from structure, not seen at run time;
**[guess]** needs a trace. "Xbox-only" = the problem exists only in the Xbox renderer or its content.

Extends, does not repeat: `2026-12-13-openshao-aspect-map.md` (the per-element table C1..M1 and the order of work)
and `docs/MKSM.md` "2026-12-13 - widescreen after OpenShao's model" (fills, clip scissor, movies done).

---

## 1. Frame rates above 60 (priority 2)

Modules: `native_frames.cpp` (the whole mechanism), `frame_clock.h`, `frame_rate.h/.cpp`, `frame_status.h`,
`render_frame_state.h`, `model_instances.cpp`, `menu_frames.h` (written and tested, not wired).

### 1.1 What the product promises [code: README]

Output up to 240 fps (60, 120, 144, 165, 240 or "follow the monitor"), simulation at 60 Hz, menus at 60. Known
issues listed by the authors: bugs "in animations, after loading screens and in some interactions" above 60.

### 1.2 Mechanism: replay the renderer, do not generate pictures [code]

OpenShao never looks at finished pictures (the approach we tried and dropped on 2026-12-10). It re-runs the game's own
render routine more than once per logic update, with interpolated inputs.

1. **The gate.** One hook on the guest routine that does a gameplay frame (one logic update followed by one render,
   called in a loop by the guest's main loop). It is the same shape as our `0x1D7738` (per-tick update: pads, logic,
   `0x2F44C8` render). When the target is 60 or less, or the room is "settling", or a fault latched, the hook is a
   pass-through and the presenter is capped at 60.
2. **The clock** (`frame_clock.h`). Host steady clock, origin at the first call. Ticks due = `floor(elapsed * 60) + 1`
   minus ticks done; `alpha` = the fractional part of `elapsed * 60`. It is asked for **one tick at a time** (limit 1),
   so a slow machine slows the game down instead of running catch-up bursts. A clock that goes backwards or a gap over
   250 ms restarts it and bumps an "epoch" number, which makes every caller throw its captured state away. A simple
   wall-clock design: no dependence on the monitor's refresh, so 144 Hz (uneven 2-3 frames per tick) works without a
   cadence table. (`OutputCadence`, a remainder counter for non-multiples of 60, exists in `frame_rate.h` but is
   unused by the game path.)
3. **The loop.** After asking the clock: if no tick is due but an extra frame is possible, do the extra frame and
   return to the guest as if the tick had run (the guest then calls the hook again at once). If neither is possible,
   sleep in 100 us steps until a tick is due. The pace of output frames comes from the presenter blocking in Present
   with a frame cap (or vsync): the hook itself never waits for the monitor.
4. **A real tick** runs normally, but while it renders, the hook **captures** (copies out) everything the renderer
   consumes and clears: the render queue (a fixed 0x25F0-byte block: the list of things to draw), the render cache
   block (0x950 bytes), the immediate 2D sprite queue (32 records) and the Flash polygon queue (512 records), the
   three font queues (with a validity check on every text pointer), the head of the particle list, the full D3D
   state, the render camera (eye and three rotations: six floats), four animation fields per material (UV scroll
   stamp, two UV offsets, a texture cursor, per material pass), two fade values and a 24-byte screen tint block. Poses
   are captured per model after the pose-rebuild routine returns (only from one call site): the model's 80-byte
   transform block and, per bone (0x390-byte records, up to 512), 160 bytes of local and world transforms; the previous
   tick's copy is kept only when it is exactly one tick older.
5. **An extra frame.** Preconditions ("eligible"): a valid capture exists, the render queue pointer is unchanged, same
   world and room, no menu on the UI stack, no loading flag. It then (a) saves the live copies of the queues, state and
   particles, (b) puts the captured ones back, (c) sets one global flag that makes the renderer draw-only, (d) sets a
   "replay" mode seen by the polygon hooks, (e) calls the render routine, (f) restores the live copies, and (g)
   **validates**: the 14-actor array and three counters must be byte-identical to before. If anything changed, it
   restores them, logs a fault, and the **room stays at 60 fps until the next room change**. Extras skip the real
   fade and tint update (the captured values are written in for the pass and restored after), and use the captured
   material animation fields, so UV scrolling stays at 60 Hz.
6. **What is interpolated:** only the render camera and model poses. Camera: `prev + (cur - prev) * alpha`, per
   component, but a jump (over 100 units in position, over about half a turn in angle) snaps to the new value. Poses:
   the same linear blend over the whole transform block (matrices blended entry by entry, which is not exactly
   orthonormal but fine for 1/60 s), refused if the root moved more than 100 units. Poses are written **after** the
   per-hero physics update (`UpdateCharacters`, which runs inside the render on the Xbox) so the collision code never
   sees an interpolated pose, and written back to the true pose after drawing. **Not interpolated:** particles, fades,
   UV scrolling, the 2D HUD, Flash menus, anything not a posed model. These keep their 60 Hz positions: the judder
   that remains is by design.
7. **Where it gives up** (`frame_status.h`, the reason names show what the authors measured): the render data block is
   invalid, more than 32 sprites or 512 polygons queued, a font queue fails validation, the render queue pointer moved,
   world or room changed, a menu/pause/loading screen is up (these also force presenter cap 60 and the hook falls
   through to the plain path), a material pass differs from the captured sequence (count, object, caller), a frame took
   too long ("late"), the validation fault above. Also: **30 logic updates after every room change** are plain 60
   because heroes are placed during them and Ko-op heroes were once thrown across the room (their issue 59), and any
   frame where the Ko-op placement flag is set.
8. **Telemetry.** Every 600 ticks the hook compares extras produced with the target and, if below about 90 %, logs
   "N of M intervals interpolated, main limit: <reason>" (a counter per block reason, each counted only when no
   extra came between two ticks). A good model for our `MKSM_FRAME_INFO` panel.
9. **`menu_frames.h`** (with a test) blends queued 2D records (polygon vertices, rectangles, text positions and
   colours) between two ticks when the texture, text and UVs match and no point moves more than 160 px: a ready design
   for 2D interpolation. It is not called by the game path (menus are 60 fps), so treat it as a sketch, not a
   proven feature.

### 1.3 Is the problem ours? [inferred]

Yes: the user wants more than 60 and "full speed always" holds. The 2026-12-10 notes say true interpolation "would
take months"; the OpenShao design shows what the real list is and that it is bounded (about ten hook points, each a
save/restore around the renderer, with a fault fallback that makes failure safe). The PS2's cost model differs in
three ways:

- **No capture needed for the draw list.** Our game's per-frame state is rebuilt by `0x2F44C8` itself (the render list
  `0x236A48`, the VIF1 chain, the font queue), so a replay can be "call the render again", not "restore a stored
  queue". What must be saved and restored around it is whatever the render mutates. [inferred: the renderer does
  mutate, see below]
- **The render has side effects on game state** (as on the Xbox): `0x2416A0` computes bone world matrices
  (`0x245A60`) from the local ones, advances the object-table UV animation phases (loop over `0x6683D8`, speed
  `+0x19C`, phase `+0x1A0`), increments frame counters (`0x4F5034`, parity `0x4F5038`), kicks the character texture
  chains by frame parity (`0x231768`), clears the font queues (`0x2F6DD0`), the render list (`0x241FB4`), and
  waits for a field (`0x274940`). The sprite objects' per-frame callbacks (`sprite+0x204`, called from `0x30FD10`)
  animate the HUD and the fades; whether they run in the tick or in the render is **not known** (find: callers of
  `0x30FD10`). Each of these is a thing to save, skip or restore in an extra pass. [map: read; consequences inferred]
- **Presentation.** Our GS path scans out one field per vertical blank and weaves two fields on the CPU; an extra
  picture needs a scan-out of its own. `docs/research/2026-12-13-native-renderer-design.md` plans a native renderer that
  draws every field as a full-height picture and removes the half-line offset: each submission is then a complete
  picture the window can show at any time. Interpolation belongs after that stage, not on paraLLEl-GS (its scan-out is
  tied to the emulated vblank). [inferred]

### 1.4 How to do it on our side

Order, cheapest first:

1. **Side-effect probe (diagnostic, no feature).** In a debug env switch, call `0x2F44C8` a second time right after
   a tick (with the frame wait skipped) and diff guest RAM (sample the 32 MB in 64 KB hashes, then drill into changed
   pages) before and after; print the changed ranges grouped by region (actors `0x5E3A80`, model instances, object
   table, counters, font/sprite structures, render list). This replaces OpenShao's hand-found capture list with a
   measured one, and doubles as the "validation" they run at every extra (compare the actor array and counters).
   Mark: `MKSM_TRACE_RENDER_REPLAY`.
2. **Find the three inputs to interpolate:** (a) the render camera: eye and angles or the view matrix the packet
   builders use (`0x236B08` sets the projection; the camera module `0x1480D8..0x16214C`; the camera config key
   `CAM_FOV` is read into a camera object field `+0x270` at `0x144E5C` [checked now], so a camera object exists with
   the FOV at `+0x270`); (b) bone worlds: the bone array at model instance `+0x18`, count `+0x30`, stride `0x1C0`,
   world matrix at `+0x50`, set by `0x245A60` [map]: on the PS2 it is simpler to interpolate the *locals* before the
   game recomputes the worlds, or the worlds right after `0x245A60`, whichever the probe shows is not re-read by
   logic; (c) the instance root transform (find by diffing).
3. **The gate**: a hook on `0x1D7738` (or on `0x1DC4A8`'s call of it) with the clock described above, limit 1; the
   extra branch calls only the render part. Keep 60 in menus, loading, pause, cutscenes at first (eligible only in
   `0x1666F8`-known gameplay with no screen on the UI stack), 30-update settle after a room change, a per-room fault
   latch.
4. **Presenter coupling.** Do not let the guest thread free-run: the window thread should post "I need a frame"
   (on each of its vsyncs) and the game thread produce an extra only when asked; this keeps a 144 Hz monitor at 144
   and avoids rendering 300 pictures when the window is vsynced to 60.
5. **Report**: the "N of M interpolated, main limit" line into `MKSM_FRAME_INFO`.

Cost: high (hooks on a dozen routines, native renderer prerequisite, many rooms to soak-test). Risk: medium; the
fault fallback bounds it, but every unseen render side effect is a glitch until found (the probe in step 1 is the
mitigation). Gain: high (the most visible QOL item left on frame rate; QOL.md section 2 closed the item as dropped).
What to find first: the probe results and the camera/bone fields.

---

## 2. Widescreen: what is left, and what OpenShao's code adds (priority 1)

Our state after 2026-12-13: box mode (`MKSM_WIDE_2D=center`) with fills/fades to the edges, the clip player's scissor
in the box, movies at 4:3. Open (from the aspect map, in its order): HUD by callback identity, HUD text by producer,
message band and portrait, font and sprite scissors, front-end backdrops cover, gallery/Level Select walls, artwork
fit, cinematic bars.

Things OpenShao's code shows that the aspect map did not spell out:

### 2.1 Structure of OpenShao's 2D handling [code]

- Everything is a **scope** set by a hook around a producer and read by the lowest-level vertex hook:
  `CanvasScope` (depth counter set around the two 2D passes), `SpriteScope` (classification of the sprite being drawn),
  `TextScope` (which HUD producer is queuing text), `FontScope` (the anchor of the text command being rendered). The
  vertex hook (`CorrectUiVertices`, `ExpandViewportTint`) only reads those thread-local scopes. Our `g_spriteHook`
  etc. can follow the same shape: a host-side "current anchor" set by `GuestHook` on the *producer*, consumed in the
  existing sprite/glyph/shape hooks.
- **Text is tagged at queue time, resolved at render time**: when a text command is added to a queue slot, the hook
  stores the anchor for that (queue, slot); when the renderer copies the command out (a second routine, index in
  arg), the anchor travels with it; the glyph draw reads it. Needed because the producer and the glyph packer are
  separated by a queue. Our aspect map section 3.2 step 4 already lists the PS2 routines (`0x37E878` add,
  `0x37FCF8` copy with `$a2` = index, `0x37E4B8` pack).
- **Sprite classification is by identity first, geometry second.** For a sprite: callback value (HUD widgets), the
  two global sprites for bars, the sprite pointer cache of the message manager (band/portrait), and only for fills:
  the atlas rectangle UVs of the white tile. Our geometry heuristics (box width >= 95 %) can stay as a fallback behind
  identity, which is the opposite order from today.
- **The tint expansion is one 4-vertex function with a strict gate**: it only touches an axis-aligned quad whose four
  vertex colours are equal and (nearly) black unless the scope says solid-fill, and only if the quad spans the whole
  canvas (`x0 <= -320.5` ... `x1 >= 319.5`). Anything else returns false and is squeezed normally. Our fills rule can
  adopt the same "all four vertices equal colour" test to avoid expanding a gradient.
- **Photo mode hides 2D by blocking the producers**, not by drawing over: the sprite draw returns at once, the font
  queue add returns, the Flash polygon queue add returns, with an exception flag for the photo mode's own controls.
  Three choke points (`0x265F50`, `0x37E878`, `0x22F510`/`0x373DD0` on the PS2) give a "hide HUD" switch for free;
  useful beyond photo mode (screenshots without HUD, a future setting).
- **The window follows the guest's frame loop**: the aspect value is recomputed from the output size on each
  camera-owning routine's call and on the input poll, so resizing, fullscreen switches and movie playback all pick it
  up. Ours does this in `aspectLoop`; no change.

### 2.2 Remaining gaps, with the OpenShao rule and our step

| Gap | OpenShao rule (already in the aspect map unless marked new) | Our step |
|---|---|---|
| HUD per element | callback identity table; Ko-op top bar stretch; per-corner anchors | one `MKSM_TRACE_WIDE` run in solo, Ko-op, Versus to name each callback (the aspect map's low-confidence rows), then the table keyed by `sprite+0x204` |
| HUD text | producer tag through queue | `GuestHook`s on `0x170AA8`, `0x172038`, `0x173700`, `0x173D68` (OSD group callbacks), side from the group `x < 320` |
| Message band / portrait | image id roles; band flush to the left edge, portrait shifted by its overhang | hook `0x196AA0`; the sprite cache `mgr+0x74` to mark roles |
| Scissor of font and sprites (new detail) | the canvas clip is narrowed on the 2D draws, except the anchored text (an extra depth counter `viewport_text_depth` lifts it for text drawn at the output edge) | font entry's clip box in the `0x37FCF8` copy; exempt entries that carry an edge anchor; sprites: SCISSOR written by the sprite packer |
| Backdrop cover | list of background scenes drawn with the "cover" transform; keys of transition bitmaps | scope around `0x1299E0`; compare our `MKSM_TRACE_LABELS` CRCs with these keys: `0x6280E35F`, `0xC46465E6`, `0x9587CD64`, `0x14BA29FA` (scenery), `0xAB8EFAE9`, `0xFEE6AC1F`, `0x5E21FDB6` (menu to Options), `0xB3940E03`, `0x137124EA`, `0x2BD63191` (menu to Kontent), `0x25055CA7`, `0xA3DF797D` (Kontent categories). The Xbox keys may differ from the PS2 CRCs [open] |
| Gallery wall / Level Select (new detail) | the wall is one bitmap with 8 frames baked in; only the outer 64 px is decorative; extra tiles are mirrored copies of that 64 px strip, added until the output edge, with a pre-flight check that the queue has room (max 256 tiles) | on the PS2 each shape draw is immediate: extra shape-draw calls with shifted matrices (`0x22F510`), bounded the same way |
| Artwork viewer (new detail) | fit the picture into `(640/s_x) x (480/s_y - 64)`; footers moved to match; the viewer's page arrows are hidden in the fitted mode (the original bitmap hides them) | low priority; `fe_Gallery.cpp` |
| Cinematic bars | see section 4 | |
| Tall outputs | y squeeze for portrait windows | not needed |

### 2.3 `aspect_ratio` and `camera_framing`

- `aspect_ratio.h` has `Fit`, `CanvasScale` (min(1, 4/3 / r) on x, the inverse on y), `MovieRect` (movie keeps its own
  w/h ratio, not 4:3). The movie rule is already in our aspect map; for the PS2 we chose "4:3", which is right when
  the Sofdec frame is stored anamorphically, not the square-pixel rule. No change.
- `camera_framing.h` is **not a widescreen module**. It is the "smooth camera" option: it filters the base yaw/pitch
  the gameplay camera consumes each update (a leaky follow, 74 % of the error removed per tick), resets when world,
  room, camera object or the angle jump (> 0.35 rad) changes. It lives with `camera_angle.cpp` ("hold the camera
  angle", camera speed, recenter on a click), all solo-only, off while a screen or cinematic is up. PS2 version: in
  the camera module `0x1480D8..0x16214C` (194 functions); QOL.md item "Enhanced Camera". Cost medium (find the base
  angle pair and the camera-gate routine), gain low-medium, risk low. Defer.

---

## 3. Render resolution and scale (priority 3), window, GPU choice, reset, raster compat

### 3.1 Render scale [code, Vulkan backend; the helper that turns the setting into a scale is outside the tree I read]

- Setting: a percent, 25 to 400, of the window-derived output (README: "render scale"). The backend computes one
  `scale_` from the guest height and the setting; every render target is allocated at `guest size * scale` (rounded);
  a change flushes and drops all targets at the next present (`ApplySettings`).
- Each target remembers both sizes (guest and host). Scissors, viewports and clear rectangles are multiplied by the
  target's own host/guest ratio, not a global.
- **Reading a scaled target as a texture** (post effects, bloom source, shadow map, anything the guest "copies" or
  samples): if the target being read is larger than the one drawn into and the ratio is more than 1.01 host texels per
  guest texel, the draw gets a "wide" flag so the shader box-averages the taps over one guest texel. Without it a
  downsample (the bloom source is 160x120 from 640x480) skips samples at 2x and ghosts. When the guest reads the
  *pixels* back (CPU access), the target is shrunk to guest size first.
- Pipelines are keyed by the scale too (`SetPipelineRenderScale`, a depth-size rule that rounds the scaled width to an
  integer before dividing), because shader constants depend on it.
- Results of the copy are cached ("reuse" images) so a repeated shrink does not allocate.

PS2 relevance [inferred from our census in `native-renderer-design.md`]: our end-of-frame effect is the same pattern:
frame down-sampled to 320x128, depth read as colour, a 16-tap blur from offset sprites, added back. At a scale above
1 in the planned native renderer: (a) the 320x128 chain should stay a fixed-size chain (a render-to-texture at guest
size, sampled with the box rule) or scale everything including the blur offsets, otherwise the glow radius shrinks as
the picture grows; (b) any texture whose address is a target must carry its guest size so UVs stay in guest texels.
That is "read in code" for OpenShao and "inferred" for us. Cost: part of stage A; gain: the whole point of the
resolution setting.

**Percent of window rather than 1x/2x:** our `display.resolution` is 1x/2x of 640x448. OpenShao's slider is
`render height = window height * percent`, with 100 % = window resolution. That matches the native renderer plan
("1x = window, 2x = down-sampled"); a free percent would be a cheap extension once targets are scale-aware.

### 3.2 `raster_compat`: atlas bleeding at scale [code]

At a render scale above 1 with filtering, sprites cut from texture atlases show neighbouring tiles at their edges.
The fix has two parts: the vertex stage snaps pre-transformed sprite positions to a 1/16-pixel grid before scaling
(the NV2A's raster grid; the PS2 GS keeps vertices in 12.4 fixed point, so it is already on that grid), and a
geometry stage detects axis-aligned sprite triangles whose UVs stay inside one texture tile and gives the pixel stage
the sprite's own UV bounds, so samples are clamped to it (with a tolerance of 1/4096; one tile repeated or mirrored is
treated as the same image after an integer offset; rotated quarter turns allowed). For our native renderer the GS
`SPRITE` primitive is *by definition* an axis-aligned rectangle with its own UV rectangle, so the clamp is simpler:
clamp UV to the sprite's rectangle shrunk by half a texel when the backend filters or scales. PCSX2's hardware
renderer does the same with its "sprite" handling. Relevant to HUD and font quality at 2x and in widescreen.
Cost low, gain medium, risk low (apply only to SPRITE with regions/clamps that do not wrap).

### 3.3 `window`, `windows_gpu_select`, `d3d_reset`

- `window.cpp` [code]: one routine places the window: borderless fullscreen = a popup window at the whole monitor
  rectangle (not topmost, not exclusive); windowed = the overlapped style at the requested size, else 80 % of the
  monitor's work area, shrunk to fit using the DPI-aware frame size, centred. A second routine returns the client
  rectangle clipped to the monitor (used to confine the mouse). We already have F11 and `MKSM_MONITOR`; the only
  extras worth checking are the 80 % default and DPI-aware frame maths. Cost trivial, gain low.
- `windows_gpu_select.cpp` [code]: the chosen API (Vulkan or D3D12) is kept across device resets; a **failed Vulkan init
  falls back to D3D12 for the session** with a message box saying so; a launcher setting picks the API.
  `GRAPHICS_DIAGNOSTICS.md`: `OPENSHAO_VK_DEVICE=<substring>` prefers a GPU by name (case-sensitive), `OPENSHAO_VK_VALIDATION=1`
  requests validation layers. For us: when the native backend lands, a **backend fallback chain** (native, then
  paraLLEl-GS, then CPU) with one message and a log line is the same idea; a **GPU name preference** variable (is there
  one for the paraLLEl-GS device pick? check `PS2Recomp` Vulkan init) helps hybrid-GPU laptops. Cost low, gain low-medium.
- `d3d_reset.inl` [code]: Xbox-only. Emulates the game calling `D3DDevice_Reset` at the end of a mode change by
  requiring the same layout, clearing all implicit buffers and depth, and restoring the viewport instead of creating a
  new device. PS2 equivalent: the game's own `PutDispEnv`/`PutDrawEnv` mode switches, which our runtime already handles.
  Not needed.

---

## 4. Cinematic bars, photo mode, brightness (priority 4)

### 4.1 Cinematic bars [code]

- OpenShao: a boolean setting, **off by default** (`enhancements.cinematic_bars`; listed as "optional cinematic bars").
  The game keeps two global pointers to the top and bottom letterbox mask sprites; when the screen-sprite draw routine
  is handed one of them, it either **returns without drawing** (setting off) or stretches the quad to the output
  width (setting on): x mapped to `[0, 640]` of the canvas from the quad's own left/right, y unsqueezed; the sprite's
  own slide and fade are kept. With the bars off, the 3D picture fills the frame in cutscenes.
- PS2: our cutscenes **are** letterboxed (`docs/MKSM.md`: "the letterboxed Goro introduction"). How they are drawn is
  **unknown**. Checked now: the fade sprite pair `*(0x51354C)` / `*(0x513550)` (creator `0x2F7950`) is a 1024x1024
  centred black fade sprite (size 0x400 on both axes at (320, 256)), not the bars; so the bars are something else
  (candidates: rectangle fills `0x24BC60` or the boot dim helper `0x2FA260`; a pair of flash clips; a smaller draw area
  by SCISSOR/FRAME written by the camera module for cutscenes). One `MKSM_GS_DUMP` of a cutscene frame and one
  `MKSM_TRACE_WIDE` line settle it. [inferred, open]
- If the bars are 2D draws: the OpenShao treatment is two cheap hooks (skip, or stretch to the output width) plus a
  settings row. If the 3D itself is rendered into a reduced rectangle (scissor/draw area), then hiding the bars leaves
  a black band, and the "off" option also needs a taller scissor and possibly a FOV change. Cost low-medium once found.
  Gain medium (it is a listed QOL item "Optional cinematic bars"). Risk low.

### 4.2 Photo mode [code]

State machine: Idle / Active / Release, opened by a row of the Select pause menu (not in Versus; allowed in
Campaign and Survival, solo and Ko-op). It takes the pad away from the game while active (the game sees an empty
pad), gathers input from all ports and the keyboard once per frame, and runs on the Select pause (the actors stay
drawn; the world-pause flag would hide them mid-fight).

- **Camera.** Hooked on the camera's per-frame view-update routine, only for the world's current camera. On entry:
  take the last gameplay view (eye and a point 100 units ahead, extracted from the row-major view matrix; the game's Y
  axis points down), start a free camera there, and save six render-camera globals (eye, three angles in 4096ths of a
  turn) and the vertical FOV of the one or two camera objects. Each frame: update a plain yaw/pitch/position state
  (dead zone, speed 900 units/s, clamp pitch 1.4 rad), then **write the render camera globals** (angles by delta so
  game-side limits keep working) and **scale the FOV** by the zoom (0.2 to 1.5). Movement is confined to a cylinder
  around the heroes (range 3000, height 3000; Large 8000/6000; Free = none), widened to include where the camera
  started and both Ko-op heroes. **Tilt** (roll, +/-45 deg in 5 deg steps) is a second hook that rolls the view matrix
  just before the routine that derives the frustum corners from it.
- **Hide the world's 2D**: block sprite draw, text queue add and Flash polygon queue (section 2.1) while active; the
  mode draws its own controls through the same producers with a flag that lets them pass.
- **Photo.** `Ready` state machine: hide the controls for a frame, wait three presents, then copy the frame; "High"
  and "Max" quality raise the render scale 2x/4x for 8 frames first (cap 8K tall) and retry as High on failure; the
  picture is re-stretched to the display aspect, filter/vignette applied, saved as PNG in `Pictures\OpenShao`; F12
  takes a screenshot anywhere with the same writer.
- **Effects.** Filter (none, black and white, sepia, vintage, contrast), amount 0-100 %, vignette off/light/strong:
  a 3x4 colour matrix plus a vignette term, applied (a) by a small pass over the 3D before the controls on screen,
  and (b) with the identical maths by a CPU routine on the saved photo. A darkening backdrop behind the options
  panel keeps its text legible.

PS2 relevance: QOL.md "Photo Mode" is open. What is **independent of the game**: PNG writer and thumbnail notice,
effects (a colour matrix and vignette: one fragment shader in the window blit, plus the CPU copy for saved photos),
render-scale boost for "High/Max" (needs the native renderer's scale), the options model (a plain struct), the F12
screenshot (we already have `PS2X_SHOT_DIR` and `scripts/screenshot.ps1`; a keyed writer to Pictures is small).
What **needs the game**: (1) pause with the actors drawn: the game's Select pause (`0x1666F8`-era pause menu, the pause
descriptor `0x4C7F28` list) must expose a "Photo Mode" row (we already add PC rows to this list), (2) the free
camera: find the render camera (see 1.4 step 2; `CAM_FOV` object field `+0x270` as the FOV; the view matrix inside the
camera module), (3) a roll hook before the frustum is derived, (4) the 2D blocking (our three hooks exist), (5)
exclusion of Versus and fatality scenes (`0x1666F8` = 2; the fatality state flag, find). Order: effects and photo
saving first (usable as an F12 screenshot with filters, no game hook), the camera last. Cost high overall (the camera),
gain medium, risk low-medium (a bad camera write can break the game camera: save and restore like OpenShao does).

### 4.3 Brightness [code]

OpenShao keeps brightness as a float 0..1 in the game's saved options (default 0.5), applied by the game through a
setter that uploads a hardware **gamma ramp**. Two hooks: (a) the brightness page's own handler is wrapped
by caller so the calibration page and the "Press START" page, which share one handler, show the saved value instead
of an uninitialised draft, and "Default" resets the draft; (b) after **renderer setup**, the saved value is pushed
through the same setter once, because the legal and loading screens before Press START never reapplied it and ran
with a zero ramp.

PS2 [checked now]: brightness is applied by the game itself, not the platform: `0x226E00(v)` stores `v * 0.25 * 128`
(0 to 32) into the integer at `0x4F4F24`; the readers are `0x228588` (a ScreenCopy pass: when the flag at `0x4F408C`
is 1 it calls `0x2787D8`, then `0x278308` with the absolute value and mode 3 for a negative offset or 1 for a
positive one, then `0x27B240`: an additive/subtractive full-frame pass on the post-process VU1 image) and the movie
frame draw (`0x2700F0`, `0x27013C` pass it to `0x272D18`), so FMVs get the same brightness. The brightness page is
`0x5CA410`, update `0x134818`, Left/Right 0.01 steps, the saved block `0x5C3F80` (`docs/research/2026-12-10-options-menu.md`).
Consequences: (1) it already works at any aspect (a full-framebuffer pass), (2) the equivalent of OpenShao's boot fix
is to **check that `0x226E00` runs with the saved value before the legal/boot screens** (the defaults function
`0x12E120` sets 0, and the setting is applied when the options are applied; run once with a non-zero saved brightness
and look at the legal screen), (3) with the native renderer a **gamma/brightness slider on the host** is trivial and
can be offered next to the game's own (a PC row), including a contrast row the PAL game does not have. Cost low,
gain low-medium, risk low.

---

## 5. Effects, repairs and caches

| Module | What it does [code] | PS2 / our port |
|---|---|---|
| `shadow_light.cpp` | At room start the first shadow light is seeded at the world origin with a 10000-unit radius and then smoothed toward its real target; the hook recomputes the first target with the smoothing factor removed so the shadow does not slide in at the room's start (guarded to the first light, finite values, distant targets left to the game) | Possibly the same engine behaviour on the PS2 (`Build_Shadows` `0x23E608`, `tgtMakeShadowGeometry` `0x254EF0`), shadows are projected geometry there, not maps. **[guess]** Check by recording the first two seconds of a room load; if the shadow slides, same idea. Low priority |
| `shadow_depth_format`, `shadow_depth_clear.inl`, `shadow_diagnostic*`, `shadow_capture.h` | A D3D12 renderer fix: offscreen depth-only shadow maps use a 32-bit float depth format instead of the 24-bit one because an AMD adapter returned wrong samples from cleared regions; a diagnostic build captures 5 variants for bug reports; the constant depth bias is rescaled for the new format | **Xbox-only** (shadow maps, D3D12 depth formats). The diagnostic-capture idea is useful: F3 writes a folder with textures, shaders, the targets as images and a text log of state; compare with our `MKSM_GS_DUMP` and `tools/gs_dump.py` (we have the equivalent) |
| `bloom_effect_compat.h`, `bloom_effect_runtime.h` | A setting "bloom effect", **off by default**: it skips only the final composite of the Xbox glow effect, recognised by its shape (a 4-vertex fan, vertex shader 0x104, no pixel shader, no depth, additive blend 1+1, the source is the render target itself, destination 640x480, source 160x120); intermediate passes stay | The PS2's counterpart is our end-of-frame effect (down-sample to 320x128, depth as colour, 16-tap blur, added back; the ScreenCopy code `0x2751xx..0x27D6D0`, `front` VU1 image). A "Glow/blur effect on/off" row is cheap: either skip the final additive sprite pass in the backend (identified by its fixed frame mask / destination and FIX blend, see our census) or skip the EE routine that issues it. Doubles as a performance switch (a full frame down-sample and blur). Cost low-medium, gain medium, risk low (confirm the effect is purely additive on top of a complete frame) |
| `portal_effect*` | Repairs a twisted billboard ribbon in the arena-exit portal (rooms 0xA1..0xBF): the sprite producer rotates by an extra camera term; the hook undoes it and rotates the ribbon about its own axis to face the eye | **Xbox-only**, probably (a CPU-built vertex quad; PS2 builds particles in VU1). Verify by looking at an arena exit on the PS2 build; if it shows twisting, the idea is the same, hook the producer |
| `strip_orientation*`, `wasteland_house_opacity_data.inc`, "Survival 5 recovery" in the diagnostics doc | Repairs of **Xbox extra-map content**: strip winding and two-sidedness of known meshes (by signature of vertex and index data) and an erased opacity mask in one texture of the Wasteland house; Survival 5's arena rebuilt from another scene | **Xbox-only content** (the extra maps are not on our disc). One lesson: identify assets by signatures of their bytes, not by names or addresses, and keep repairs data-driven; same approach as our texture-by-asset plan |
| `model_instances.cpp` | Zeroes two uninitialised locals before the model-instance constructor because the recompiled code copied stack garbage into every record | A recompilation artefact; **our recompile may have the same class of issue** (reads of uninitialised stack in the original); relevant only when an unexplained "random" difference shows up between runs |
| `graphics_cache.*` | A small key to bytes file cache (magic, 256 MB cap, 32 MB per record, writes off the draw thread), used for compiled shaders in the D3D12 renderer | Same job as our HD-texture cache; for the native renderer a program-binary cache (`glGetProgramBinary`) keyed by shader hash |
| `pipeline_precompile`, `pipeline_assets`, `pipeline_catalog`, `pipeline_screen_state`, `pipeline_room` | **Shader-compile stutter removal.** (a) Recording: every pipeline used successfully for the first time is written to a recipe file with the room id (the recipe is the inputs of the pipeline: vertex shader hash, vertex declaration decode, pixel combiner state, fixed-function state, plus the hash of the HLSL source so a generator change invalidates it). (b) At start, worker threads rebuild the recipes ("warm") in the background. (c) A **catalogue shipped in the build** (230 KB of recipes with room lists) means the first run is warm too. (d) Per room: when the game starts loading a room's assets, that room's recipes go first, and the room load **waits up to 2 s** (adjustable, 0 = never) on a batch handle until its pipelines are ready ("a batch" = the recipes one asset needs; states Pending, Ready, Failed, Cancelled, Disabled). (e) Known title-wide 2D and post passes are built before their first draw by recreating their fixed state on a scratch device state | For the native renderer (stage A uber-shader plus variants) this is the right plan: record variant keys with the room, warm in worker threads, wait during the loading screen, ship the catalogue of keys the census finds. We have the same shape for HD textures (`Packs/replacements.scenes`, patch 0091). For paraLLEl-GS: check whether its Vulkan pipeline cache is persisted and its shader specialisations warmed (the first room entry hitch). Cost medium, gain high for smoothness, risk low |
| `GRAPHICS_DIAGNOSTICS.md` | Local-only diagnostics guide: one-key frame capture (textures, generated shaders, targets, a text log of blend/alpha/fog/filter state), selected draw steps as image + vertex data, a Vulkan device and validation switch, cache statistics in the log (loaded, hits, compiled, time) | We have `MKSM_GS_DUMP` + `tools/gs_dump.py`; adding "one key = one frame capture with the targets as images" and a cache statistic line is cheap and helps bug reports from players (the launcher's support report) |

---

## 6. Ranked table

Gain/cost/risk: H high, M medium, L low. "Find first" is what to locate in the PS2 code or our runtime before any work.

| # | Idea | Gain | Cost | Risk | Find first in the PS2 code |
|---|---|---|---|---|---|
| 1 | **HUD by sprite-callback identity + HUD text by producer** (aspect map steps 3-4): replace the box heuristics with fixed rules and scopes | H (the biggest visible widescreen gap) | M | L | One `MKSM_TRACE_WIDE` run per mode (solo, Ko-op, Versus) to name each `sprite+0x204` callback; the OSD group callbacks `0x170AA8`, `0x172038`, `0x173700`, `0x173D68`; the text queue triple `0x37E878` / `0x37FCF8` / `0x37E4B8` |
| 2 | **Render side-effect probe** (second call of `0x2F44C8` + guest RAM diff): a measured capture list, the "validation" of OpenShao | H (de-risks #3; useful alone for finding hidden state) | L | L | Where the frame-wait `0x274940` can be skipped on a repeat call; list of changed regions after the repeat; callers of the sprite update `0x30FD10` (tick or render?) |
| 3 | **Frame rates above 60 by replaying the renderer** (clock with limit 1, interpolated camera and bone poses, fault latch per room, 30-update settle, extras only in plain gameplay) | H | H | M (bounded by the fallback) | Render camera eye/angles or view matrix and the camera object (`CAM_FOV` at object `+0x270`, `0x144E5C`); bone world matrices after `0x245A60` (model instance `+0x18`, stride `0x1C0`, world `+0x50`); the UV animation table `0x6683D8`; needs the native renderer (stage A) first for independent pictures |
| 4 | **Render scale as a percent of the window**, scale-aware effect chain (box filter when a scaled target is read by a smaller draw, blur offsets in guest texels, targets keep their guest size) | H | M (in stage A) | M | Which effect passes read targets (census: 320x128 down-sample, 16-tap blur, depth as colour); the GS TEX0/TBP aliasing of those targets |
| 5 | **Sprite UV clamp** to the SPRITE's own rectangle when scaling/filtering (the atlas-bleed fix) | M | L | L | Which GS SPRITE draws sample atlases (HUD atlas, font page); region clamp bits in CLAMP regs |
| 6 | **Cinematic bars: find, then optional skip/stretch** (setting, default off like OpenShao or on) | M | L-M | L | How the PS2 draws the cutscene bars: rectangle fills (`0x24BC60`, `0x2FA260`), a clip, or a smaller scissor; one `MKSM_GS_DUMP` of a cutscene frame. Not the fade pair `0x51354C`/`0x513550` (checked: a full-screen 1024 square) |
| 7 | **Shader/pipeline warm-up with a recipe file and a shipped catalogue**, per room, the load waits on a handle (native renderer); persistent Vulkan pipeline cache for paraLLEl-GS | M-H (smooth first entries) | M | L | The room id source (we have the room watcher), the loading-screen hook; whether PS2Recomp's paraLLEl-GS integration saves a pipeline cache |
| 8 | **Canvas scissor for fonts and sprites** (the aspect map's step 6, rest) with anchored text exempt | M | M | L | Font entry clip box in `0x37FCF8`, SCISSOR writes in `0x37EA18`; sprite packer SCISSOR; HUD slide-in and portrait overhang in side bars |
| 9 | **Front-end backdrops "cover"** and gallery/Level Select wall tiles (identity by clip CRC) | M | L-M | L | The CRCs logged by `MKSM_TRACE_LABELS` vs OpenShao's keys (section 2.2) and the background-layer caller `0x1299E0` |
| 10 | **Effects of photo mode first** (filter, vignette in the window blit; a F12 PNG writer to Pictures), camera later | M | L (effects) / H (camera) | L | For the camera: the render camera and a roll point before the frustum (section 1.4 step 2); the pause descriptor `0x4C7F28` for the row; "Select pause keeps actors drawn" |
| 11 | **Glow/blur effect on/off row** (skip the final additive composite) | M (perf and taste) | L-M | L | The end-of-frame effect's issuing routine in `0x2751xx..0x27D6D0` and its GS signature (destination, FIX blend) |
| 12 | **HUD-hide switch** by blocking the three 2D producers (`0x265F50`, `0x37E878`, `0x22F510`/`0x373DD0`) | L-M | L | L | The three entry points already hooked; a flag |
| 13 | **Brightness: confirm it applies before the legal screen; host gamma row** | L-M | L | L | Whether `0x226E00` runs with the saved value at boot; `0x4F408C` flag semantics |
| 14 | **Backend fallback chain and GPU-name preference variable** | L-M | L | L | The Vulkan device pick of the paraLLEl-GS integration |
| 15 | **Frame telemetry panel** ("N of M ticks extended, main limit: reason") | L (until #3) | L | L | Nothing (it is a counter per reason) |
| 16 | **Smooth/held camera** (Enhanced Camera) | L-M | M | L | The base yaw/pitch pair and the camera-gate routine in the camera module `0x1480D8..0x16214C` |
| 17 | **Shadow start-slide check, portal ribbon check** | L | L (look) | L | A video of a room load and of an arena exit on the PS2 build; likely nothing |
| - | Xbox-only, nothing to port: `d3d_reset`, `shadow_depth_*` (D3D12 format), `strip_orientation*`, `wasteland_house_opacity_data`, Survival 5 recovery, `model_instances` (a recompilation artefact), Windows API selection (D3D12 vs Vulkan) | | | | |

### Notes for the order of work

- 1 and 2 can start now, read-only or tiny, and are independent of the native renderer. 2 is the cheapest way to turn
  "months" into a list.
- 3 and 4 both wait for the native renderer's stage A (independent pictures, scale-aware targets); doing them on
  paraLLEl-GS would fight its vblank-driven scan-out.
- 6 and 12 both need the same observation (how the cutscene bars and the 2D producers behave): one GS dump of a
  cutscene frame answers 6; the hooks for 12 exist.
- The one risk common to 3 and 10: both write the render camera. Keep a single owner of that write (a small "camera
  override" in the override module that photo mode and interpolation both go through).
