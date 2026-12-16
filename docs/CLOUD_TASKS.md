# Cloud tasks

Work queue for the cloud scheduled task "MKSM cloud developer" (started by hand by the owner). The cloud agent has
the repository but no game files, no Windows and no GPU: it cannot generate the game's code or run the game, only
build and run ps2x-toolkit's tests on Linux. Its work is merged into `vu1-native` on Windows after a build and a run of
the game. The rules in `AGENTS.md` apply; this file adds the cloud-specific ones.

## Rules for a cloud run

- **One session works through every open task**, one after another, in the order below: each task that is not done
  (`[ ]`) and not blocked (`[!]`), and first any task an earlier run left half done (`docs/cloud-notes.md` on the
  latest `cloud/*` branch). Finish one task completely (commit, push, notification) before starting the next.
- Each task on a branch of its own: start it from the latest `origin/vu1-native` (or the base branch the task names)
  as `cloud/<YYYY-MM-DD>-<short-topic>` (add `-2`, `-3` if the name exists). A task that needs an earlier task's work
  starts from that task's branch and says so. Never commit to or merge into `vu1-native`, `hd-textures`, `master`,
  `pal-restart`, `sound` or `archive/*`. Push only the new branches. Never force-push.
- **The toolkit** (since 2026-12-17): the submodule `ps2x-toolkit/` is the owner's own repository
  `joaodvalexandre/ps2x-toolkit` (private; GPLv3, started from PS2Recomp, see its `UPSTREAM.md`). There are no
  `patches/` any more: a toolkit change is a normal commit in `ps2x-toolkit`, with a regression test in `ps2xTest`,
  `ps2xIOP/tests` or the VU translator's tests, all tests passing. Push it there on a branch
  `cloud/<YYYY-MM-DD>-<short-topic>` (never `master` or `main`), and on the game-repo branch move the submodule to that
  commit (`git -C ps2x-toolkit checkout <commit>`, `git add ps2x-toolkit`); say in `docs/cloud-notes.md` which toolkit
  branch goes with which game-repo branch. The owner merges the toolkit branch on Windows after a build and a run.
  Keep the toolkit generic (any PS2 game): the game's addresses, names and behaviour belong in `src/` here. Keep its
  sources' CRLF line endings. If the toolkit cannot be attached to the session, do game-repo-only tasks and mark the
  toolkit ones `[!]` with that reason. Upstream PS2Recomp is not followed: a fix read there is ported by hand as a
  toolkit commit "ported from upstream <hash>" and listed in `UPSTREAM.md`. The old fork `joaodvalexandre/PS2Recomp`
  is an archive: never push to it.
- What cannot be verified without the game stays off by default behind an `MKSM_*` (or `PS2X_*`) toggle, documented.
- English only. Never add game files, generated code, captures, or GitHub Actions workflows (the owner removed CI
  on purpose: cost).
- At the end of each task: tick it here (`[x]`, or `[!]` with the reason when blocked, then go on with the next), add
  what was tried and measured to `docs/MKSM.md` (a short section dated that day, "cloud" in its title), update
  `docs/cloud-notes.md` (what is done, what is left, how to verify it on Windows: the command and the output to look
  for), commit, push the branch, and send a push notification starting with "MKSM:" naming the branch and the result.
  At the end of the session, one more notification listing every branch pushed and the tasks left.
- Budget: about 45 minutes a task. Stop a task at a working, tested state even if it is not finished (note what is
  left), and go on with the next. When the session nears its limits, finish the task in hand cleanly and stop.

## Building the tests on Linux

Established by task 1 (run on 2026-12-05, Ubuntu 24.04, g++ 13, 2 cores): **`scripts/linux-tests.sh [workdir]`** does
all of it. No `apt` is needed (the cloud has no package mirror); what it does and why:

1. The submodule `ps2x-toolkit` at the commit the repository records (`git submodule update --init ps2x-toolkit`; until
   2026-12-17 this step applied `patches/` on the PS2Recomp submodule).
2. raylib 5.5 is fetched by the runtime's CMake and wants X11 development headers (RandR, Xinerama). The script clones
   raylib itself, turns its "cannot disable both Wayland and X11" error into a message, and passes
   `-DFETCHCONTENT_SOURCE_DIR_RAYLIB`, `-DGLFW_BUILD_X11=OFF -DGLFW_BUILD_WAYLAND=OFF`: GLFW builds its null platform
   (the tests open no window). Also `-DOPENGL_INCLUDE_DIR=<empty dir>` and an empty `libGL.so` on the link line.
3. The runtime needs libavcodec, libavformat, libavutil, libswresample, libswscale through pkg-config. Without a system
   package the script builds FFmpeg n7.1 static and minimal (`--disable-programs --disable-autodetect --disable-x86asm`),
   about 4 minutes on 2 cores, once.
4. `-DCMAKE_CXX_FLAGS=-msse4.1` (and C): upstream uses `_mm_extract_epi64`, `_mm_max_epi32`, `_mm_blendv_ps`; MSVC
   needs no flag, GCC does.
5. Configure with `-DPS2X_GS_BACKEND=CPU -DPS2X_IOP_BUILD_TESTS=ON -DPS2X_BUILD_STUDIO=OFF -DPS2X_ENABLE_LTO=OFF`, build
   `ps2x_tests ps2_iop_emulator_tests ps2_iop_import_tests ps2_iop_spu2_tests`: configure 45 s, build about 2.5 minutes
   (254 objects, Release). Rebuilding after a patch change is incremental.
6. Run the three IOP suites from anywhere (under a second each) and `ps2x_tests` **from the `ps2x-toolkit` directory**
   (the test "VU0 macro mappings cover all S1/S2 enums" reads `instructions.h` by a relative path, and fails elsewhere).
   `ps2_iop_compatibility_tests` exists in `ps2xIOP/CMakeLists.txt` but is not built by the script (not in the
   Windows build either).

Result on Linux: the three IOP suites pass (emulator, import, 9/9 SPU2); `ps2x_tests` 503 of 504 pass. The one failure
is **Linux only**: "VU FTOI saturates and CLIP compares with the magnitude of w" (`ps2_float_semantics_tests.cpp`).
GCC constant-folds `_mm_cvttps_epi32` on the test's constant inputs and saturates to `0x7FFFFFFF` where the CPU gives
`0x80000000`, so the XOR in `ps2_vu_ftoi` yields the wrong value; with non-constant inputs (checked with a `volatile`
operand) the result is right. A test-only artifact; not fixed here (a test written with `volatile` inputs would do).

## Tasks

Each task: research first, write what was found in `docs/research/<YYYY-MM-DD>-<topic>.md` (what is certain from the
code or a test, what is inferred), then fix only when the fix is clear and a test can show it. A task that ends with
a finding and no fix is a good result.

1. [x] **Linux test build.** Make the recipe above work, write the exact commands in "Building the tests on Linux"
   (packages to install, configure and build lines, how long it takes), and note any test that fails on Linux but
   not on Windows (do not fix those in this task; list them).
2. [x] **Thread-safety review of the IOP thread (`patches/0062`, new on 2026-12-07).** The IOP now runs on a thread
   of its own (`PS2Runtime::iopThreadLoop` in `ps2xRuntime/src/lib/ps2_runtime.cpp`, after the patches are
   applied). Done 2026-12-07 (cloud): `docs/research/2026-12-07-iop-thread-audit.md`, one race fixed by `patches/0063`. Every EE call into the IOP takes `m_iopMutex`; the IOP's SIF commands are queued for the game thread
   (`queueIopSifCommand` / `drainIopSifCommands`). Audit, with the patched tree: every `IopHost` callback the IOP can
   make from its thread (`ps2xIOP/include/ps2x/iop/iop_host.h`, implemented in `ps2xRuntime/src/lib/ps2_iop_host.cpp`:
   guest memory, host files, memory cards, `allocateIopHandle`, `m_activeRdram`, logging) and every runtime path
   that reaches `m_iopSubsystem` without the lock; the SPU2 output ring's single-writer assumption
   (`ps2_spu2_output.h`); shutdown order (`~PS2Runtime`, `stopIopThread`); `resetIop` while the thread runs. List
   each race found with the two threads and the shared state. Fix the clear ones as a new patch with a test (a test
   that runs the threaded IOP beside EE calls, under a sanitizer if the Linux build allows `-fsanitize=thread`).
3. [x] **Jumps into the heap at area changes.** (done 2026-12-07, branch `cloud/2026-12-07-heap-jumps`: research note
   `docs/research/2026-12-07-heap-jumps.md`, diagnostic `PS2X_TRACE_GUEST_WRITES`, patch 0064; no fix, see the note.) Three times the game jumped to an address with no generated code
   while changing area, and hung: `0x4159AC -> 0xF5F080`, `0x3512B0 -> 0x7F7F00FF` (loading Tombs Map 1), and a list
   walker at `0x340E88`/`0x340ED0` calling a function pointer 0xC below its argument (to `0x15E9C14`). Intermittent,
   not repeated on demand (`docs/MKSM.md`, sections of 2026-12-07). Without the ELF you cannot disassemble the game,
   so research the runtime side: how PS2Recomp dispatches an indirect jump or call to an address without a function
   (`dispatchGuestBranch`, the `missing-target` path), whether a race could make the game read a stale function
   pointer (the VIF1 worker of `patches/0059` and the IOP thread of `0062` both write guest memory while the game
   thread runs: SIF DMA from the IOP, `isceSifSendCmd` packets in the guest heap via `guestMalloc`), and whether
   `guestMalloc` / `guestFree` (EE heap used by the runtime itself) can hand out memory the game also uses. Write
   the candidates ranked by likelihood, with what a Windows run should log to tell them apart (a diagnostic behind
   `MKSM_TRACE_*`, off by default, may be added).
4. [x] **A faster IOP interpreter** (cloud run 2026-12-07, `patches/0065`: benchmark added, one cheap fix, 86.5 -> 92.2 M instructions/s; see `docs/MKSM.md`). Less urgent since the IOP has its own thread, but it still bounds how much IOP
   time fits in each millisecond (`ps2xIOP/src/emulator/iop_emulator.cpp`: `runCycles`, `runCpu`, `step`;
   `core/iop_cpu.cpp`: `executeInstruction`; `core/iop_memory.cpp`: `read32`; `imports/iop_imports.cpp`: `decode`,
   called for every instruction; `core/iop_kernel.cpp`: `beginNextReady`). Write a micro-benchmark (a test-sized
   synthetic IRX that loops, run for a fixed number of cycles, instructions per second printed), then make the hot
   path cheaper without changing behaviour. One patch with the numbers before and after in its commit message;
   every existing test must pass.
5. [x] **What calls `_NLG_Return2`.** (done 2026-12-07: `docs/research/2026-12-07-nlg-return2.md`, `patches/0066`; needs a Windows measurement) On Windows the host profiler attributed 12 % of the game thread to
   `_NLG_Return2` (MSVC's helper for non-local gotos: C++ exception unwinding and `longjmp`), plus 2 % in
   `_intrinsic_setjmpex` (measured on 2026-12-05, before patches 0055-0062). Find in the runtime (`ps2xRuntime`:
   `PS2Runtime::dispatchGuestBranch`, the EE scheduler and its thread switches (`EeDispatcherTransfer`), the
   recompiler's generated code patterns in `ps2xRecomp`) where `setjmp`/`longjmp` or exceptions run on a hot path,
   and how often per frame. Document; if a fix is clear and testable, a patch behind a toggle.
6. [x] **Discord Rich Presence, first step** (cloud run 2026-12-07: `patches/0067`, `src/z_discord_presence.cpp`) (`docs/QOL.md`, section 6). A small host-side client for Discord's
   local IPC (Windows named pipe `\\.\pipe\discord-ipc-0` to `-9`; framing: little-endian opcode and length, then
   JSON; handshake opcode 0 with `{"v":1,"client_id":...}`, then `SET_ACTIVITY` frames), on a thread of its own,
   never blocking the game, silent when Discord is not running. First step only: "Playing MKSM", the time played. Off unless `MKSM_DISCORD_APP_ID=<id>` is set (the owner will create the Discord
   application and give the id). Put it in `src/` (a new file that sorts after `sub_*`, see `AGENTS.md`) or as a
   runtime patch, whichever fits the rules better; unit-test the framing and the JSON (no Discord needed). The
   area/room in the presence comes later (the room manager `0x5E32C0`, room table `0x4E1260`, see `MKSM_TRACE_ROOM`).
7. [x] **VU0 microprograms in `tools/vu1gen`.** Done on Windows (2026-12-06/07): `src/vu0_runtime.cpp`,
   `patches/0054`, images in `config/vu0_images.txt`.
8. [x] **Small cleanups.** (2026-12-07, cloud: the Linux-only FTOI test failure fixed by `patches/0068`; the other
   leftovers need the game, see `docs/MKSM.md`.)

Added on 2026-12-08 (the owner's order of work: in-game cutscenes, FMV movies, crackle-free sound, every map
smooth, and only then the quality-of-life features; do not start QoL work before these are done):

9. [x] **Review patch 0071 (runtime guest area).** (done 2026-12-08, cloud, branch `cloud/2026-12-08-guest-area-review`: all tests pass, one real conflict found and fixed, see `docs/cloud-notes.md`.) New on 2026-12-08, written on Windows but not built or run yet.
   It makes the runtime's guest pools (`g_runtimeGuestPoolBase`, RPC packets and servers, TLS, boot mode) and the
   invocation stacks movable (`PS2Runtime::setRuntimeGuestArea`), records the main stack in SetupThread and ends a
   "rest of RAM" heap there (`defaultGameHeapEnd`); `src/mksm_overrides.cpp` moves the area to 0x10000-0xA0000 so
   the game's heap reaches 0x1FF0000 as on the console (why: `docs/MKSM.md`, "2026-12-08 (evening)"). Build it on
   Linux and run every test first. Then look for anything else in the runtime that assumes the area at 0x1F00000 or
   the heap end at 0x1F00000 (guest pointer checks, the debug panel, the IOP host, GS/VIF code, tests), for state
   that a second `PS2Runtime` in the same process would inherit from the global pool base (the tests), and for the
   thread-safety of `m_runtimeGuestAreaMoved`. Fix what is clear, with a test; list the rest.
10. [x] **Sound crackle: how other native ports drive the sound.** (done 2026-12-08, cloud, branch `cloud/2026-12-08-sound-crackle`: research only, `docs/research/2026-12-08-sound-crackle.md`; no patch.) The owner hears crackle whenever the game drops
   below 60 fps, and in the menu music from the start, although the output reports no gap or starvation
   (`MKSM_TRACE_AUDIO`). The sound path: the IOP's SPU2 (patches 0040-0045) on the IOP thread (0062) feeding a 48 kHz
   ring (`ps2_spu2_output.h`) drained by raylib's audio stream. Research: (a) other native PS2 recompilation or
   reimplementation projects on GitHub (forks of PS2Recomp and others) and how they time and buffer the SPU2 or the
   game's sound; (b) PCSX2's approach (its SPU2 output, the TimeStretch/SoundTouch stage that absorbs speed changes);
   (c) what in this path can produce crackle without an underrun (resampling, the ring's fill level swinging, IOP
   catch-up bursts at the host clock, the menu's ADX music stream fed late by the EE). Write
   `docs/research/<date>-sound-crackle.md` with the candidates ranked and what a Windows run should log to tell them
   apart. If a fix is clear, an opt-in patch (for example `PS2X_AUDIO_STRETCH=1`, time-stretching in the output ring)
   with a test that feeds the ring at a varying rate and checks for discontinuities.
11. [x] **FMV movies (CRI Sofdec).** (research done 2026-12-08, `docs/research/2026-12-08-fmv.md`; no code) The movies are skipped (`MKSM_SKIP_MOVIES`, `src/mksm_overrides.cpp`); played,
   the player never gets a decodable picture and the game stalls at the boot movie. The game's player is CRI Sofdec
   (`c:/Projects/Ps2/Cri/movie.cpp` in the game), which decodes MPEG-2 through the IPU. Research the runtime's IPU and
   MPEG support (`ps2xRuntime`: the IPU registers and IPU DMA channels, `Kernel/Stubs/MPEG.cpp`, `sceCdStRead`) and
   what a Sofdec player needs from them (IPU commands BDEC/IDEC/CSC, FIFO and DMA behaviour, the movie's audio as ADX
   through the IOP). Write `docs/research/<date>-fmv.md`: what is implemented, what is missing, a plan. Fix only what
   a test can show (IPU command tests with synthetic bitstreams); the owner will check the movies on Windows.

Added on 2026-12-09. State: in-game cutscenes and the FMV movies play; the menu crackle is gone by ear (patch 0074,
gaussian interpolation); the owner asked for the first QoL features, done on Windows: the game's PS2 hardware text is
reworded for the PC and Square deletes a saved game on the Load Game screen (`src/mksm_overrides.cpp`, see the
2026-12-09 sections of `docs/MKSM.md`). Next on Windows: the room re-pass, then smoothness.

12. [x] **A save tool (cloud run 2026-12-09, `tools/save_tool.py`, 12 tests) (`tools/save_tool.py`).** The save file `BESLES-53524` (in `game/mc0/BESLES-53524/`, the
   owner's; none in the repository) is 198,876 bytes: a CRC-32 at offset 0 over bytes 4 to the end (reflected
   polynomial 0xEDB88320, initial value 0, NO final xor, i.e. `~zlib.crc32(data, 0xFFFFFFFF) & 0xFFFFFFFF`), 0x40
   bytes of header, the options (0x664 bytes), 0xC84 bytes, then 9 saved games of 0x5430 bytes from offset 0x1328.
   In a saved game, word +0x84 is 1 when used; an empty one is all zeros with 0xFFFFFFFF at +0xD8. Write a Python 3
   tool (standard library only) with `info` (CRC check, the used slots and what can be read of them: compare with the
   Load Game screen columns Player/Level/Progress/Time; the progress percent is the word at +0xDC... verify against
   the layout notes, say what is inferred), `verify`, `fix-crc`, `delete <n>` (same clearing as the game) and
   `backup`; it never writes without a backup next to the file. Tests in `tools/tests/` on synthetic files built by
   the test itself (never a real save in the repository). Document it in `AGENTS.md`'s layout table.
13. [x] **(cloud run 2026-12-09, `patches/0075`, branch `cloud/2026-12-09-resume-wrap`) Wrapping a recompiled function together with its resume entries, upstream.** `src/mksm_overrides.cpp` has
   `GuestHook` / `installGuestHook` / `hookedCall`: a recompiled function that is suspended at a call (a scheduler
   checkpoint returns from it with `ctx->pc` at the callee) is resumed later through the table entry of the
   instruction after the call, which still points at the original generated function, so a wrapper installed with
   `replaceFunction(address, ...)` alone is skipped after a resume and its "after" code runs too early (found by the
   2026-12-09 review). Study `PS2Runtime::replaceFunction`, `lookupFunction`, the function table and how resume
   entries are registered (`register_functions.cpp` in the generated runner, the recompiler in `ps2xRecomp`), and
   propose a runtime API (for example `replaceFunctionWithResumes(start, end, wrapper)` or a per-function "owner"
   lookup) as a small patch with a test in `ps2xTest` that suspends a wrapped function and checks that the resume
   goes through the wrapper. If the patch lands, note how the override module would switch to it (do not change
   `src/` in this task: it cannot be built without the game).
14. [x] **(research done 2026-12-09, cloud, `docs/research/2026-12-09-second-monitor-sound.md`; no fix, needs Windows runs) No sound with the window on the second monitor (research).** In four runs of 2026-12-09 night with
   `MKSM_VOLUME=10 MKSM_MONITOR=2` the mixed sound went silent after the Midway logo and the SPU2 hold counter read
   469 every 5 s instead of 938 (`MKSM_TRACE_AUDIO=1`, the `spu2:` line); the owner heard nothing even when the mix
   had music. On the primary monitor (no `MKSM_MONITOR`) every run since played with sound and 935-940 holds. Read
   how `MKSM_MONITOR` places the window (`startWindowPlacement` / `placeWindowLoop` in `src/mksm_overrides.cpp`),
   how `MKSM_VOLUME` sets raylib's master volume (`startVolume`), how the frame pacing and vsync relate to the
   monitor's refresh rate (raylib, the runtime's present path, `patches/0003`, `0047`), and how the SPU2 holds are
   paced (`servicePaced`, `kHoldCycles` in `ps2xIOP/src/emulator/core/iop_libsd.cpp`, the IOP thread of `0062`).
   Write `docs/research/2026-12-09-second-monitor-sound.md` with the candidates ranked (a 30 Hz or 120 Hz monitor
   halving or doubling something, a volume of 10 applied twice, the window placement thread racing raylib's audio
   init...) and what a Windows run should log to tell them apart. A fix only if a test can show it.

Added on 2026-12-09 (late). State: text packs (translations) work on Windows: `MKSM_LANGUAGE=<code>` reads
`Packs/lang/<code>.txt`, `MKSM_TEXT_EXPORT` writes the template; format and rules in `docs/TRANSLATING.md`, the code
in `src/mksm_overrides.cpp` (`loadTextPack`, `decodePackValue`, `encodePackValue`, `rebuildTextAsset`). The owner's
list of features for later is `docs/QOL.md` (a pt-PT translation, any release US/EU/JPN). No pack and no game text
is in the repository; never add any.

15. [x] **A text pack checker (`tools/text_pack.py`).** Python 3, standard library only. `check <pack> [--base
   <exported template>]`: parse a pack exactly as `loadTextPack` / `decodePackValue` do (sections `[system]`,
   `[text]`, `[port]`, header `language` / `base`, escapes `\n \t \s \\ \xHH`, UTF-8 to Latin-1 with the same
   typographic replacements); report lines without `=`, unknown sections, bad numbers, ids past the base's count,
   characters that become `?`, characters the game's font lacks (ã õ Ã Õ « » º ª, `docs/MKSM.md` "Text packs"), and,
   with `--base`, strings whose `%d` / `%s` sequence differs from the base's and strings much longer than the base's
   (a warning). `diff <old template> <new template>`: the ids whose text changed (for updating a translation).
   Tests in `tools/tests/` on small synthetic packs written by the test (never game text). Document it in
   `AGENTS.md`'s layout table and in `docs/TRANSLATING.md` ("Checking").
16. [x] **Text pack code review and tests.** Review the text pack code in `src/mksm_overrides.cpp` (the functions
   above, `editTextStrings`, `textLoaded`, `wrappedTextLoader`, `installGameText`, `pickLanguage`) for parsing bugs
   (UTF-8 truncated at the end of a line, `\x` at the end, a BOM, CRLF files, empty values, a `[port]` key that is
   not known), guest-memory bounds and the order of the export. If the parsing functions can move into a header
   (`src/text_pack.h`, no Windows or runtime dependencies; a header is not compiled on its own, so the unity
   batches do not shift) with a standalone test that builds on Linux (`tools/tests/`, plain C++17 and CMake or a
   one-line compiler call), do it, keeping the behavior byte for byte; otherwise write the findings to
   `docs/research/2026-12-10-text-pack-review.md`. Mark anything that needs a Windows run.
   (done 2026-12-09, cloud, branch `cloud/2026-12-09-text-pack-review`: `src/text_pack.h`, `tools/tests/text_pack_test.cpp`, `docs/research/2026-12-09-text-pack-review.md`.)
17. [x] **What is PAL-specific (done 2026-12-09, cloud, branch `cloud/2026-12-09-release-support`: `docs/research/2026-12-10-release-support.md`, research only) in the port (research for "any release").** The owner wants the US (`SLUS-21087`),
   PAL (`SLES-53524`) and, if it exists, Japanese releases to work (`docs/QOL.md` section 6). List everything tied to
   the PAL ELF: in `src/mksm_overrides.cpp` every address and expected word (group them by feature: movies, text,
   save deletion, sbrk, threads, aspect, NTSC mode, debug menu, room trace...), `src/vu0_runtime.cpp` /
   `vu1_runtime.cpp` and `config/vu1_images.txt` / `vu0_images.txt`, `config/recomp.toml`, the save name, the
   scripts. Propose a design: a per-release address table (a struct of addresses per release, picked at start by
   the ELF name or a hash), how `scripts/build.ps1` would pick the configuration, and what the US release needs that
   the notes already know (MKSMHook's US addresses, the PAL code 0x2D0 higher in places: `docs/MKSM.md`). From
   public sources, list every PS2 release of the game (regions, reprints such as Greatest Hits or Platinum, demo
   discs) with its serial and, where known, whether it is the same build as another; check whether a Japanese
   release exists; say how sure each entry is (`docs/QOL.md` section 6, "every PS2 version"). Write
   `docs/research/2026-12-10-release-support.md`. No code change in `src/` (it cannot be tested without the game).

Added on 2026-12-10. State: tasks 12 to 17 and the rename are merged and checked on Windows (`docs/MKSM.md`,
2026-12-10). The project is Wu Shi Recomp; the game is called MKSM everywhere (never its full title, no company
names).

18. [x] **(done 2026-12-12, cloud, branch `cloud/2026-12-12-title-out-of-patches`) The game's full title out of the patches.** Some `patches/*.patch` still spell the game's full title in
   comments and in test strings (`0015`, `0016`, `0017`, `0019`, `0020`, `0021`, `0023` (the window title test),
   `0024`, `0025`, `0027`, `0067` (the Discord text and its tests), `0071`, `0083`); a case-insensitive `git grep` of the
   title's words over `patches/` lists them. Replace it with "MKSM" (or "the game") in the added lines only, so that each patch still
   applies on the pinned tree and on the patches before it; for `0067` keep the runtime text the override module
   sets (`src/z_discord_presence.cpp` already says "Playing MKSM"). Regenerate each changed patch the way AGENTS.md
   says (apply the earlier ones, edit, `git diff`), keep CRLF where the sources have it, and run all the Linux tests.
   Leave the research log's history (`docs/MKSM.md`) and the disc image's file name as they are.


Added on 2026-12-10 (evening). State: the PC Settings row and page in the main menu's Options and the menu labels in
the font are on `vu1-native` (`docs/MKSM.md`, "2026-12-10 - PC settings inside the game's menus"). On Windows, next:
the PC Settings labels flicker (needs the game: not a cloud task), then the music crackle.

19. [x] **(done on Windows 2026-12-11: `tools/make_icon.py`, `assets/icon.ico`, `scripts/app-icon.cmake` (a CMake hook, no patch); the exe, the window and the taskbar checked) The game's icon (the owner's request).** The window, the taskbar and the executable should show the colour
   logo (`assets/logo-1024.png`, the shrine; not the black or white ones, see `assets/LOGO.md`). (a) A tool
   `tools/make_icon.py` that writes `assets/icon.ico` with 16, 24, 32, 48, 64, 128 and 256 px images from the PNG
   (Pillow if it can be imported; an ICO may hold PNG-compressed images, so a 256 px PNG entry plus BMP or PNG entries
   for the small sizes is fine), with a test in `tools/tests/`. If Pillow is missing in the cloud, write the tool and
   its test (skipped without Pillow) and leave `assets/icon.ico` for Windows. (b) A patch (next free number,
   `NNNN-app-icon.patch`): when `WIN32` and a CMake cache path `PS2X_APP_ICON` is set, generate a `.rc` with
   `GLFW_ICON ICON "<path>"` and add it to the runner's sources (GLFW's Windows window class loads the resource named
   `GLFW_ICON`, so one resource gives the executable, the window and the taskbar the icon); nothing changes when it
   is not set or not on Windows. Check the claim about `GLFW_ICON` in the GLFW sources raylib 5.5 fetches
   (`src/win32_window.c`) and write what you find. (c) `scripts/build.ps1` passes `-DPS2X_APP_ICON=<repo>\assets\icon.ico`
   when the file exists. Mark in `docs/cloud-notes.md` what must be checked on Windows (the icon in Explorer, on the
   window and in the taskbar).
20. [x] **(done 2026-12-12, cloud) The text pack checker knows the port's strings.** `tools/text_pack.py` has `PORT_KEYS = {"delete_title",
   "delete_label"}`, but `kPortStrings` in `src/mksm_overrides.cpp` now has many more (the label words `label_*`, the
   PC rows `pc_*`, `pc_save`, `pc_change`...), so a pack that translates them fails `check`. Make the checker read the
   keys from `kPortStrings` when the source is beside it (fall back to a list kept in the tool), add a test that the
   tool's list equals the source's, and update `docs/TRANSLATING.md` (the `[port]` keys, with the English text of
   each, and that the menu labels are now words a pack translates).
21. [x] **(done 2026-12-12, cloud, branch `cloud/2026-12-12-settings-tests`: `tools/tests/settings_ini_test.cpp`, `docs/research/2026-12-12-settings-review.md`) Tests for the settings file.** `src/z_settings.cpp` (`src/settings_file.h`) reads and writes
   `settings.ini`. If its parsing and writing can be built without Windows or the runtime, add a standalone test in
   `tools/tests/` (plain C++17, one compiler line, as `text_pack_test.cpp`): unknown keys and sections, comments and
   blank lines kept or dropped (say which, and do not change the behavior), CRLF, a BOM, values with spaces, the
   default of a missing key, `save()` through the temporary file. If it needs a small split (a header with the pure
   functions, not compiled on its own so the unity batches do not shift), do it byte for byte; otherwise write the
   findings to `docs/research/<date>-settings-review.md`.
22. [x] **(done 2026-12-12, cloud, branch `cloud/2026-12-12-frontend-menu-review`: `docs/research/2026-12-12-frontend-menu-review.md`, no source changed) Review of the front-end menu code (no game needed to read it).** In `src/mksm_overrides.cpp`, the section
   from `kShapeDraw` to `installFontLabels` (the shape-draw hook, the font labels, the PC Settings row and page).
   Look for: guest calls made while another guest call is in progress (`callGameFunctionF` from inside a hook), state
   left set when the Options screen is left by another path (a level start, a memory card dialog), the label string
   ring (`g_labelText`, 256 slots) reused while the font may still read an older string in the same frame, and how
   many font draws one frame queues (each label is nine draws). Write `docs/research/<date>-frontend-menu-review.md`
   (certain from the code / inferred) and fix only what is clearly wrong and cannot change what is drawn; mark the
   rest for a Windows run. This feeds the open flicker on Windows.

Added on 2026-12-12. State: v0.1.0 and v0.1.1 are released (the launcher `WuShiLauncher.exe` and its package
`WuShiRecomp-files.wspak`, `tools/make_release.py`); the update from v0.1.0 to v0.1.1 was checked by the owner. No new
release until a big update. The PS2Recomp submodule now comes from the fork `joaodvalexandre/PS2Recomp` (same pinned
commit; its branch `wushi` holds `patches/` as one commit each). Naming: the game is MKSM everywhere; the full title
only in the repository description, the README's first paragraph and the topics (search engines). On Windows, in
work: **HD textures** (`docs/QOL.md` section 1, plan in `docs/research/2026-12-11-hd-textures.md`), step 1 written as
`patches/0084-texture-pack-names.patch` on the branch `hd-textures` (not on `vu1-native`): `gs_texture_hash.h` (PCSX2's
texture names), the `PS2X_HD_PROBE` diagnostic and xxHash v0.8.3 through FetchContent; **it was never compiled**.
Tasks 18, 20, 21 and 22 above are still open.

23. [x] **(done 2026-12-12, cloud, branch `cloud/2026-12-12-patch-0084-linux`: `docs/research/2026-12-12-texture-names-review.md`; compiled unchanged, 547 tests pass, one test added; names vs the pack still need Windows) Build and test patch 0084 on Linux (base branch `hd-textures`).** Start from `origin/hd-textures`. Run
   `scripts/linux-tests.sh` (it applies every patch in order, 0084 included; the runtime's CMake now fetches xxHash
   from GitHub: if the cloud cannot reach it, clone it beside the others and pass `-DFETCHCONTENT_SOURCE_DIR_XXHASH`,
   as the script does for raylib), build, fix what does not compile (in the patch, the smallest change) and run every
   test; "texture names are made as PCSX2's replacement packs name them" must pass. Then review
   `gs_texture_hash.h` against PCSX2's own source (master, `pcsx2/GS/Renderers/HW/GSTextureCache.cpp`:
   `HashTextureLevel`, `HashCacheKey::Create`; `GSLocalMemory.h`: `GSOffset::BNHelper`; `GSClut.cpp`: `Write`,
   `Read32`, `WriteCLUT_T32_I8_CSM1`, `ReadCLUT_T32_I8`): the block order, the TBW of T8/T4 (`m_bwPg`), the
   smaller-than-a-block path, the T8 palette index swap and CSA, the name format. List every difference you find; fix
   the clear ones with a test. The proof (names that match the owner's pack) needs the game: leave it for Windows.
24. [x] **(done 2026-12-12, cloud, branch `cloud/2026-12-12-texture-names-2`, built on task 23's branch: `docs/research/2026-12-12-texture-names-more.md`, patch 0084 extended, tests pass on Linux; unproven on the game) The rest of PCSX2's texture names (base branch `hd-textures`, after 23).** In `gs_texture_hash.h`, each with
   a test built from PCSX2's code (never a game texture): (a) CT16 and CT16S palettes in CSM1 (`GSClut::Expand16` with
   TEXA, the CT16 CLUT layout) and CSM2 palettes (`WriteCLUT32_CSM2`, `WriteCLUT16_CSM2`: CBP with TEXCLUT's CBW,
   COU, COV); (b) CT16, CT16S and CT24 textures (the TEXA bits 15-31 of the name, the expanded path for formats with
   unused bits, `psm.fmsk`); (c) mipmap chains (PCSX2 appends the levels' hashes when mipmapping is used: when, and
   with which TEX1/MIPTBP); (d) region names `-rWxH` (`SourceRegion`, the CLAMP region modes). Say for each which
   PCSX2 setting changes the result (for example its mipmapping option), as the owner's pack was dumped with unknown
   settings.
25. [x] **(cloud run 2026-12-12, branch `cloud/2026-12-12-pack-index`: `gs_texture_pack_index.h`, `patches/0086`, `tools/hd_pack.py`) The pack index (base branch `hd-textures`, after 23; step 3 of the plan).** A header beside
   `gs_texture_hash.h` that reads a replacement pack: the file names of a folder, recursively, and of a `.zip` (read
   the zip's central directory with standard C++ only, no extraction), parsed with every name shape of PCSX2's
   `GSTextureReplacements::ParseReplacementName` (the research note, section 1.1: palette and no palette, regions in
   both encodings, `.png` and `.dds`, upper-case extensions; names that do not parse are counted, not fatal), into a
   map from the name's fields to the file (and, for a zip, its entry). Tests with synthetic folders and a synthetic
   zip written by the test (Python's `zipfile` layout, stored and deflated entries: only the names are read). Also
   `tools/hd_pack.py` (standard library only): `stats <folder or zip>` (count per PSM, size, palette or not, names that
   do not parse), with tests on synthetic names. Never add a pack or a texture to the repository.
26. [x] **(done 2026-12-12, cloud, branch `cloud/2026-12-12-patches-upstream`: `docs/research/2026-12-12-patches-upstream.md`, research only) The patches and upstream (research).** For each file of `patches/` (`0001` to the last), say whether it
   suits upstream PS2Recomp as it is, needs cleanup first (MKSM-only names, `MKSM_*` variables, game addresses, debug
   code), or is game-specific; group them (GS, VIF/VU, IOP and sound, threads and timing, host window and settings,
   tools) and propose the order in which to offer them, smallest and safest first. Then check how far upstream's
   `main` (`ran-j/PS2Recomp`) has moved past the pinned `e563698`: which patches still apply on `main` as they are, which
   conflict and where (do not resolve them). Write `docs/research/<date>-patches-upstream.md`. Code changes: none.
27. [x] **(done 2026-12-12, cloud, branch `cloud/2026-12-12-save-manager`: `docs/research/2026-12-12-save-manager.md`, `saves::copySlot`, `save_tool.py` `copy-slot`/`parts`/`diff`; the unlocks' place still unknown, a Windows probe is written) The launcher's save manager (design, `docs/QOL.md` section 7).** The owner wants a page in the launcher to
   manage the game's saves: the game keeps the saved games and also a second set of data (the options, the unlocks).
   From `tools/save_tool.py` and its notes (the save file `BESLES-53524`: header, options, the 0xC84-byte block, nine
   saved games), `launcher/src/` (the current saves page: backup and open folder) and `docs/MKSM.md`, write
   `docs/research/<date>-save-manager.md`: what the save holds and where (certain from the code / inferred), what the
   page would show (each saved game: character, level, progress, time; the options and unlocks), the actions (back up,
   restore, delete one saved game, reset the unlocks or the options separately, import from a PCSX2 card through
   `tools/mc_import.py`'s logic) and what each one must keep safe (the CRC, a backup before every write, never a file
   beside the save). If the parsing can live in a header without Windows (as `src/text_pack.h`), write it with a
   standalone test in `tools/tests/` that matches `save_tool.py` on synthetic files; no change to the launcher's
   window code (it needs Windows).
28. [x] **(cloud run 2026-12-12, branch `cloud/2026-12-12-enemy-sfx`, `patches/0085`, `docs/research/2026-12-12-enemy-sfx.md`; needs a Windows run) Enemy sound effects missing: the sound unit's side (research, then a diagnostic).** The owner reports that
   some enemy and boss sound effects never play (Sub-Zero's ice ball), while the player's sounds, the music and the
   menus do (`docs/MKSM.md`, "2026-12-12 - Open: enemy sound effects missing"). Compare the sound unit
   (`ps2xIOP/src/emulator/core/iop_spu2.*` after the patches, 0040 and 0074) and the libsd answers (`imports/iop_libsd.*`,
   0041) with PCSX2's SPU2 (`pcsx2/SPU2/`: voice volumes and sweeps, `V_Core`, the effects mix, noise, pitch
   modulation) and with what LIBSD.IRX does for each ordinal, and list every case where a voice the hardware would
   make audible stays silent here: volume registers in sweep mode (bit 15) or negative volumes, a voice sent only to
   the effect (wet) bus while reverb is not modelled, NON and PMON, KON and KOFF in the same tick, the order of KON
   against the voice's settings, the 48-voice limit, `sceSdProcBatch` and the other ordinals run as IOP code. For each,
   a unit test in `ps2_iop_spu2_tests` that shows the difference with a synthetic voice. Fix the clear ones as a patch
   (a missing feature behind no toggle if PCSX2 does the same; otherwise off by default). Add a diagnostic
   `MKSM_TRACE_SPU2_VOICES=1` (off by default, `[mksm-spu2]`): each KON with the core and voice, the start address,
   the raw volume registers, the pitch, ADSR1/2, the dry and wet mix bits, NON and PMON, and each voice that ends
   without having been heard (zero output for its whole life), so that a Windows run in the Sub-Zero fight shows which
   case it is. Write `docs/research/<date>-enemy-sfx.md` (certain from the code / inferred) and what to run on Windows.

Added on 2026-12-13. State: `vu1-native` and `hd-textures` are the same branch now (start from `origin/vu1-native`).
Done on Windows since the last batch: HD textures (patches 0087-0095), every action remappable by its game name
(`patches/0096`-`0098`, `launcher/src/control_actions.h`, the settings `controls.*`), separate menu controls (`0097`),
Esc reserved for the game's pause and Back (`0099`), the on-screen button prompts following the device last used
(`0100`, the setting `controls.prompts`), the launcher's save manager (copy a saved game, export and import a
`.mksmslot` file) and the language row. In work on Windows: widescreen after OpenShao's model
(`docs/research/2026-12-13-openshao-aspect-map.md`). No release until the owner asks. Patch numbers `0101` to `0109` are
reserved for the native renderer, written on Windows at the same time: a cloud patch takes `0110` or the next free
number after it.

29. [x] **A native renderer at the window's resolution: what drawing the GS on the GPU takes (research).** The owner
   decided (2026-12-13) to replace paraLLEl-GS with a native renderer, so the picture is drawn at the window's or the
   monitor's resolution (1x) and at twice it (2x), not at the PS2's 640x448 (`docs/NATIVE_PORT.md`, phase 3;
   `docs/research/2026-12-12-native-renderer-map.md`). Its first stage draws the game's GS primitives (the GIF data
   the translated VU1 programs and the EE already produce) with the host GPU at any scale. Research, reading PCSX2's
   hardware renderer (`pcsx2/GS/Renderers/HW/`: `GSRendererHW.cpp`, `GSTextureCache.cpp`, `GSHwHack.cpp`, the shaders
   in `bin/resources/shaders/`) and the GS manual's rules: (a) every GS feature and how PCSX2 maps it to a modern GPU
   API (texture formats and palettes, CLUT loads, TEX0/TEX1/CLAMP region modes, the texture functions, FST and STQ,
   alpha blending `(A-B)*C+D` and which cases need shader blending, alpha test with its fail modes, destination alpha,
   depth formats and Z writes, fog, dithering, COLCLAMP, FBA, PABE, SCISSOR, PRMODE, field rendering and XYOFFSET),
   ranked by how often a game of this kind uses them; (b) the upscaling problems and PCSX2's fixes (half-pixel
   offsets, sprite and texture rounding, "align sprite", "merge sprite", bilinear upscale, round sprite, texture
   offsets, the `UserHacks_*` and their meaning); (c) the texture cache: render targets read back as textures, the
   post effects that sample the frame (this game has a ScreenCopy module of blur and depth passes), depth as colour,
   channel shuffles, and what a minimal cache for one game needs; (d) an API choice for a Windows renderer that
   shares a window with raylib (OpenGL 3.3/4.x through the same context, or Vulkan), with the costs of each. Write
   `docs/research/<date>-gs-hardware-renderer.md`: a feature table (feature, PCSX2's file and function, GPU
   mapping, upscaling notes), the minimal set to draw a typical 3D frame and a 2D menu, and the order to build it.
   Research only: no code, nothing copied from PCSX2 (GPL-3, compatible, but write our own words; name the files).
   Done 2026-12-13 (cloud) from knowledge only: the cloud could not read PCSX2's code (fetch refused), so every PCSX2
   statement is marked medium or low in `docs/research/2026-12-13-gs-hardware-renderer.md`; check the file and function
   names on Windows before relying on them.
30. [x] **Ideas from OpenShao (research, inspiration only).** OpenShao (`https://github.com/OAleex/OpenShao`,
   GPL-2.0-or-later) is a static recompilation of the Xbox release of the same game. The owner wants our code
   compared with theirs to improve ours, **taking ideas only: no code, text or art copied** (write everything in your
   own words and our own structure; name the file and function you looked at). For each area, what they do, what we
   do (file and function in this repository), and what we could adopt, ranked by gain: input and button prompts
   (`src/mksm_overrides.cpp` `installButtonPrompts`, `patches/0096`-`0100`), settings and their menus (`src/z_settings*.cpp`,
   `src/settings_ini.h`), saves, text and fonts, frame pacing and timing, sound, the HUD and menus, crash safety and
   logging, the launcher or front-end if they have one, and how their renderer sets its resolution (the Xbox's
   Direct3D 8 calls translated to a modern API: what a native renderer for this port can learn from it). Widescreen
   is already mapped (`docs/research/2026-12-13-openshao-aspect-map.md`): skip it. Write `docs/research/<date>-openshao-ideas.md`. No
   code change.
   Blocked 2026-12-13 (cloud): fetching github.com/OAleex/OpenShao was refused ("URL not in provenance set"), so
   nothing of theirs was read. `docs/research/2026-12-13-openshao-ideas.md` holds our side and the list of what to
   read; the task needs a run that can reach the repository (or the owner pasting the files).
   Done locally 2026-12-14: the owner put the source in `..\OpenShao-main`; read by the local session, results in
   `docs/research/2026-12-14-openshao-*.md`.
31. [!] (superseded 2026-12-14: branch `cloud/2026-12-13-prompt-icons` drew its own icons, the owner chose Julio
   Cacko's Input Prompts pack; the local session builds the texture overlay of `docs/research/2026-12-13-prompt-icons.md`;
   the branch is not merged) **Prompt icons placed into the font page (a tool).** The prompts the game draws in its text (`=` Cross, `~`
   Triangle, `*` Square, `|` Circle, `@` L1, `$` R1, `#` L2, `^` R2, the back-quote the right stick, `]` the left stick,
   `{` `}` `<` `>` the d-pad) are glyphs of the game's font page. The owner chose (2026-12-13) the icons of Julio
   Cacko's "Input Prompts" pack (CC0 1.0, `https://juliocacko.itch.io/free-input-prompts`): PlayStation and Xbox in
   the default style with the coloured buttons, the keyboard in the default style; Classic mode keeps the original PS2
   glyphs. The pack itself is placed on Windows (not in the cloud). Write `tools/prompt_icons.py` (Pillow; skip its
   tests when Pillow is missing): `compose --page <font page PNG> --cells <cells.json> --icons <folder> --map
   <map.json> --out <PNG>` draws, into a copy of the font page, each mapped icon (`{"=": "ps_cross.png", ...}`)
   fitted into its glyph's cell (`{"glyph": "=", "x": .., "y": .., "w": .., "h": ..}` in the page's pixels, the
   page possibly larger than the game's 256x256: scale the cells by the ratio), keeping the aspect, centred, the
   cell cleared to transparency first; `sheet` writes a preview of every mapped icon with its glyph for the owner to
   judge. Tests in `tools/tests/`: synthetic icons and a synthetic page written by the test; every icon inside its
   cell, nothing outside the cells changed, deterministic output. Never add the pack, a font page or any game art to
   the repository. Document it in `AGENTS.md`'s layout table.
32. [x] **Review of the pad bindings (`patches/0096`-`0100`).** In the patched tree, `ps2xRuntime/include/runtime/ps2_pad_bindings.h`,
   `ps2xRuntime/src/lib/ps2_pad.cpp` and `ps2xTest/src/pad_input_tests.cpp`: the binding parser (key and gamepad
   button names, Esc refused), the menu bindings used while `markMenu` was called in the last 250 ms, the stick keys
   (opposite keys cancel, play only), Esc latched to the context where its press began, and `lastInputDevice` /
   `lastGamepadName` (keyboard when a bound key, a stick key or Esc is used; gamepad when a bound button is used or a
   stick passes half its range). Look for: a key bound to two actions, a menu that opens while a key is held, a stick
   at rest that drifts past half, a gamepad that disconnects, the 250 ms window at a frame-rate drop, thread safety
   of what the game thread and the window thread both touch. Add tests for every case that can run without a window
   (the logic split from raylib if needed, behaviour byte for byte); fix what is clearly wrong as patch `0110` with a
   test; write `docs/research/<date>-pad-bindings-review.md`.
33. [x] (cloud 2026-12-13, branch `cloud/2026-12-13-mksmslot`) **`.mksmslot` files in `tools/save_tool.py`.** The launcher exports one saved game as a `.mksmslot` file
   (`launcher/src/saves.cpp`, `exportSlot` / `readSlotFile` / `importSlot`): 16 bytes of header (`MKSMSLOT`, the
   version 1 as a little-endian word, the CRC of the record: reflected polynomial 0xEDB88320, initial value 0, no
   final xor, as the save file's), then the 0x5430-byte record, whose word +0x84 is 1. Add `export-slot <save> <n>
   <file>` and `import-slot <save> <file> <n>` (a backup before the write, as every write of the tool; the save's CRC
   fixed after), refusing what the launcher refuses (wrong size or magic or version, a bad CRC, an empty record), and
   a test that a file written by the tool matches the launcher's layout byte for byte (a synthetic record; build
   `launcher/src/saves.cpp` in a standalone C++ test if it compiles without Windows, otherwise compare with the
   layout above). Document the commands in `AGENTS.md`'s table.

### State on 2026-12-13 (Windows), for the tasks below

Done on Windows since task 33, all on `vu1-native`: the native renderer (`patches/0102`, `PS2X_GS_BACKEND=native`,
OpenGL on the window thread): 1x is the resolution set in the launcher or the game (`display.screen_resolution`),
2x twice it scaled down; a progressive picture (each field at full height, the game's half-line shift between the
fields taken out; a picture's field is the one after the field it was begun in); dual-source blending so FBA changes
only the alpha written (the light beams and far clouds); the destination alpha test (the health orb); HD pictures of
a PCSX2 pack (written, being tested). The frame rate limit has an Uncapped choice (the window only; the game stays at
60). ermaccer's MKSMHook was rebuilt natively in `src/mksm_overrides.cpp` (`namespace hookmod`, `MKSM_HOOK`, the
launcher's row hidden behind a code; his ELF is not used, he is credited as the inspiration). Research of that day:
`docs/research/2026-12-13-generic-to-ps2recomp.md` (what in `src/` and `launcher/` is generic and should move into
PS2Recomp, ranked: the owner wants all generic work in PS2Recomp, kept on the fork's `wushi` branch for a future
recomp of another game) and `docs/research/2026-12-13-mksmhook-integration.md`. Patch numbers: `0113` and up are free.

34. [x] **(done 2026-12-14, cloud, branch `cloud/2026-12-14-hook-api`, `patches/0115`; the override module moved, needs a Windows build and run) A function hook API in PS2Recomp (the audit's item 1).** `src/mksm_overrides.cpp` repeats one idiom about
   25 times: `GuestHook` + `installGuestHook` (check the first instruction word, then
   `replaceFunctionWithResumes`, `patches/0075`) + `hookedCall<Before, After, &hook>` (a `before` at the entry and an
   `after` when the call that entered at the start returns). Make it a runtime API (e.g. `PS2Runtime::hookFunction(
   {address, end, firstWord, name, before, after})`, a log line when the first word differs: a wrong disc region or
   release), as a patch with tests in `ps2xTest` (a synthetic recompiled function with resume entries: before/after
   run once per outer call, a re-entry through a resume entry does not run them again, a wrong first word refuses).
   Then move the override module onto it without changing behaviour (each hook keeps its address, end and first
   word); it cannot be run in the cloud, so keep the change mechanical and list every hook moved in
   `docs/cloud-notes.md` for the Windows check.
35. [x] **(done 2026-12-14, cloud, branch `cloud/2026-12-14-pad-script`, built on task 34's branch, `patches/0116`; needs a Windows build and run) The pad script and `MKSM_HOST_PAD` into PS2Recomp (audit item 4).** `MKSM_PAD_SCRIPT` (seconds and button
   names, `@2` for the second port, `:<hold>`) and `MKSM_HOST_PAD=0` are generic test tools. Move them into the
   runtime as `PS2X_PAD_SCRIPT` / `PS2X_HOST_PAD` (a patch, with the parser split from raylib and tested), keeping
   the `MKSM_*` names as aliases set by `src/z_settings.cpp` so every script in `docs/MKSM.md` still works.
36. [x] **(done 2026-12-14, cloud, branch `cloud/2026-12-14-patch-names`, on task 35's branch; needs a Windows build) `MKSM_*` names inside the patches (audit finding).** Patches `0026`, `0041`, `0044` and `0085` (check all of
   `patches/` with `grep -l MKSM_`) put `MKSM_*` variables and `[mksm-...]` tags into PS2Recomp itself. Rename them
   `PS2X_*` / `[ps2x-...]` in the patches (regenerate each on the tree of the earlier ones), and have
   `src/z_settings.cpp` copy each old `MKSM_*` value to its new name when only the old one is set. Update `AGENTS.md`
   and `docs/MKSM.md` where they name them. Tests must still pass; list the renames in `docs/cloud-notes.md`.
37. [x] **(done 2026-12-14, cloud, branch `cloud/2026-12-14-settings-runtime`, on task 36's branch, `patches/0117`; needs a Windows build of the game and the launcher) The settings system as a runtime piece (audit item 5).** `src/settings_ini.h` (the table and format),
   `src/settings_file.h` and the generic part of `src/z_settings.cpp` (file next to the game folder, environment
   precedence, `MKSM_SETTINGS`) become a PS2Recomp header and source where the game registers its own table; the
   MKSM table stays in `src/`. Keep `launcher/` and `tools/tests/settings_ini_test.cpp` building (the launcher shares
   the table). A patch with tests; the behaviour byte for byte the same (the file's text as written today).
38. [x] **(done 2026-12-14, cloud, branch `cloud/2026-12-14-native-review`, on task 37's branch, `patches/0118`, `docs/research/2026-12-14-native-renderer-review.md`; needs a Windows build) Review of the native renderer (`patches/0102`), no GPU needed.** Read `gs_native_backend.cpp`,
   `gs_native_rules.h` and the `ps2_runtime.cpp` part of the patch. Look for: thread safety between `Submit` (the
   game's producer thread) and `Present` (the window thread), including the new HD loader thread and the shared
   `HdImage`s; GL state given back to raylib after `Present`; the per-target field parity (`renderParity`, the first
   draw after a picture was shown); the DATE copy and the self-read copy sharing one scratch texture; texture cache
   eviction while a texture id is still referenced by recorded draws; integer overflow in page and size maths. Move
   what is pure (the parity rule, the DATE threshold, the dual-source factor choice, the HD pack key of a texture)
   into `gs_native_rules.h` with tests in `ps2_gs_tests.cpp`. Fix what is clearly wrong in the patch (regenerate it;
   the Windows side checks the picture); write `docs/research/<date>-native-renderer-review.md`.
39. [x] **(done 2026-12-14, cloud, branch `cloud/2026-12-14-hookmod-review`, from `vu1-native`: `docs/research/2026-12-14-hookmod-review.md`; one fix in `launcher/src/code_entry.h`, tools/tests/code_entry_test.cpp; needs a Windows launcher build) Review of the rebuilt MKSMHook code (`src/mksm_overrides.cpp`, `namespace hookmod`) and the launcher's code
   entry (`launcher/src/code_entry.h`).** No game: review the logic only: the menu's state machine (page, row, back,
   the L3 toggle, what happens when the game's frame function runs twice in a frame or not at all), the pad reads
   from the game's pad object, the free camera's state when it is switched off mid-flight, the spawner's ranges, the
   guest string slots, and every place an address is trusted without a check. Do not change addresses (they were
   mapped on the PAL ELF, `docs/research/2026-12-13-mksmhook-integration.md`). Extend `launcher/tests` for the code
   entry if a case is missing. Findings in `docs/research/<date>-hookmod-review.md`.
40. [x] **(done 2026-12-14, cloud, branch `cloud/2026-12-14-vu-translator`, from `vu1-native`: `docs/research/2026-12-14-vu-translator-upstream.md`; first step: the generator and `vu1n_tests` build and pass on Linux, `scripts/linux-tests.sh` runs them) The VU1/VU0 translator into the fork's tree (audit item 2), design and first step.** `tools/vu1gen`,
   `src/vu1_runtime.cpp` and `src/vu0_runtime.cpp` are generic but for the program lists
   (`config/vu1_images.txt`, `config/vu0_images.txt`). Write how they become a PS2Recomp component (where the
   generator runs in the build, how a game names its images, how a second game finds its images: write that
   discovery step down), then do the first step that is testable on Linux (e.g. the generator and `vu1n_tests` built
   from PS2Recomp's CMake behind an option). `docs/research/<date>-vu-translator-upstream.md`.
41. [x] **(done 2026-12-14, cloud, branch `cloud/2026-12-14-launcher-template`, from `vu1-native`: `docs/research/2026-12-14-launcher-template.md`, `launcher/src/game_profile.h`, stage 1 of the profile; launcher_tests run on Linux, 391 checks) The launcher as a template (audit item 9), design.** List every place the launcher names MKSM (`kGameElf`,
   `kSaveName`, `.mksmslot`, the sound page, the update repository and package names, ...) and design a
   `GameProfile` that holds them, so another game's launcher is the same code with its own profile. If the launcher's
   tests build on Linux, make the profile change for the names that need no game (keep every test passing);
   otherwise design only. `docs/research/<date>-launcher-template.md`.
42. [x] **The native port's install step (research, `docs/NATIVE_PORT.md`).** The plan: the player's disc is read at
   install and the game's code is recompiled there, so a release ships no generated code. Find what that needs on a
   player's Windows PC: which compiler can be shipped or downloaded legally (LLVM clang-cl and lld, the Windows SDK
   libraries' licence, MSVC's runtime), the size of the download, how long compiling the generated code takes (count
   the generated functions' size from `config/recomp.toml`'s output in a Linux run of the recompiler on any ELF the
   cloud may use, or estimate from the numbers in `docs/MKSM.md`), what can be precompiled (the runtime, the
   launcher) so only the game's functions are compiled, and how the launcher would show progress and recover from a
   failure. Research only: `docs/research/<date>-install-time-recompile.md`.

### State on 2026-12-15 (Windows), for the tasks below

Tasks 34 to 41 were merged on Windows (`patches/0115` to `0118`), built and run. Since then, on `vu1-native`: the
native renderer's CLAMP region modes and anisotropic filtering (`patches/0121`, `0122`), function keys only with
`PS2X_DEBUG_KEYS` (`0120`), the wide HUD in Ko-op and Versus, the tutorial band, the front end's backdrops covering a
wide picture, the menu labels no longer piling during a screen change. Measured on 2026-12-15 (`docs/MKSM.md`): every
room of the Wu Shi area holds 60 frames a second, but each room change freezes the picture 4 to 6 s (the first level
8 s), the same without the HD pack; `MKSM_PROFILE=host` shows the game thread waiting 50-65 % of the load
(`EeScheduler::waitForEvent`), the game's code a few per cent, the disc reads answered at once. Patch numbers: `0123`
and up are free.

43. [x] **Why a room load waits (research, the runtime side).** Find every way the EE game thread can sleep in the
   runtime while the game loads: `EeScheduler::waitForEvent` and what wakes it, the thread syscalls (`WaitSema`,
   `SleepThread`, `DelayThread`, `iWakeupThread`), the vertical-blank interrupts and handlers, SIF RPC calls and their
   completion (the IOP on its own thread, `patches/0062`, "on the host clock when the game thread falls behind"), the
   CD reads (`sceCdRead`, `sceCdSync`, the callbacks), DMA completion waits. For each: what wakes it, any fixed delay or
   polling interval, whether a wake-up can be late by a vertical blank or more (an EE thread that waits for the IOP
   while the IOP waits for the EE's next tick would show as a load that runs at the frame rate). Then add an
   off-by-default diagnostic, `PS2X_TRACE_WAITS=1` (a patch with a test), that sums per second the time the game
   thread spends in each wait kind with the guest thread id and the syscall or event, as `[ps2x-waits]` lines, so a
   Windows run over a room load names the wait. `docs/research/<date>-load-waits.md` (what is certain from the code,
   what is inferred), with the Windows command to run (`MKSM_DEBUG_MENU=1`, Map Select, see `docs/MKSM.md` 2026-12-15).
44. [x] **The bring-up diagnostics into PS2Recomp (the audit's row 4, `docs/research/2026-12-13-generic-to-ps2recomp.md`).**
   The call trace (`installCallTrace`, `tracedCallEntry`, `parseWatches`, `printWatches`, `printGuestBacktrace`,
   `printThreads`, `printGsDisplay`) and the guest profiler (`startProfiler`, `MKSM_PROFILE`, `MKSM_PROFILE_THREAD`) in
   `src/mksm_overrides.cpp` are generic. Move them into the runtime as `PS2X_*` (a patch with tests of the pure parts:
   the watch list parser, the profile's sample buckets), keep the `MKSM_*` names as aliases copied by
   `src/z_settings.cpp`, keep the override module's behaviour; list what moved in `docs/cloud-notes.md` for the
   Windows check. Starts from `vu1-native`.
45. [x] **The VU translator into the fork's tree, steps 1 to 3** (`docs/research/2026-12-14-vu-translator-upstream.md`,
   "Order of work"). As patches (never a push to the fork): the component under `ps2xVuTranslator/` with
   `ps2x_add_vu_translation`, `ps2_vu_translated.cpp` with `ps2xInstallVuTranslation` and the `PS2X_*` names (a test
   with a fake program table and micro memory), the `MKSM_VU1*`/`MKSM_VU0*` aliases in `src/z_settings.cpp`, and
   `src/vu1_runtime.cpp` / `src/vu0_runtime.cpp` replaced by the one call. `vu1n_tests` and every test pass on Linux;
   the game's build and speed are checked on Windows (write the command and what to compare in `docs/cloud-notes.md`:
   `MKSM_VU1_STATS=1`, `MKSM_VU0_STATS=1`, the frame rate of a room). Starts from `vu1-native`.
46. [x] **The launcher's save format as an interface (stage 3 of `docs/research/2026-12-14-launcher-template.md`).**
   `struct SaveFormat` (size, slot offset and size and count, the CRC, slot parsing, the sound settings' offsets, room
   names) taken by `saves.cpp` in place of its constants, in `GameProfile`; a game without one hides the Saves and
   Sound pages. `tools/save_tool.py` and the launcher read the same numbers from one description (a small JSON or
   header both use, with a test that they agree). `launcher_tests` and `python -m unittest discover -s tools/tests`
   pass on Linux; nothing a player sees changes. Starts from `vu1-native`.
47. [x] **(done 2026-12-15, cloud, branch `cloud/2026-12-15-dump-tools`, patch 0126) The recompiler and dump tools into the fork's tree (audit rows 14 and 15).** `tools/missing_targets.py`,
   `tools/return_targets.py`, `tools/ee_disasm.py`, `tools/gs_dump.py`, `tools/vif1_dump.py` as a patch adding them
   under PS2Recomp's `tools/` with the game's names (`SLES_535.24`, the `MKSM_*` file names) as arguments or defaults
   from the recompiler's TOML, their tests (synthetic inputs only: a few instructions, a small GIF and VIF packet built
   in the test), and the copies here replaced by thin wrappers that call them with this game's names. Starts from
   `vu1-native`.

### State on 2026-12-16 (Windows), for the tasks below

Tasks 43 to 47 were merged on Windows (`patches/0123` to `0126`), built and run; since then `patches/0127` (faster
loads, `PS2X_LOAD_TURBO`) and `0128` (`PS2X_MC_DELAY`, slows every memory card command), and the save's backdrop in
`src/mksm_overrides.cpp`. The fork's branch `wushi` is the pinned upstream commit plus one commit per patch through
`0128` (made on Windows). Patch numbers: `0129` and up are free.

48. [x] (done 2026-12-16 by cloud runs and superseded by the switch to `ps2x-toolkit`, merged 2026-12-17; the
   `PS2X_DEINTERLACE` alias carried over to `src/`) **PS2Recomp as a generic PS2 toolkit (the owner's choice, 2026-12-16).** The fork (`joaodvalexandre/PS2Recomp`,
   branch `wushi`, made from `patches/`) is to serve any PS2 game, the next recomp included, not only this one. The
   runtime is already nearly generic (no `MKSM_*` variable is read inside PS2Recomp); what is left is naming:
   about 627 lines in 71 files of the patched tree mention MKSM, nearly all the change marker `// MKSM:` (which
   stays, the owner's choice of 2026-12-16), plus comments that name this game, its launcher ("WuShi") or `SLES_535.24` (`include/runtime/cd_disc_map.h`,
   `ps2xVuTranslator/src/main.cpp`, the libgraph and CLUT comments), and one `MKSM_DEINTERLACE` in
   `include/runtime/gs/gs_types.h` and its test in `ps2xTest/src/ps2_gs_tests.cpp`. Steps:
   1. An audit first, `docs/research/<date>-generic-toolkit.md`: every game-specific thing still in the patched tree
      (names, comments, defaults, hard-coded addresses or file names, game ids), each with the patch it comes from
      and what it becomes. Code that is really this game's (if any) moves to `src/` here instead.
   2. The change marker stays `// MKSM:` (do not rename it). Comments that name this game, its launcher or its disc
      get neutral wording ("a game", "the launcher"): rewrite them inside the patch files themselves (added and
      context lines alike), so the series still applies in order from the pinned commit; no trailing patch that
      rewrites them. Research notes in `docs/` keep their names. `MKSM_DEINTERLACE` in the runtime and its test
      becomes `PS2X_DEINTERLACE`; `src/z_settings.cpp` copies `MKSM_DEINTERLACE` to it when only the old name is set
      (as for the other aliases).
   3. Renderer: keep paraLLEl-GS the default GS backend (the native renderer is still in development, the owner's rule:
      keep the toolkit's own until it is done); the native renderer stays an option (`PS2X_GS_BACKEND=native`). Do
      not remove the Android and PS Vita ports (they stay, so upstream merges stay easy).
   4. `scripts/linux-tests.sh` applies every patch from the pinned commit and every test passes. Push the fork branch
      `cloud/<date>-generic-toolkit`: from `origin/wushi`, one commit that brings its tree to the rewritten series
      (check with a diff of the two trees), named for task 48. In `docs/cloud-notes.md`: how to check on Windows
      (`scripts\build.cmd -Reset -Tests`, then a run to the first level) and the fork branch to fast-forward `wushi`
      to (no force push).
   Starts from `vu1-native`.

### State on 2026-12-17 (Windows)

The game builds on `ps2x-toolkit` (submodule, `master` at `809e2e9`); `patches/` is gone. Validated on Windows before
the merge: `scripts\build.cmd -Reset -Tests` (every suite passed), a load, a statue save, HD textures, sound with no
gaps, the movies, the tool wrappers. New tasks below follow the toolkit rule above.
