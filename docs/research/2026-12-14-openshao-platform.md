# OpenShao: platform, sound, build, launcher (2026-12-14)

Read-only study of `D:\Projects\Recomps\OpenShao-main` (GPL-2.0-or-later, v0.6.0, a native PC port of the same game
recompiled from the Xbox build). Inspiration only: mechanisms are described in my own words, with OpenShao file and
function names as references; no code is copied. Confidence tags: **[code]** read in the code, **[inferred]** deduced.

Scope: platform, sound, build, launcher (modules listed in the task). Not studied here: renderer, input, camera, menus,
campaign features. The SDK itself (`third_party/XboxXBERecomp`) is not in the folder, so what it does is known only from
how OpenShao patches it. [code]

## 0. Shape of OpenShao in one paragraph

OpenShao is a single executable (game + launcher + support worker) built with Clang/LLD from: (a) XboxXBERecomp, a
pinned recompiler plus runtime/HLE layer for the Xbox kernel, D3D8, DirectSound and XAPI; (b) C++ generated from
`default.xbe` at build time (128 `x86_recomp.N.cpp` files, `config/game.toml`); (c) OpenShao's own host code in `src/`.
The game reads the player's disc image directly (ISO/XISO, or a ZIP/folder), nothing is extracted; the original Xbox
audio and movie libraries are part of the recompiled game code, so the host only supplies the DirectSound mixer and
the D3D surface for movies. [code: CMakeLists.txt, game_import.cpp, game_files.cpp]

The big difference from us: they replace the Xbox's API layer (DirectSound, D3D) with HLE, and the game's own sound and
movie code keeps running. We emulate hardware below the game's code (IOP + SPU2, GS, IPU replaced by FFmpeg), so many of
their audio and movie solutions have no direct counterpart; the process and platform ideas do.

## 1. Recompiler organisation, upstream fixes, game-specific code (priority 1)

### 1.1 How OpenShao keeps the SDK upstream

| Mechanism | Where | Notes |
|---|---|---|
| SDK pinned by commit, checked at build | `tools/build_recomp.py` `SDK_REVISION`, `check_sdk()`, `UPSTREAM.md` | The build refuses another revision ("differs from the reviewed integration"). The SDK checkout is never edited. [code] |
| Adapted copies of SDK files, written only into the build folder | `tools/prepare_recomp_runtime.py` (930 lines), `prepare_audio_runtime.py`, `prepare_static_runtime.py`, `prepare_depth_compat.py`, `prepare_graphics_cache.py`, `prepare_pipeline_*.py`, `prepare_perf_present.py`, `prepare_shadow_diagnostics.py`, `prepare_sdl_controller.py`, `prepare_miniz.py` | Each script reads a pinned SDK file and edits it by literal-text replacement. `replace_once()` raises when the anchor text is not found exactly once ("SDK source changed at required host adaptation"). CMake runs them at configure time (`execute_process`, `CMAKE_CONFIGURE_DEPENDS` on the scripts), then removes the SDK's original from the source list and adds the adapted file (`list(FILTER XBE_RUNTIME_SOURCES EXCLUDE ...)`, `list(APPEND ... ${HOST_ADAPTED}/x.cpp)`). [code] |
| Backports of later upstream fixes by hand, with commit ids | `tools/prepare_upstream_fixes.py` (adaptations keyed by upstream commit such as `af7d5ab`, `655fdcd`, `a50a366`), `tests/recomp_upstream_fixes_test.py` | The test asserts each fix's text exists exactly once in the adapted files and in OpenShao's own Vulkan backend, so a fix cannot be lost silently. [code] |
| Tests compile the real adapted or generated code | `tests/recomp_native_output_test.py`, `recomp_difficulty_health_test.py` (take `--compiler --sdk --generated`), unit tests that define `X86_WEAK_FUNC`/`__imp__` stubs and a fake `kernel::CallGuest` (`recomp_audio_load_wait_test.cpp`) | A host override is tested against a synthetic guest memory and checked to preserve the full register context. [code] |
| Dependencies pinned by archive SHA-256 | `CMakeLists.txt` FetchContent `URL_HASH` (miniz), `cmake/Discord.cmake`, `Mods.cmake` (lua, xz, rapidjson), `UPSTREAM.md` | Plus a local patched `miniz_zip.c` produced by `prepare_miniz.py` (ZIP64 offsets) instead of forking. [code] |

### 1.2 How game-specific code is written

- Generated functions are weak. A host override is `X86_FUNC(sub_XXXXXXXX)` (a strong symbol with the same name); the
  original stays callable as `__imp__sub_XXXXXXXX` (declared with `X86_EXTERN_FUNC`). `CMakeLists.txt` requires Clang
  precisely "for the generated weak-function overrides". [code: audio_load_wait.cpp, audio_options.cpp, voice_language.cpp]
- The host calls guest code with `kernel::CallGuest(ctx, address, {args})` and returns with `kernel::Return(ctx, value, popBytes)`;
  guest memory is `kernel::R32/W32/G<T>` and `mem::IsCommitted()`. [code]
- Overrides can be caller-sensitive: they read the return address at `[esp]` and behave differently per caller
  (`voice_language.cpp`: one language getter returns the text language or the voice language depending on which caller
  asked; `audio_options.cpp` `sub_001B1920`). This is how they split text/voice language without patching callers. [code]
- Large features are a `.cpp` with a `*_hooks.inl` included into a translation unit; each feature has a `tests/recomp_*_test.cpp`
  registered in CMake (about 100 CTest entries). `src/` has about 150 files of 20 to 400 lines (`audio_*`,
  `difficulty*`, `survival_*`, ...), none large. [code]
- The `config/game.toml` `[symbols]` table lists library function addresses the host replaces (D3D, DSOUND, CRT) with 0
  where the image has none, plus `[[function]]` extra entry points (the same role as our `config/recomp.toml` entry points). [code]
- The SDK's GameInfo struct (`app::kGame` in `game_info.cpp`: title, settings file, `load/save/init/loaded`, `window`,
  `message`, `ui`, `pad`, `rumble` callbacks) is the SDK's own plug-in interface for a game. It is what our
  `PS2_REGISTER_GAME_OVERRIDE` is to upstream PS2Recomp. [code]
- A generator lists which guest functions a Lua mod may hook, minus the ones the host overrides
  (`tools/prepare_mod_targets.py` writes `mod_routine_targets.h`). [code]

### 1.3 Comparison with our `patches/` + `src/mksm_overrides.cpp`

| Aspect | OpenShao | Us (AGENTS.md, repo) | Comment |
|---|---|---|---|
| Change format | scripted literal replacement in build output | real git patches (`patches/NNNN-*.patch`, 95 files, ~27.6k lines) on a submodule, applied in order, fork branch `wushi` | Ours is the right form for sending changes upstream (OpenShao's scripts cannot be sent anywhere; they re-backport by hand and track commit ids). Theirs gives a precise failure message at the exact anchor; ours gives `git apply` rejects. [code + inferred] |
| Upstream tracking | pinned SHA; later upstream fixes re-implemented per commit id, with a presence test | pinned `$PS2RecompCommit`, fork kept level with upstream, `docs/research/2026-12-12-patches-upstream.md` | Same idea, theirs is a test; ours is a document. A machine-readable table "patch -> upstream PR/commit -> drop when pin >= X" plus a build warning would automate the same discipline. [inferred] |
| Game code | one file per feature, each with a unit test and fixtures | `src/mksm_overrides.cpp` is 6082 lines (bindings, replacements, diagnostics) plus `z_*` files | The unity-batch rule ("a new file must sort after `sub_*`") forces the `z_` prefix but does not forbid splitting. Splitting by feature (audio, menus, pad, text, room watcher) and moving logic into pure headers (`text_pack.h` and `settings_ini.h` already show the pattern) makes them testable on Linux. [inferred] |
| Override testing | stub `kernel::CallGuest`, fake `__imp__`, assert registers unchanged | `ps2xTest` per patch, `tools/tests` for pure headers | Similar for patches; our override module has almost no tests. A stub of the R5900 context and `bindAddressHandler` would allow the same style. [inferred] |
| Build entry | `tools/build_recomp.py` (Python, Windows/Linux/WSL, per-step logs, `--test`, `--configure-only`, `--jobs 1..8` default 2) | `scripts\build.cmd` / `build.ps1`, quick and release profiles, 8 jobs | See the build ideas below. |
| Dependencies | archive SHA-256 | git tags (`raylib "5.5"`, `imgui v1.92.7-docking`, `xxHash v0.8.3`) and a pinned commit for paraLLEl-GS (`scripts/build.ps1`) | A tag can move; a commit or an archive hash cannot. paraLLEl-GS is already pinned by commit. [code] |

### 1.4 Build and release details worth knowing [code: tools/build_recomp.py, docs/BUILDING.md, tools/package_release.py]

- The Windows build captures the Visual Studio developer environment by running `VsDevCmd.bat` into a temp script and
  reading `set` output internally. It never prints it ("may contain credentials"). It starts the build with
  `CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS` so the desktop stays usable, default 2 jobs.
- Linux builds can run from Windows through WSL (`--linux`), build output goes to the WSL filesystem keyed by a hash of the
  source path (`wsl_build_dir`), and the script prints the minimum glibc the binary needs (`glibc_requirement`: objdump
  symbol versions) to check before publishing.
- Release packages are made from an explicit whitelist (`runtime_files()`: readme, licenses); `tests/recomp_package_test.py`
  checks game files and private images are excluded; `checksums.txt` (SHA-256) is regenerated per artifact; a version
  string must match `major.minor.patch[-pre]`; four files hold the version and must be kept equal (CMake, `app.rc`,
  `src/mods/version.h`, `package_release.py`).
- `recomp_distribution_test.py` parses the PE resource tree to prove the icon group is present in the exe.
- Windows and Linux share about 60 source files; Linux has its own `src/linux/` (SDL3 platform, input, audio stream,
  Vulkan backend, 1461 lines plus the backend) and static libstdc++/libgcc so only glibc is required.

### 1.5 What applies to us

1. **Break up `mksm_overrides.cpp` by feature** and keep pure logic in headers with Linux unit tests. Applies. [inferred]
2. **A patch ledger with upstream status** (machine-readable) and, when the pin moves, a script that tries each patch and
   lists the ones that no longer apply. Applies; our git-format patches already carry the context. [inferred]
3. **Anchor-style failure messages** are not needed since patches are real diffs, but the habit of a test per patch holds already.
4. **Pin dependency downloads by commit/hash**: small; applies to raylib/imgui/rlImGui/xxHash tags. [code on our side]
5. **Build politeness**: below-normal priority and hidden window for long builds (we already have 8 jobs by default; AGENTS
   says nothing is built while the game runs). Cheap. [inferred]
6. **Do not adopt** text-replacement adaptation: with 95 patches of up to hundreds of lines, scripts would be worse than diffs.

## 2. Movies (CRI Sofdec) (priority 2)

### 2.1 What OpenShao does [code]

The Xbox SFD library lives in the game's own code (`PSFD00` code section in `config/game.toml`), so the game decodes MPEG
itself and writes frames into a D3D surface it locks each frame. The host fixes only the edges:

| Module | Problem | Mechanism |
|---|---|---|
| `sfd_lock_compat.h` `NeedsWriteInvalidation` | The generic surface-lock path missed small `flags=0` writes, so the movie texture did not refresh | In the adapted `Lock2DSurface` HLE (`prepare_recomp_runtime.py`): when the locked resource is a linear 640x480 or 640x288 surface of the two formats the title uses (0x12, 0x24), mark the GPU copy dirty. Narrow predicate with a unit test (`recomp_sfd_lock_test.cpp`). |
| `sfd_filter_compat.h` | The game turns the console's "soft display filter" on only during movies; gameplay must stay unfiltered | `D3DDevice_SetSoftDisplayFilter` HLE stores a flag; the presentation blit uses 2 taps while it is set, 1 otherwise (D3D12 and Vulkan backends). |
| `aspect_hooks.inl`, `aspect_ratio.h` `MovieRect` | Widescreen must not stretch movies | The movie system's textured quad (four XYZRHW vertices) is rewritten to the movie's own aspect inside the canvas (letterbox/pillarbox). |
| `audio_options.cpp` (`MovieMode`) | Movie audio has stereo (ADX) and six-channel (AIX) tracks | "Surround" in the options selects the movie decoder's six-channel path; the host outputs PCM. |
| `language_pack.cpp` `PlanMovie`, `virtual_file.*` | Voice-language or dub packs need movie audio replaced without shipping the movie | The movie is a virtual file made of segments: original SFD byte ranges plus replacement audio packets, spliced by walking MPEG packets; the payload sizes must match the original tracks exactly. Built lazily on first read (they warn that the first read of a translated movie builds an index and can delay start); `--validate-language-pack` checks all four. |
| `prepare_recomp_runtime.py` (present path) | Movie timing | Present hook logs, once per second with `diag::Perf()`, swaps per interval and the guest's media frame counter. |

### 2.2 Same problem for us?

- Decoding, surface locks, the soft filter: **no**. We replace the SFD playback with FFmpeg (`patches/0072/0073`), so the
  game's own MPEG path and its D3D-like surface do not exist. [inferred from AGENTS.md]
- Movie aspect: **already done** ("movies 4:3" in memory notes), same effect as `MovieRect`.
- Soft filter: the Xbox game asks for smoothing only during movies; on PS2 movies are scaled by our window filter anyway.
  If our FFmpeg frames are drawn through the same path as the game (nearest vs bilinear), movie-only bilinear is a one-line
  option. Small. [inferred]
- **Movie audio replacement** (dubs, translations): possible for us in the FFmpeg path more simply than their splicing:
  because we decode the movie ourselves, a sidecar audio file (`Packs/...`) can replace the SFD's audio at demux time
  without rebuilding an SFD. Only relevant if a voice/dub pack appears; QOL lists separate text/voice languages as new,
  but the PAL disc has English voices only. [inferred]
- **Movie sync/pacing diagnostic**: a once-per-second line with presented frames per interval and the media clock is a
  cheap way to diagnose movie stutter and A/V drift (`MKSM_FRAME_INFO` has no movie counters). [inferred]
- Eager validation of all movies with a command-line check mirrors their `--validate-disc` (reads each required file
  header and size, `VerifyRequiredFiles`): see section 5 (install checks).

## 3. Sound: options, reverb, surround, load waits (priority 3)

### 3.1 What OpenShao's audio is [code: audio_*, prepare_audio_runtime.py]

The Xbox game talks to DirectSound, whose voices, mix bins, per-bin headroom, 3D/I3DL2 and a downloadable DSP effects
image are HLE'd into a host mixer:

| File | Role |
|---|---|
| `audio_mixer.inl` | Per voice: routing from mix bins and their millibel volumes, 3D attenuation by distance curve, panning, stereo fold-down, linear interpolation resample at 48 kHz, fills a 32-sample block of 32 mix buses, then effects, then speaker format. |
| `audio_mix_bins.h` | The bin layout (front L/R, centre, LFE, rear L/R, effect sends), headroom shifts, a stereo fold with -3 dB centre/rear and a normaliser so mono copies on several bins do not add up. |
| `audio_effect_chain.*`, `audio_effects_runtime.inl`, `audio_reverb.*`, `audio_crosstalk.*`, `audio_i3dl2*`, `audio_fixed_point.h` | The game downloads Xbox DSP effect images (reverb, crosstalk cancellation, I3DL2 environment). OpenShao does not emulate the DSP: it recognises the algorithm in each effect and runs a C++ implementation with the same 24-bit fixed point rounding (reverb is a four-channel delay network at 24 kHz; the crosstalk canceller is a two-pair feedback/cross filter with eleven-sample rings). Parameters set by the game (`SetEffectData`, `CommitEffectData`) are stored in guest memory so the game can read them back. |
| `audio_spatial.h` | Equal-power panning between adjacent speakers on a 5.1 ring for 3D voices in surround mode. |
| `audio_speaker_mix.h` | 6-channel to stereo/mono format; a peak limiter (instant attack, 50 ms release) on the final PCM. |
| `audio_output.h`, `audio_xaudio2.cpp`, `linux/linux_audio.cpp`, `audio_sdl_stream.h`, `audio_silent_output.h` | One atomic state word carries mode (Mono/Stereo/Surround), carrier channels (2 or 6), device channels and speaker mask, so the render callback sees mode and device changes coherently. Windows opens XAudio2; Linux an SDL3 stream. Six channels are used only when the device has fronts and surrounds; otherwise stereo. A device-change notification client and the engine's critical-error callback make the output reopen; if no device can be opened, a silent stereo clock keeps the mixer running and retries after two seconds. A hidden test mode (`--background`) uses a silent sink with a fixed 10 ms clock. |
| `audio_options.cpp`, `audio_flags.cpp` | The game's Mono/Stereo/Surround/Digital option is tied to the host: the game's options-apply and options-read functions are overridden so the saved byte, the host output mode and the movie decoder mode agree; `XGetAudioFlags` is answered from the host mode (no AC3/DTS bits). |
| `audio_audit.inl` | `OPENSHAO_AUDIO_AUDIT=1` logs each scene voice twice (level, volume, headroom, bins, 3D distance, gain, source peak/rms); `OPENSHAO_AUDIO_DIAGNOSTICS=1` logs effect block timings and peaks. |
| `audio_compat.inl` | Two title-specific DirectSound quirks: an envelope call accepted only in its audited "off" form (anything else traps loudly), and pitch interpreted as absolute so the file rate is not applied twice. |
| `audio_load_wait.cpp` | See 3.3. |
| `scorpion_*`, `voice_language.cpp` | A preview voice player and the text/voice language split by caller; Xbox-specific features. |

### 3.2 Which audio ideas still apply on PS2

| Idea | Applies? | Why / how to adapt |
|---|---|---|
| **Reverb** | **Yes, in another form.** | Our SPU2 (`patches/0040`) stores the reverb registers and does not mix reverb; effect-bus-only voices are silent (`docs/MKSM.md`, enemy-SFX note). The game uses libsd effect-mode ordinals (32/33 run LIBSD.IRX's own code per the cloud note). The Xbox DSP images are irrelevant, but the SPU2 reverb is hardware with a documented network (psx-spx; PCSX2's implementation is the reference), so implementing it in `iop_spu2` is the counterpart of `audio_reverb.cpp`. Pattern to borrow: keep reverb state outside the voice loop, keep running on silence so tails decay, process in fixed blocks, test with synthetic buffers. Not proven audible in this game; measure which presets the driver sets first (`MKSM_TRACE_LIBSD=1`). [inferred] |
| Crosstalk cancellation | **No.** | It is an Xbox DSP effect for stereo speakers/headphones. Nothing on PS2 does it. (A headphone crossfeed option would be a different, optional feature.) |
| I3DL2 environment | **No.** | The PS2 game positions sounds itself in its driver. |
| 5.1 / discrete surround | **Mostly no.** | Xbox "Surround" is discrete: bins to speakers. The PS2 "Surround" is a mix the game's driver makes (our research: byte at save offset 0x54, `0x2706D0` mono flag, `0x2718E0` stores the mode). Real 5.1 would need a Pro Logic II style decoder on the stereo output; QOL already says "5.1 would decode the game's matrix surround, if it has one". Needs a listening test before any work. Keep `patches/0078` (front pair only). |
| Mono option | Probably free. | The game applies mono itself in its driver (`0x2706D0`). Check that the saved option actually changes the output, with `MKSM_AUDIO_WAV`. [inferred] |
| Output-state word (mode + channels + mask in one atomic) | Marginal | We output fixed 48 kHz stereo; no device layout negotiation. |
| Output reopen on default-device change and on error | **Check.** | We use raylib/miniaudio; WASAPI default-device rerouting is miniaudio's job, and `patches/0044` already switches the SPU2 to the host clock when the device stalls for 250 ms. What to test: unplug a headset during play, switch the Windows default device, resume from sleep. [inferred] |
| Silent test sink | Already have | `PS2X_AUDIO=0` runs the sound unit on the host clock. |
| Peak limiter | Optional | Hardware clamps to 16 bit; a limiter would change character and cost latency-free but could smooth loud scenes on speakers. Low value, easy as a setting. [inferred] |
| Audit logs of voices | Already have | `MKSM_TRACE_SPU2_VOICES` (`patches/0085`). |
| Making the host output setting follow the game's option | Already designed | Our launcher writes the game's sound settings into the save. |

### 3.3 Load-time waits (`audio_load_wait.cpp`, `vblank_compat.h`, `async_load_guard.h`) [code]

- **Problem.** The Xbox game loads a sound partition's header and waits for it by polling a CRI "is it done" function
  (guest address 0x1EBDC0) once per vertical blank (the routine at 0x123920 waits for a VBlank between polls). The SDK
  made the vertical-blank wait a fixed 16 ms sleep, which also lost the refresh phase. On a PC with a fast disk the
  request is finished in microseconds, but each poll costs a whole frame, so the loads strung together in a loading screen
  take frames they do not need.
- **Fix, two parts.** (1) `VBlankClock` (a counter + condition variable ticked by the host's vblank) replaces the fixed
  sleep in `D3DDevice_BlockUntilVerticalBlank`: a waiter wakes on the next real tick (25 ms safety timeout). (2) The
  override of the sound-partition loader, only when called from one known call site (return address 0x152026), polls the
  CRI status every 250 microseconds up to one frame (16.667 ms), yields to the audio loop once per interval, falls back to
  the original routine on an error status, and restores the whole register/stack state exactly (the unit test mutates the
  guest callback's registers and flags to prove it). Other callers keep the original behaviour.
- **`async_load_guard.h`.** Range checks for guest spans before a recompiled loader copies them
  (`CommittedSpan` page by page, `Stop(reason, record, requested, destination)` ends with a logged reason) so a corrupt
  asynchronous load fails with a diagnosis instead of an access violation. Used by the strip-orientation and EWDF
  decompression hooks.
- **Do we have the same problem?** Likely, but **unmeasured**. The PS2 game also polls CD/RPC completion from its frame loop
  (`sceCdSync`-style waits, `docs/MKSM.md` notes loading screens) and our CD reads and IOP RPC are not paced by a real
  drive, so any per-frame poll loop wastes up to a frame per sequential request. Our memory note "Full speed always: 60 fps
  in every room and load" is about frame rate, not load duration. Plan: count, during a room load, the requests that complete
  in under 1 ms host time but are observed a frame later; if the sum is seconds, hook the one or two polling loops (same
  trick: poll finely up to one frame, call-site restricted, registers preserved) or run the loading screen's frames without
  the frame limiter. [inferred]
- **`async_load_guard`-style checks** are worth adding around our own hooks that touch guest memory from a worker thread
  (it is how the HD/room preload work could fail). Small. [inferred]

### 3.4 Surround and "Digital" option text [code + inferred]

OpenShao also controls what the game thinks the console's audio configuration is (`XGetAudioFlags` answered from the host
mode). Our equivalent is that the game reads the save byte, and the PAL game has no console-level audio configuration the
host needs to answer (no dashboard setting is read, as far as `docs/research/2026-12-11-sound-options-and-language.md`
shows). Nothing to adopt.

## 4. Single instance, data folders, crash and support reports, privacy (priority 4)

### 4.1 Single instance [code: host.cpp `ShowAlreadyOpen`, `runtime_paths.cpp`, `save_storage.cpp` `DirectoryLock`]

- A hidden file `.lock` in the data folder is opened with exclusive sharing (Windows `CreateFileW` with share mode 0;
  Linux `flock(LOCK_EX|LOCK_NB)`). A failed open with a sharing/lock violation sets `DataInUse`. The OS releases it on any
  exit or crash, so there is no stale-lock cleanup.
- The second process finds the first by window class (the launcher registers `OpenShaoLauncher`, the game its own title),
  restores it if minimised, brings it to the foreground and exits with code 9 (`kAlreadyOpen`); with no window found it shows
  a message box. Diagnostic and test runs use an isolated data folder and skip the lock.
- The same lock mechanism guards the mods folder during installs and the save folders (`DirectoryLock` is generic), and
  a pending folder move waits for the lock.
- **Us:** none today (no mutex, no FindWindow in `src`, `launcher/src` or patches). Two instances would write the same
  `game\mc0` save file, `settings.ini` and `continue.txt`, and a half-written save is called corrupt by the game. AGENTS.md
  only asks the *agents* to run one at a time. Adopt: exclusive `.lock` in the game folder taken by the game executable
  (and by the launcher for installs/updates), second start focuses the first window, an environment override for deliberate
  parallel diagnostic runs (`MKSM_HOST_PAD=0` implies such runs exist). Small, safe. [inferred]

### 4.2 Data folders [code: runtime_paths.cpp, path_preferences.cpp, legacy_folders.cpp, file_ops.cpp]

- Defaults: settings, logs, cache, crash dumps, mods and `game-source.toml` in `%LOCALAPPDATA%\OpenShao`; saves in
  `Saved Games\OpenShao` (Linux: under `XDG_DATA_HOME`). The executable folder holds only the exe.
- Overrides: `--data-dir`, `--save-dir`, `--portable-saves` (saves in `hdd` beside the exe); hidden `--background` uses
  `runtime-data` beside the exe for tests (no lock).
- `paths.toml` ("the locator") stays in the default folder and says where data and saves really are, plus an optional
  `pending` move. **The move happens at the next start, before logs open**, by copying to a sibling staging folder,
  verifying every file byte for byte, publishing with a rename, writing the new locator, and only then deleting the
  originals that match. A failed move leaves the old folders in use and records a warning. Rules: no nested/overlapping
  folders, destination empty, no symlinks, the locator and `.lock` are not copied, and stored absolute paths inside the
  moved data (the disc path in `game-source.toml`) are rewritten.
- `legacy_folders.cpp` recognises a previous release's default folder by its content (not by name) and renames it, so a
  project rename does not lose data; stored paths are rewritten.
- `atomic write` helper (`files::AtomicWrite`), `UniqueSibling`, `Within`, `SafeRelative` are small utilities reused
  by updater, mods and paths.
- **Us:** everything lives beside the exe in the folder the launcher makes (`game\`, `Packs\`, `settings.ini`, saves in
  `game\mc0`, backups in `saves\`). Consequences: portable and simple, but (1) deleting or re-extracting the folder loses
  saves; (2) the HD pack and its BC7 cache (`Packs/replacements*`, several GB), the extracted disc and the saves cannot be
  moved to another drive from the UI; (3) a read-only or Program Files location breaks writes. Ideas:
  a "Move folder" action with the verified-copy-then-publish pattern (apply on next start, before files are opened),
  and saves optionally outside the install folder. The launcher already has save backup/restore. Medium. [inferred]

### 4.3 Crash and support reports [code: support_report.cpp, support_worker.cpp, runtime_paths.cpp `ReportError`, prepare_recomp_runtime.py exception filter]

Design:

1. **Out-of-process watcher.** At startup the game starts a second copy of its own executable with
   `--support-worker <task>` (hidden, no window) and shares a 4096-byte state file mapped into both processes (a status
   word, ready flag, exception code and address, the parent's image base, a copy of the Windows exception record and
   context). The worker identifies the parent by pid and process start time (so a recycled pid is not mistaken), signals
   ready, and polls.
2. **On a native crash**, the game's exception filter logs the exception, publishes the record and context into the shared
   state and waits up to 10 seconds. The worker then calls `MiniDumpWriteDump` for the *parent* process, with the
   crashing thread's context, with data segments, handle data, thread info, indirectly referenced memory, full memory info
   and module paths filtered (`MiniDumpFilterModulePaths`); no full memory. The dump is written to `.partial` and renamed.
3. **A silent death** (killed, abort, power-style exit) is also detected: if the parent disappears without the "normal
   shutdown" flag set, the worker reports it, noting "stopped before a normal shutdown" and the exit code.
4. **Managed errors** (`paths::ReportError`) use the same report path with a reason string, without a dump.
5. **The report** (`support::Generate`): a ZIP written as `.partial` then renamed, in `<data>\reports`, containing
   `report.json` (version, kind, redacted reason, UTC microseconds, platform, dump status, filtering note, the graphics API
   and device per log), `settings.json` (a whitelist of keys, numbers and booleans only; strings redacted and cut at 256
   characters), `mods.json` (ids, versions, enabled flags), the last three session logs (each at most 1 MiB, if longer the
   head and tail with a truncation marker, cut at a line start so a path or token is not split before filtering; lines over
   16 KiB replaced by a placeholder; symlinked logs refused), and `crash.dmp` only if it validates (regular file, `MDMP`
   header, stream directory sane, at most 512 MiB; streamed into the ZIP, not loaded).
6. **User flow.** A dialog shows the reason, the ZIP path and says to attach it to a GitHub issue; it opens the folder with
   the ZIP selected. Nothing is uploaded. The launcher's Support page: Generate report, Open reports folder, Report a bug,
   which opens a GitHub issue form (`issue_link.h`) prefilled only with version, platform, renderer, display and frame-rate
   settings and languages (no paths, accounts or hardware ids), copies the same text to the clipboard (the URL has length limits), and
   picks the crash form when a dump is in the ZIP. The dialog does not appear on non-interactive desktops (`Interactive()` compares desktop names) and
   `ClipCursor(nullptr)` frees a captured pointer first.
7. **Policy.** `CONTRIBUTING.md`: never upload game files or private data; crash dumps are mentioned as something to strip
   before public sharing.
8. **Tests.** `support_report_test.py` plus six edge scenarios (empty, corrupt, unicode, fallback, truncated, long-line),
   a launcher test, `recomp_support_privacy_test`, and a crash fixture that really crashes a process (`recomp_support_crash_test.py`).

### 4.4 Privacy redaction [code: diagnostic_privacy.cpp]

`privacy::Redact(text)` is applied at two points: at the **log boundary** (the build patches the SDK's `log.cpp` so every
message is redacted as it is formatted, `prepare_recomp_runtime.py`) and again when a report is built (older logs, other
sources). It runs, in order:

1. `http(s)://` and `ftp://` URLs -> `<URL>`; e-mail addresses -> `<EMAIL>`.
2. `authorization:` values, and `token|password|passwd|secret|api_key|access_key` followed by `=` or `:` (quoted or bare) -> `<REDACTED>`.
3. `username|computername|hostname|account|userdomain` keys -> `<IDENTITY>`.
4. Windows drive paths, UNC paths and POSIX absolute paths -> `<PATH>`, **dropping the rest of the line** after the path start
   (paths may contain spaces; "prefer losing the rest of a line to leaking a profile name").
5. IPv6 and IPv4 addresses (octets validated).
6. The machine's own identities (`USERNAME`, `USER`, `COMPUTERNAME`, `USERDOMAIN`, `LOGNAME`, `GetUserName`, `GetComputerName`,
   hostname, Unicode forms) as whole words, case-insensitively, anywhere in the text -> `<IDENTITY>` (so a profile name in a
   message with no path is still caught).

Design cautions in the code: per-line processing to bound regex stack use; length cap per line; redaction also applied to
error strings, the reason shown in the dialog, and string settings; the crash dump is not redacted (it holds no full memory;
filtered module paths) and is only included on purpose. [code]

### 4.5 What applies to us [inferred unless noted]

- **We have no crash handling at all in the runtime or launcher** (no `MiniDump`/`SetUnhandledExceptionFilter` in `src`,
  `launcher/src` or patches; the only hit is in the GS backend). A player's failure today is a silent exit and
  `logs\run.log` only if started by script.
- The out-of-process worker is a good fit **because we already have a second process**: the launcher spawns the game and
  waits (it can already "reopen after game"). The simplest first step is not a dump: the launcher notices an abnormal exit
  code (0xC0000005 etc.), collects the game's log, redacts it and offers "Report a bug". A dump needs the in-process filter
  plus a helper, as OpenShao does (a dead process cannot be dumped).
- **Redaction.** Our logs carry `D:\...` paths (`MKSM_ISO`, game folder, HD pack, the Windows user's folders in launcher
  logs), thread names, and the `[mksm-*]` lines. A port of the six rules above (in the launcher, a C++ function with tests)
  covers the same ground; the identity rule is what protects a profile name inside a path-less message. Keep it in one
  function, apply it at report time (cheaper than at log time), and test with synthetic logs on Linux.
- **Settings whitelist**: our `settings.ini` has paths (`game.iso`, HD pack, discord id): a key whitelist avoids leaking them.
- **Issue link with settings text**: our launcher already opens GitHub; a prefilled form with display, resolution, HD textures,
  frame-rate limit and version is nearly free.
- Report location/zip: `miniz` is in OpenShao; our launcher builds its own packages (`wspak`), so a ZIP writer exists or is
  easy.
- **Single-instance and crash worker share infrastructure** (the data folder, a state file). Do them together.

## 5. Launcher, updater, mods (priority 5)

### 5.1 Launcher [code: launcher.cpp (1518 lines), launcher_art.cpp, launcher_settings.*, launcher_text.*, resources/launcher/*.json, launcher_window_*.cpp]

- **Same executable** as the game: with no args it opens the launcher (Dear ImGui on D3D12 or Vulkan), a game start
  closes it and runs in-process; `--no-launcher`, `--setup`, `--configure` skip or reduce it. A language change restarts a
  child process that pre-checks resources, then hands over (`restart.cpp`, `restart_process.cpp` `Child`, `AwaitParent`):
  the child must not take the parent's locks until the parent releases them.
- **Pages:** Play, Mods, Files, Support, About, plus Game (pick/replace the source) and Language. The Files page lists the
  game source, saves folder, data folder (Move, Open), reports, "Restore video defaults", launcher language, update
  checks toggle, Discord toggle. Gamepad/keyboard navigation of the launcher itself (`launcher_input_capture.h`).
- **Settings model** `launcher::Settings` with `Validate()` (bounds and enum checks, errors shown), `Read(table)` and
  `Merge(table, settings)` so unknown keys in `settings.toml` survive a rewrite; `ApplyInGame(settings, save)`; the file is
  written atomically (`Write`). `launcher_settings_test` covers it.
- **Launcher text** is 6 JSON catalogs (en, fr, de, es, it, pt-BR), independent of the game language; a validator
  checks that every catalog has the English keys and the same `{placeholders}`; the language is picked from system locales
  by exact code, then primary subtag, else English (`launcher_text.*`, `launcher_text_test.cpp`). Lookup falls back to English, then to the key.
- **Own visual identity** (policy: do not use the game's artwork in the launcher); fonts embedded with licences.
- **First run / import** (`game_import.cpp`, `game_setup.cpp`): the player picks an ISO, XISO, ZIP or folder; checks, in
  order: readable image, `default.xbe` found and at most 64 MiB, its **SHA-1 equals the supported build's** (message: only
  the original USA/Europe release), then a table of required files each with minimum size and, for some, a header
  signature (`PWF ` for the main archive, the MPEG pack header for the five movies), read from the folder or the image
  with bounds checks against the image size; messages distinguish missing, incomplete, unreadable and bad-header. A ZIP is
  imported with a Windows progress dialog. Nothing is extracted from an ISO. The choice is remembered in `game-source.toml`.
- **Discord** (`discord_presence.*`): two states (Launcher, Playing), a toggle, disabled for every non-interactive
  mode and by `OPENSHAO_DISABLE_DISCORD=1`; the library owns the reconnecting thread; nothing is registered with Discord.
- **Performance overlay** (`performance_overlay.*`): F9 toggles a corner panel with version and FPS/ms; message hook
  consumes the key (no polling of global keys while hidden runs).
- **Hidden-run switches for tests**: `--background`, `--timeout`, `--virtual-gamepads`, `--launcher-test <file>` (drive the
  launcher without a window), `--paths` (prints the folders as JSON), `--info`, `--validate-disc`, `--register-disc`,
  `--validate-language-pack`, `--support-report`. These let CTest run real startup checks without stealing focus, cursor or audio.

What we have already and where we exceed them [code on our side, `AGENTS.md`]: first-run install from a disc with a disc
map and delete-the-image offer, delta updates by byte ranges (`wspak`), update reminders (Update, Remind me later, Never
remind me), "Add to Steam", HD pack download and BC7 cache, save manager, controls page, settings in the game and the
launcher. Where they exceed us:

| Item | OpenShao | Us |
|---|---|---|
| Launcher translations | 6 catalogs with a key/placeholder validator and locale detection | (not found in `launcher/src`; QOL lists languages as open) |
| Settings rewrite preserves unknown keys; `Validate()` | yes | `settings.ini` shared table in `src/settings_ini.h` has its own parser; unknown-key behaviour not checked here |
| "Restore video defaults" | a button | QOL says it is "worth having" |
| Issue form with prefilled environment, clipboard copy | yes | no |
| Folder move with verified copy | yes | no |
| Single instance, crash worker, redaction | yes | none |
| Linux target | yes (SDL3, Vulkan, flock, XDG, glibc check) | Windows only (launcher uses Windows dialogs/Steam registry) |
| Hidden-run test switches | yes | `scripts\run.cmd`, `MKSM_*`, `PS2X_*` env vars |

### 5.2 Updater [code: updater.h/.cpp; mods/http.cpp, sha256.cpp]

- Source: GitHub `releases/latest` JSON; accepts only download URLs starting with the project's `releases/download/` prefix
  (a malicious or mistaken asset URL is ignored). Package name derived from version and platform. The expected SHA-256 comes
  from the asset's `digest` field when present, else from the release's `checksums.txt`; the file is verified before use.
- Download: HTTPS only (WinHTTP; `libcurl.so.4` opened dynamically on Linux), redirects restricted (no HTTPS to HTTP), a
  size ceiling (512 MiB), progress and cancel.
- Install (`Install()`): extract the whole package in memory (ZIP and tar.gz both supported, with their own gunzip and
  tar reader that checks the gzip CRC and size, PAX long names, and **rejects unsafe relative paths**), stage every file as
  `*.new`, then for each: move the current file to `*.old` (Windows allows renaming a running exe), move `*.new` in; on
  any error roll everything back; record the `.old` files in a cleanup list processed (and validated: only `.old`, only
  inside the folder) on the next start. Relaunch passes the original arguments (carefully quoted on Windows) or `execv` on Linux.
- Check policy: automatic check at most every 2 h, manual every 15 min, state persisted in `check-state.txt`; an HTTP error
  carries `retry_at` (rate limit) that blocks further checks, capped at 48 h so a bad value cannot disable updates forever. [code]
- **Us:** our launcher already does delta updates, a release checksum in `bin\release.txt` and `.old` replacement
  (`updates.cpp` lines near 707) and reminders. Gaps worth closing: the URL allow-list for assets, and a persisted
  check interval / rate-limit backoff (GitHub's unauthenticated API allows 60 requests an hour per IP; a launcher started
  often from a shared IP can hit it). [inferred]

### 5.3 Mods [code: docs/MODS.md, src/mods/*, tools/prepare_mod_targets.py, language_pack.cpp, virtual_file.*]

- **Catalog** `mods.json` fetched from the mods repository's raw master branch: each mod has id, name, type
  (`language|texture|data|gameplay|mixed`), authors, install dir (`packages/<id>`, `languages/<id>`), and **versions** each
  with `recomp` (minimum app version), URL (must be a release asset of the project's own repositories, matched by owner),
  size and SHA-256. Unknown types show "Update OpenShao to use this mod type" instead of failing.
- **Package** `.tar.xz` (own xz and tar readers; xz dictionary capped at 64 MiB; CRC64 checked) with a `mod.json`
  manifest: files with SHA-256, **patches**, scripts, dependencies (`id` + minimum version), conflicts, features.
- **Content-addressed patches (VCDIFF/xdelta) against the player's own files.** A mod does not ship the game's data;
  it ships deltas whose source is a named piece of the original game (a file range, or a WAD record) with a source hash and
  a target hash; at install the launcher reads the source from the player's disc or folder, applies the delta, verifies
  both hashes. This is the mechanism that makes "mods for a game we cannot redistribute" workable. (`mods/vcdiff.cpp` is an
  87-line RFC 3284 decoder that also checks xdelta3's per-window Adler-32.) [code]
- **Conflict rules** (`activation.cpp`): two mods cannot replace the same file, archive record, voice or font; replacing a
  whole archive conflicts with replacing parts of it; a whole voice bank conflicts with individual recordings; routines
  cannot replace the same function (before/after hooks can share a target); dependency cycles rejected.
- **Install transaction** (`manager.cpp`): a journal `transaction.toml` records the destination and the backup name; the
  old version is renamed to a `.backup-*` folder, the staged folder renamed in, the registry (`installed.toml`) committed,
  then the backup removed; `Recover()` at startup finishes or rolls back from the journal and refuses journals with unsafe
  paths. A `DirectoryLock` on the mods folder serialises installers and the running game (a mod cannot change while the game has it mounted).
- **Routine mods (Lua 5.4 sandbox).** A script returns hooks `{address, before|after|replace}` for guest functions; callbacks
  get the CPU registers and flags, and `game.read_*`/`write_*` on guest memory with staged writes committed only if the
  callback succeeds; limits: 8 MiB per script, 64 MiB total, 100,000 instructions per callback, 256 writes, 1 MiB script; no
  files, processes, network, `pcall`, coroutines or metatable changes; an error disables that script for the session and a
  failed replacement falls back to the original routine. Hooks cover translated function entry points only; functions the host
  overrides are not offered (the generated target list). Byte patches to the executable are rejected explicitly because code
  is recompiled.
- **Language packs** are mods too: the original language slot is replaced by data (text, fonts, voices, movie audio) at
  read time through virtual files (segment tables over the original and the replacement bytes), so the disc is never modified.

### 5.4 What applies to us [inferred]

- Our mod surface today is the HD texture pack (zip or folder) downloaded from `joaodvalexandre/mksm-mods`, text packs
  (`Packs/lang/*.txt`), the MKSMHook integration idea, and `Packs/` pictures. The OpenShao ideas that fit:
  1. A **manifest with per-file SHA-256, minimum game/launcher version, dependencies and conflicts** and a catalogue JSON
     (we already host the repo; `mksm-mods` is "private for now").
  2. **Install transaction with journal and recovery** for packs that are several GB (HD pack, cache): an interrupted install
     currently leaves partial files; the journal pattern is small.
  3. **Owner-matched download allow-list** for pack URLs.
  4. **Delta mods against the player's data** become relevant if we want gameplay data mods or audio/dub mods without
     shipping disc data; texture packs do not need it.
  5. **A hook script layer** is the sandboxed way to bring MKSMHook-like features: our override module already binds addresses
     (`bindAddressHandler`); a Lua layer with before/after/replace on EE function entry, register context and checked
     memory access would let mods exist without rebuilding. Large effort; the guest ISA and our calling convention (MIPS
     registers, the scratchpad, SMC risk) differ from x86 stack hooks. Treat as a later, optional project. [inferred]
  6. Virtual-file overlays are the pattern if we ever allow replacement of disc files (voices, movies): we extract to
     `game\`, so a replacement is a file placed in the folder, which is simpler; the overlay is for not touching the disc.

## 6. Ranked table

Gain: what the player or the project gets. Cost: S (hours) / M (a day or two) / L (a week or more). Risk: of regressions or
wrong behaviour on the real game. Confidence: C = read in code, I = inferred.

| # | Idea | Gain | Cost | Risk | Conf. |
|---|---|---|---|---|---|
| 1 | Single-instance lock (exclusive `.lock` in the game folder, second start focuses the first window, env override for diagnostic runs) | Prevents save and settings corruption by a double start; trivially visible | S | Low (must exempt agent test runs) | C (their design), I (our need) |
| 2 | Support report in the launcher: redacted log zip + settings whitelist + prefilled issue form | Real bug reports from players without screenshots or log hunting; privacy-safe | M | Low | C |
| 3 | Crash capture: launcher notices abnormal exit and attaches the log; later an in-process filter + helper writing a minidump | Today a crash leaves nothing; this is the biggest support gap | M (log only) to L (dump worker) | Medium (exception filter in a heavily threaded runtime; dump size/privacy) | C |
| 4 | Redaction function (URLs, e-mail, tokens, paths, IPs, machine/user names) with Linux tests | Needed by 2 and 3; protects the user's name and folders | S | Low | C |
| 5 | Measure load-time polling waste; if confirmed, hook the per-frame completion polls (fine polling up to one frame, call-site restricted, registers preserved) or lift the frame limiter in loading screens | Possibly seconds off every room load, the most visible speed win | M (measure S) | Medium (timing sensitive; wrong site hurts audio/streams) | C (their fix), I (our problem unmeasured) |
| 6 | Split `mksm_overrides.cpp` into feature files and move logic into testable headers | Maintainability, tests on Linux, easier upstream patches | M to L (6082 lines) | Medium (unity-batch order; must keep the recompile cost low) | C/I |
| 7 | SPU2 reverb in `iop_spu2` (psx-spx/PCSX2 algorithm), run on silence, fixed blocks | Closer sound (halls, caves), fixes effect-bus-only voices | L | Medium (CPU budget on the IOP thread; can sound worse if the preset is misread); first check which presets the game sets | I |
| 8 | Folder move with verified copy and pending-at-start (HD pack, cache, game files, saves to another drive) | Disk-space relief for multi-GB data; safe relocation | M | Low-medium (large copies, path rewrites in `settings.ini`) | C |
| 9 | Updater hardening: asset URL allow-list, persisted check interval and rate-limit backoff | Fewer failed or abusable updates; fewer GitHub 403s | S | Low | C |
| 10 | Install checks like `VerifyRequiredFiles` (minimum size and header signature per required file, clear message) and a `--validate` command line | Clear first-run failures; catches truncated extractions | S | Low | C |
| 11 | Launcher translations (JSON catalogs with key/placeholder validator, locale detection) | Reach beyond English players | M | Low | C |
| 12 | "Restore video defaults" and an issue-form environment text in the launcher | Recovery from a bad window/resolution setting | S | Low | C |
| 13 | Pack manifest with SHA-256, min version, dependencies, conflicts; install journal and recovery; owner-matched download URLs | Safer HD pack and future mod installs | M | Low | C |
| 14 | Build politeness: below-normal priority, hidden window, printed glibc minimum when a Linux target exists | Usable PC during builds | S | None | C |
| 15 | Pin dependency downloads by commit or archive hash (raylib, imgui, rlImGui, xxHash) | Supply-chain and reproducibility | S | Low | C |
| 16 | Machine-readable patch ledger (patch, upstream PR/commit, drop-when) and a script that reports the patches that no longer apply at a new pin | Cheaper upstream bumps | S to M | None | I |
| 17 | Movie diagnostics line (presented frames per interval, media clock) | Faster diagnosis of movie stutter and A/V drift | S | None | C |
| 18 | Output reopen test on default device change and device removal (and a restart of the stream if miniaudio does not recover) | Fewer "sound died" reports | S (test) to M | Low | I |
| 19 | Peak limiter as an optional setting on the final mix | Smoother loud scenes on speakers | S | Changes character; keep off by default | C |
| 20 | Linux/Steam Deck target (SDL, flock/XDG paths, Vulkan already used by paraLLEl-GS) | New audience | L | High (launcher dialogs, registry, audio, CI is local only) | C (they did it) |
| 21 | Delta mods (VCDIFF against the player's files) | Mods without shipping game data | L | Medium | C |
| 22 | Lua hook layer for EE functions (MKSMHook-like mods) | Mod ecosystem | L | High (security, MIPS context, SMC) | C (theirs), I (ours) |
| 23 | Pro Logic II style 5.1 decode | Only if listening shows the game's matrix surround | L | High, unproven value | I |

Not applicable to our PS2 case: DSP crosstalk cancellation, I3DL2 environments, Xbox D3D surface lock/soft-filter fixes for
movies, `XGetAudioFlags`, DirectSound envelope/pitch quirks, caller-sensitive voice-vs-text language getter (PAL disc has
English voices only), the Scorpion preview player.

## 7. Notes on method and gaps

- Read in full or in large part: `UPSTREAM.md`, `AGENTS.md`, `CONTRIBUTING.md`, `docs/BUILDING.md`, `docs/MODS.md`,
  `tools/build_recomp.py`, `package_release.py`, `prepare_upstream_fixes.py`, `prepare_static_runtime.py`, relevant parts of
  `prepare_recomp_runtime.py`, `prepare_audio_runtime.py`, every small audio/platform module, `support_*`, `diagnostic_privacy.cpp`,
  `runtime_paths.cpp`, `path_preferences.cpp`, `legacy_folders.h`, `game_import.cpp`, `game_setup.cpp`, `game_files.cpp`, `updater.cpp`
  (to the install/relaunch code, the checking logic by its header and comments), `mods/` headers and `manager.cpp`/`catalog.cpp`/
  `activation.cpp` heads, `launcher.cpp` Files/Support pages and the page list.
- Skimmed: `audio_reverb.cpp`, `audio_effect_chain.cpp`, `audio_i3dl2*` (their DSP reproduction details), `launcher_art.cpp`,
  the Windows window and Linux Vulkan code, `restart*.cpp`.
- Not available: the XboxXBERecomp SDK source (so "SDK default behaviour" statements come from the patches' anchors) and
  OpenShao's Git history. Claims about our own code come from this repository's files and `AGENTS.md`; I did not run anything.
- The load-wait payoff for PS2 is the least certain item: it needs a measurement before any work.
