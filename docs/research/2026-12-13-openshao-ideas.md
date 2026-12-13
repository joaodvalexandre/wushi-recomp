# OpenShao comparison: ideas for our port (2026-12-13)

## Status: the comparison could not be made

Every OpenShao page was blocked. The one fetch tried (the repository front page, github.com/OAleex/OpenShao)
returned "URL not in provenance set ... retries will fail". Per the instructions no other route (curl, wget, python,
`gh api`) was used. So the tree, README, docs and sources of OpenShao were NOT read.

**Everything about OpenShao below is therefore unread.** Nothing is marked "read in code (high)". The "what they do"
lines are empty on purpose; the "what we do" lines were read in our repository (high where stated). The "ideas" are
questions to put to their code when a fetch becomes possible (guess, low). Nothing was copied from them.

To unblock: send the repository URLs in a user message (or approve the fetch prompt), then repeat the task. The
checklist in the last section says what to look for in each file.

## What we do, per area (read in our repository)

| Area | Ours (high unless noted) |
|---|---|
| Input and button prompts | `src/mksm_overrides.cpp` `installButtonPrompts` (line ~5918, called at ~6002): prompt characters are glyphs of the game's two fonts (normal font struct 0x6DD130, large 0x6CC350), with icon replacement planned from a CC0 pack (`docs/research/2026-12-13-prompt-icons.md`). Bindings: `patches/0096` (remappable, `ps2_pad_bindings.h`), `0097` menu bindings, `0098` stick keys, `0099` reserved Esc, `0100` last-used device. Launcher Controls page: `launcher/src/control_actions.h`. |
| Settings and menus | `src/settings_ini.h` (table shared by game and launcher), `src/z_settings.cpp` (`settings.ini`, env override), `src/z_settings_menu.cpp` (F2 overlay, PC rows in the game's menus), `src/settings_live.h`. Review in `docs/research/2026-12-12-settings-review.md`. |
| Saves | `tools/save_tool.py` (verify, CRC fix, backups), `launcher/src/saves.cpp`, Continue row and delete on Load Game in `src/mksm_overrides.cpp`; notes in `docs/research/2026-12-12-save-manager.md`. |
| Text and fonts | `src/text_pack.h`, `Packs/lang/<code>.txt`, `tools/text_pack.py`, `tools/menu_labels.py`, font labels drawn as text (`MKSM_FONT_LABELS`). |
| Frame pacing | `patches/0080` (draw once per game vblank, vsync), `display.framerate` setting, `src/z_stats.cpp` frame panel, `MKSM_PACING`. Game stays at 60 logic ticks. |
| Sound | `patches/0040-0045`, `0078` (front speakers), `0085` SPU2 tracing, ADX refill lock; research in `docs/research/2026-12-08-sound-crackle.md`, `2026-12-11-sound-options-and-language.md`. |
| HUD and menus | `src/mksm_overrides.cpp` (wide 2D box, `MKSM_WIDE_2D`), `docs/research/2026-12-10-widescreen-2d.md`, `2026-12-12-frontend-menu-review.md`. |
| Crash safety and logging | `[mksm-*]` tagged diagnostics via `MKSM_TRACE_*`, `PS2X_TRACE_GUEST_WRITES` (`0064`), `MKSM_TRACE_NODE_LOOP` guard, `logs/run.log`. No minidump or crash reporter is mentioned in AGENTS.md (medium: not searched exhaustively). |
| Launcher | `launcher/src/main.cpp`, `launcher_core.cpp`, `updates.cpp`, `steam_shortcuts.cpp`, `hd_cache.cpp`, `iso9660.cpp`. |
| Renderer resolution | paraLLEl-GS at the PS2's 640x448 (`patches/0026`, `0083` for 2x); planned native renderer in `docs/research/2026-12-13-native-renderer-design.md` (stage A: GS batches drawn on the host GPU at window scale; stage B: model level). |

## Per area: what they do / what we could adopt

For each area: **They**: not accessible. **Ideas** are questions, confidence guess (low).

1. Input and button prompts. They: not accessible. Ask: do they swap prompt icons by last-used device? Do they
   draw prompts from a texture atlas they own, or from the game's? Do they keep a table of action to glyph?
   Compare with our `installButtonPrompts` and the `0100` last-device switch.
2. Settings and menus. They: not accessible. Ask: file format, live versus restart settings, whether the menus are
   native widgets or the game's own. Compare with `src/settings_ini.h` (shared table) and `z_settings_menu.cpp`.
3. Saves. They: not accessible. Ask: save location (per-user folder?), format conversion from console saves, any
   integrity handling. Compare with `tools/save_tool.py`, `launcher/src/saves.cpp`.
4. Text and fonts. They: not accessible. Ask: how they render text at arbitrary resolution (a vector or
   signed-distance font?), and how they handle translations. Compare with `text_pack.h` and font-label drawing.
5. Frame pacing. They: not accessible. Ask: do they interpolate between logic ticks (a Xbox release often runs a
   variable step), where the limiter sits, how they handle vsync. Compare with `patches/0080`.
6. Sound. They: not accessible. Ask: which audio library, how they mix the game's streams and effects, latency.
   Compare with the miniaudio path in `patches/0040-0045`.
7. HUD and menus. They: not accessible (aspect handling is excluded by the task; see
   `docs/research/2026-12-13-openshao-aspect-map.md`). Ask: how the HUD anchors to screen edges, scale of 2D at
   high resolution.
8. Crash safety and logging. They: not accessible. Ask: crash handler, log file location and rotation, assertion
   style. Compare with our `[mksm-*]` logs.
9. Launcher or front end. They: not accessible; unknown whether one exists. Compare with `launcher/`.
10. Renderer resolution (Xbox Direct3D 8 translated to a modern API). They: not accessible. Ask: where the
    back-buffer size comes from, whether render targets, viewport, scissor and the 2D projection scale with the
    window, how fixed-function state (fog, lighting, texture stages) is mapped to shaders, how they present
    (scaling, filtering). For our native renderer, these are the questions that matter most: our stage A takes GS
    batches (a different input), but the target/viewport/scissor handling, mapping of blend and alpha tests, and
    texture sampling at higher resolution are the shared parts. Confidence: guess (low).

## Ideas that stand on our side alone (medium; from reading our notes, not from OpenShao)

- Check whether a crash handler (a minidump written to `logs/`) is present; if not, a small one is cheap and helps
  player reports. (Needs a search of `src/` and `patches/` for an unhandled-exception filter.)
- The prompt icon plan could reuse the last-device switch of `patches/0100` to choose between keyboard and
  gamepad icons live.

## Ranked table

Since nothing could be read, the ranking is only of what to read first when access exists.

| Idea | Area | Gain | Cost | Risk |
|---|---|---|---|---|
| Their render target, viewport and scissor scaling with the window | renderer resolution | high (feeds the native renderer) | low (reading) | low |
| Their mapping of fixed-function state to shaders | renderer resolution | high | low (reading) | low |
| Their 2D and HUD scaling at high resolution | HUD | medium | low | low |
| Their frame limiter and tick interpolation | frame pacing | medium | low | low |
| Their text rendering at any resolution | text and fonts | medium | low | low |
| Their prompt icon switching by device | input | low (we have `0100`) | low | low |
| Their crash handler and logs | crash safety | medium | low | low |
| Their settings and save layout | settings, saves | low | low | low |

## Checklist for the next attempt (files to open, by name when the tree is visible)

- the README and any docs folder (scope, status, dependencies, build);
- the renderer source: the Direct3D 8 to modern API layer (device creation, `SetRenderState`, texture stage and
  transform handling, present);
- the input source: how the Xbox pad maps and how prompts are drawn;
- the settings and save source;
- any main loop: timing and frame limiter.
For each, note file and function, confidence level, and write only ideas in our own words (GPL-2.0-or-later code
must not be copied into this repository).

## Addendum: what the public README says (read, 2026-12-13; stored copy of 2026-10-30)

Only the front page was readable; `src/` was refused to the fetcher (robots), so no source was read. Ideas from the
README alone (medium: a README states intent, not how it is done):

1. **Render scale 25% to 400%** as one setting: our `display.resolution` is 1x/2x only; the native renderer could take a
   percentage of the window (gain high, cost follows the renderer).
2. **Single-instance lock per data folder** and **portable-saves option**, command-line options for config, data and
   save folders: we have `MKSM_SETTINGS`/`MKSM_LANG_DIR` variables but no lock; two games on one `mc0` could corrupt a
   save (gain medium, cost low).
3. **In-game settings screen with display, graphics, controls, audio and language pages**: ours are the F2 overlay and
   the launcher; a player-facing in-game page is what `MKSM_PC_OPTIONS` rows approximate (gain medium).
4. **Shader-compile stutter is a known issue for them**: a hint that the native renderer needs a pipeline cache on
   disk and a warm-up during the loading screen (as our HD-texture scene list does for pictures) (gain high for the
   renderer, cost medium).
5. **Separate text and voice languages**: our `MKSM_LANGUAGE` is text only; voices come from the disc (gain low).
6. **Mods from a separate catalogue repository, launcher updates**: we have both (`mksm-mods`, release updater).
7. **Frame cap at 60**: same as ours.
8. D3D12 or Vulkan 1.2 (dynamic rendering, timeline semaphores) as their renderer targets: supports the choice
   of a modern explicit API only if the window layer allows it; our research recommends OpenGL in raylib's context.

To go further, someone needs to read `src/` (a local clone is simplest): the first files to open are named in the list above this
addendum.
