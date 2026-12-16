# Cloud notes - 2026-12-16, the toolkit's staging branch

`ps2x-toolkit` (private) could not be attached to the cloud session, so its first commit is staged in the PS2Recomp fork:
branch **`cloud/2026-12-16-toolkit-main`** of `joaodvalexandre/PS2Recomp`, one root commit (`7cd4e0e`, no history), the
tree of `cloud/2026-12-16-standalone` plus `UPSTREAM.md` (GPLv3 kept, no `patches/`). It is the staging point: cloud runs
can push further commits to it normally (`cloud/*` is the only name they may push), and the owner moves it to
`ps2x-toolkit`'s `main` when the repository is attached or from his machine:

    git fetch https://github.com/joaodvalexandre/PS2Recomp cloud/2026-12-16-toolkit-main
    git push https://github.com/joaodvalexandre/ps2x-toolkit FETCH_HEAD:refs/heads/main

(The same commit is also in `ps2x-toolkit-main.bundle`, sent to the owner.) Until the switch, new toolkit work goes on
branches `cloud/<date>-<topic>` started from `cloud/2026-12-16-toolkit-main`, as commits of the toolkit itself (no
patches); the game repository still builds from the submodule plus `patches/`, unchanged. Once `ps2x-toolkit` is
attached to a session, the branch is pushed there and this staging branch stops being used.

# Cloud notes - 2026-12-16, severing PS2Recomp (owner's request, after task 48)

Fork branch `cloud/2026-12-16-standalone` (joaodvalexandre/PS2Recomp): task 48's commit, 13 upstream commits cherry-picked
(`-x`), the Android/PS Vita/Studio parts removed at the top level, `UPSTREAM.md`. It has no `patches/`: the series is in its
tree. Linux: `ps2x_tests` 604/604, the three IOP suites and `vu1n_glue_tests` pass (built from the checkout directly).
Plan, the 25 upstream commits one by one and the cleanup backlog: `docs/research/2026-12-16-sever-from-upstream.md`.

Nothing in the game repository changed for this (it still builds from the submodule plus `patches/`). The upstream
commits that overlap our work (`ccc1655`, the thread and DMA ones) were not taken: they need hand ports.

## Owner decisions needed
1. The new repository's name, and creating it (this session cannot create one). Then push this branch as its first commit.
2. When the game repository switches its submodule to it (needs `scripts\build.cmd -Reset -Tests` on Windows).
3. Whether to drop the `// MKSM:` marker after the cut.

## Board
No board change.

# Cloud notes - 2026-12-16, task 48 (PS2Recomp as a generic toolkit)

Branch `cloud/2026-12-16-generic-toolkit`, from `origin/vu1-native`. Fork branch `cloud/2026-12-16-generic-toolkit`
(joaodvalexandre/PS2Recomp), one commit on `origin/wushi`; its tree equals the pinned commit with every patch of this
branch applied (checked with a tree diff: empty). Fast-forward `wushi` to it on Windows (no force push).

## Done
- `docs/research/2026-12-16-generic-toolkit.md`: the audit.
- 22 patch files reworded in place (comments, test strings, examples, two generated identifiers in a cmake text patch);
  no trailing patch; the `// MKSM:` marker kept; Android and PS Vita ports and the paraLLEl-GS default untouched.
- `PS2X_DEINTERLACE` replaces `MKSM_DEINTERLACE` in the runtime comment and the test; `src/mksm_overrides.cpp` reads
  `PS2X_DEINTERLACE`, `src/z_settings.cpp` aliases the old name.
- Linux: all patches apply from `e563698`; `ps2x_tests` 597/597, IOP suites, `vu1n_tests`, `vu1n_glue_tests` pass.

## Verify on Windows
1. `scripts\build.cmd -Reset -Tests` (every patch re-applied from the pinned tree; tests pass).
2. Run to the first level. Then `set MKSM_DEINTERLACE=0`: the log shows `[mksm] field blending off (PS2X_DEINTERLACE=0, MKSM_DEINTERLACE=0)`.
3. After the merge: `git -C PS2Recomp fetch origin cloud/2026-12-16-generic-toolkit` and fast-forward `wushi`.
Risk: the game module change is untested (only Windows builds it); the rest is comments and test strings.

## Left
Nothing for task 48. Test data ELF addresses in `ps2xVuTranslator/tests/images_tests.cpp` stay (plain numbers).

## Board
No board change (nothing measured on the game). Artifact tools were not used.

# Cloud notes - 2026-12-15, task 47 (recompiler and dump tools into the fork's tree)

Branch `cloud/2026-12-15-dump-tools`, stacked on `cloud/2026-12-15-save-format` (docs only overlap).

## Done
- `patches/0126-dump-tools.patch`: `PS2Recomp/tools/` generic tools, README, tests. Repo `tools/*.py` (five) are wrappers
  with MKSM defaults; `tools/tests/test_tool_wrappers.py`.

## Verify on Windows
After a build: `python tools\missing_targets.py` and `python tools\return_targets.py` print the same lists as before the
change; `python tools\ee_disasm.py <addr>` disassembles as before; `python tools\gs_dump.py <dump>` and
`tools\vif1_dump.py <dump>` decode an existing recording the same way. `scripts\build.cmd -Tests` still passes.

## Board
The artifact tools (db_list, db_get, db_write) are not in this session, so the board was not edited. Lines for the owner
or the local session to apply (verified on Linux only; no percentage changes, no measurement was made):
- Next steps: mark as done (code moved into the fork's tree, Linux tests pass): the load-wait trace and `PS2X_IOP_WAKE`
  (task 43, patch 0123, trace only; the speed effect is not measured), the bring-up diagnostics out of
  `mksm_overrides.cpp` (task 44, patch 0124), the VU translator as a runtime component (task 45, patch 0125), the save
  format as an interface (task 46), the generic recompiler and dump tools (task 47, patch 0126).
- Keep as "not verified": the game's build and run with these patches, the speed, `vu1difftest`, `launcher_tests`.
- Source note: 2026-12-15, branch `cloud/2026-12-15-dump-tools`.

# Cloud notes - 2026-12-15, task 46 (the launcher's save format as an interface)

Branch `cloud/2026-12-15-save-format`, stacked on `cloud/2026-12-15-vu-translator-component` (it only needs
`AGENTS.md`, `docs/` and `docs/cloud-notes.md` from the earlier ones; no code overlaps, so a cherry-pick of this one commit works too).

## Done
- `launcher/src/save_format.h`, `game_profile.h` (`saveFormat`), `saves.h/.cpp` (numbers from the format), `main.cpp`
  (hides the Saves and Sound tabs without a format), `config/save_format.json`, `tools/save_tool.py` (reads it),
  `tools/tests/save_format_dump.cpp`, tests in `tools/tests/test_save_tool.py` and `launcher/tests/launcher_tests.cpp`.

## Verify on Windows
`scripts\build.cmd -LauncherOnly` builds the launcher and runs `launcher_tests` (look for no failed check; the new
`testSaveFormat` is next to `testGameProfile`); open the launcher: the Saves and Sound tabs look and work as before
(slot list, copy, export, delete, sound sliders). `python -I -m unittest discover -s tools/tests`: the only failure is
`test_fallback_list_equals_the_source_table`, there before this change.

## Board
No board change.

# Cloud notes - 2026-12-15, task 45 (the VU translator into the runtime tree)

Branch `cloud/2026-12-15-vu-translator-component`, stacked on `cloud/2026-12-15-bringup-diagnostics` (which is stacked on
`cloud/2026-12-15-load-waits`): the three patches 0123, 0124, 0125 apply in order, and the repository files
(`src/z_settings.cpp`, `src/mksm_overrides.cpp`, docs) were edited on top of each other. Merge in that order.

## Done
- `patches/0125-vu-translator.patch`: `PS2Recomp/ps2xVuTranslator/` (steps 1 to 3 of the research note's "Order of work").
- `src/vu1_runtime.cpp`, `src/vu0_runtime.cpp`, `tools/vu1gen/{src,runtime,tests,difftest,cmake}` removed; the game calls
  `ps2xInstallVuTranslation`; aliases in `src/z_settings.cpp`; `scripts/build.ps1`, `scripts/linux-tests.sh`, `AGENTS.md` updated.
- `vu1n_tests` and `vu1n_glue_tests` pass on Linux; `ps2x_tests` 591/591.

## Verify on Windows (nothing of the game's build was run here)
1. `scripts\build.cmd` (full: the patch is applied, `vu1gen` runs on the ELF, the runner links `vu1n_programs`, `vu1n_runtime`,
   `ps2x_vu_glue`). The unity batches of the runner shift (two files left `src\`): expect a full recompile of the generated code once.
2. `scripts\build.cmd -Tests` runs `vu1n_tests` and `vu1n_glue_tests`.
3. `set MKSM_VU1_STATS=1`, `set MKSM_VU0_STATS=1`, run a room: `[ps2x-vu1] last 10 s: N launches translated` and
   `[ps2x-vu0] ...` lines with the same counts as before the change (docs/MKSM.md has the earlier numbers) and the same frame rate.
4. `set MKSM_VU1=verify:20`: `[ps2x-vu1]` lines with `0 differ`.
5. `vu1difftest` from `tools\vu1gen\devbuild.cmd` (it now configures with the component's hook and the images files).
Risk: the link line and the include path of `ps2_vu_translated.h` come from CMake that only Windows exercises.

## Board
No board change.

# Cloud notes - 2026-12-15, task 44 (bring-up diagnostics into the runtime)

Branch `cloud/2026-12-15-bringup-diagnostics`, from `cloud/2026-12-15-load-waits` (it needs that branch's `patches/0123`:
both touch `ps2xTest/CMakeLists.txt` and `main.cpp`; merge the load-waits branch first).

## Done
- `patches/0124-bringup-diagnostics.patch`: `runtime/ps2_bringup_trace.h`, `src/lib/ps2_bringup_trace.cpp`
  (`ps2_bringup::install`, `setCodeRange`, `printThreads`, `printGsDisplay`, `parseWatchList`, `findCallReturns`,
  `GuestProfile`); tests in `ps2_bringup_trace_tests.cpp` (591/591 on Linux, with the IOP suites).
- `src/mksm_overrides.cpp` lost the moved code and calls `ps2_bringup::install`; `src/z_settings.cpp` aliases the six names.

## Verify on Windows
`scripts\build.cmd` (the game module and the runtime must compile; the host profiler is Windows-only code that was only
moved), then `set MKSM_TRACE_CALLS=<an address from docs/MKSM.md>` with `MKSM_TRACE_WATCH=0x4F4E08:4`: `[ps2x-calls]`,
`[ps2x-watch]`, `[ps2x-threads]` and `[ps2x-gs]` lines after the call count in `MKSM_TRACE_SUMMARY`. `set MKSM_PROFILE=1`
(`[ps2x-prof]` every 10 s) and `MKSM_PROFILE=host` (`[ps2x-hostprof]`, `MKSM_PROFILE_THREAD=GsThread`).
`MKSM_THREAD_WATCH`-style summaries in the game module use the runtime's `printThreads` now: check that they still print.

## Board
No board change.

# Cloud notes - 2026-12-15, task 43 (why a room load waits)

Branch `cloud/2026-12-15-load-waits`, from `origin/vu1-native`.

## Done
- `docs/research/2026-12-15-load-waits.md`: every host-side sleep of the game thread, what wakes it, and the finding that
  the IOP thread's SIF commands do not wake an idle EE scheduler (it sleeps to the next vertical blank).
- `patches/0123-wait-trace-iop-wake.patch`: `PS2X_TRACE_WAITS=1` (`[ps2x-waits]`), `PS2X_IOP_WAKE=1`; tests in
  `ps2_wait_trace_tests.cpp` and `ps2_runtime_interrupt_tests.cpp`. `ps2x_tests` 586/586 and the IOP suites on Linux.

## Verify on Windows
`set PS2X_TRACE_WAITS=1`, `set MKSM_DEBUG_MENU=1`, run, Select, Map Select, load a room; read `[ps2x-waits]` in
`logs\run_err.log` (expect `idle:deadline` with a large total). Then `set PS2X_IOP_WAKE=1` and time the room change
(was 4 to 6 s). If it does not change, `idle:posted-event` or a `thread N sema M` line names the real wait.

## Board
No board change: nothing here is verified on the game.
