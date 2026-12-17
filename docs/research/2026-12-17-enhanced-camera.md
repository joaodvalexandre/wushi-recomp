# The gameplay camera, for the Enhanced Camera (2026-12-17)

A read-only pass over the camera module (Ghidra's pseudo-C and the disassembly of `SLES_535.24`), done for QOL's
Enhanced Camera: angle hold, camera speed, smoothed tracking, recenter. Nothing here was checked at run time yet.
The function names, the structures and the call flow are kept in the private decomp's `maps/Gamecode_camera.md` and
`maps/names-parts/camera.tsv`. Confidence: "read" in the pseudo-C, "disasm" confirmed in the disassembly.

## The cameras

- The manager is `*0x4B23F0`. It has slots 1 to 0x40, and the current index is at `mgr+0x18` (`0x36F848` reads it).
  A camera's vtable is at `cam+0x2D4`, and its update is the vtable's slot `+0x5C`. `0x36F748` updates the current
  camera, then copies the eye `cam+0x140` to `0x6CBDD0` and the angles `cam+0x150` to `0x6CBDE0` (read).
- In one-player play the right stick drives two classes, both made by the room's camera loader (`0x143E40`..):
  - the rail camera, vtable `0x575090`: update `0x158340` → `0x158488`, the eye on a spline;
  - the fixed-position camera, vtable `0x575310`: update `0x15EE00` → `0x15D610`, the eye at `cam+0xA40`.
  In Ko-op and Versus they run `0x158D18` / `0x15DCA8`, which have no stick input.
- Others: the cinematic camera at index 1, the pan camera at 0x3E (the far mode), special cameras at 0x3C, 0x3D and
  0x40, and a developer orbit camera at 0x3F (vtable `0x575400`). The orbit camera is chosen only while `0x5CCF58` is
  nonzero, and nothing writes that address.

## What the right stick does (read; the loads and stores disasm)

- `0x14C468(cam, rot[2])` reads the right stick, bytes 2 and 3 of `0x2C7840`'s output. It applies a dead zone of 30.0
  (`0x4B2D4C`) and scales by the current camera state's speeds: a vec4 at `cam + (cam+0x970 - cam+0x974)*0x70 +
  0x340`, by default 150, 200, 150, 200 (`0x14E5F0`), times π/2048.
- The rates `0x4B2D50` (pitch) and `0x4B2D54` (yaw), in radians a frame, move toward the stick's values by 0.02 a
  frame (`0x4B2D58`, `0x4B2D5C`). Then `rot[0] -= pitch rate` and `rot[1] += yaw rate`. Invert Y is `0x4B23F4`.
- The stick is ignored in Ko-op and Versus, when `cam+0xA2C` is 0, when `0x5CD1F4` is set, when `0x3201B8` says so
  (probably the lock-on), and in mode 0 without the state's permission.
- Every frame the view angles are rebuilt from eye → target, and only this frame's rate is added: at most about 13°
  of pitch and 17.6° of yaw. The rotation is then slerped (0.25 a frame on the rail camera, 0.5 on the fixed one).
  So the stick gives a bounded look-aside that swings back within 10 to 20 frames once released. There is no
  auto-return routine to switch off, and the eye never depends on the stick.

## Smoothing (read; the call sites disasm)

The per-frame factors are set every frame by small virtual functions and applied by `0x36DFB8` (target) and
`0x36DFF0` (eye). In both, t is in `$f12`, a0 is the camera, a1 the output and a2 the desired point.

| What | Field | Rail (`0x575090`) | Fixed (`0x575310`) |
|---|---|---|---|
| Target lerp | `cam+0x220` | 0.2 in mode 2, 1.0 in modes 0 and 3 (`0x15AE68`) | `0x15EF68` |
| Eye lerp | `cam+0x228` | from `cam+0x224` = 0.1 (`0x15AEF8`) | `0x15F000` |
| Rotation slerp | `cam+0x230` / `+0x22C` | 0.25 (`0x15B008`) | `+0x22C` = 0.5 |

Speed caps: the target moves at most 100 units a frame (`0x14DB70`) and the eye at most 200 (`0x14DD60`). Mode 2 also
leads the target ahead of the player's movement (`0x14C860`, lerp 0.029).

## R3 and L3

- R3 runs `0x1498F8`, called from 0x1D72F4. It cycles the distance mode 2 → 3 → 0 (factor 1.0 / 1.5 / 0.75 at
  `0x4B2D44`, mode at `0x4B2D40`) and shows game text 1611 / 1612 / 1610. Mode 3 switches to the pan camera when the
  room has one.
- L3: no pad-reader call tests its bit, so the button is free in play. The hook menu uses it only with `MKSM_HOOK=1`,
  where `z_settings.cpp` binds it to H.
- The manual's "R1 + right stick down changes the camera" was not found in the camera code.

## The plan

Hook targets and their first words: `0x14C468` 27BDFF90, `0x36F748` 27BDFFB0, `0x36DFB8` / `0x36DFF0` 27BDFFE0,
`0x15AE68` 3C02004B, `0x15AEF8` 27BDFFE0, `0x15B008` 8C820280, `0x15EF68` 3C02005F, `0x15F000` 8C820290, `0x14DB70` /
`0x14DD60` 27BDFF50, `0x1498F8` 27BDFF50.

1. **Angle hold**, first in the light form. Wrap `0x14C468`. Before the call, save `rot`. After it, add an
   accumulated offset instead of the game's one-frame rate: `hold += rate * gain * speed`, clamped (about ±45° of yaw
   and ±20° of pitch), and `rot = before + hold`. The game's slerp, collision and framing stay untouched. The hold is
   reset when the current camera changes or on a cut (`cam+500`). A full orbit of the eye around the character (the
   eye `0x6CBDD0` moved after `0x36F748`, walls found with the raycast `0x339178(0x71D4B0, from, to, hit, normal,
   0x14D340)` as `0x14B748` does) would be a later step: the rooms' cameras are rails and fixed points, made for
   their framing.
2. **Camera speed**: a multiplier on the hold's gain. Without the hold, it scales the game's offset:
   `rot = before + (after - before) * speed`.
3. **Smoothed tracking**: in the wrappers of `0x36DFB8` / `0x36DFF0`, only for the two follow classes, replace t in
   `$f12` by `1 - (1 - t)^(1/s)`.
4. **Recenter**: L3 eases the hold back to 0, which is the game's own framing. Facing the camera behind the
   character would need the orbit. The character's heading is inferred at `0x5E6E40+0x94` (4096 units a turn) and the
   camera yaw at `cam+0x154` / `0x6CBDE4`.

Settings to add: `enhancements.camera_hold`, `enhancements.camera_speed` and `enhancements.camera_smoothing` (off in
Classic mode), shown in the launcher's Enhancements group and the PC Settings page. Also `controls.camera_recenter` on
L3, "Recenter camera", with the key below Esc (GRAVE): the runtime's default for L3 (`ps2_pad_bindings.h`, and its
test in `ps2xTest/src/pad_input_tests.cpp`) and the launcher's action table (`control_actions.h`, checked against
`settings_ini.h` by `launcher_tests`) move together.
