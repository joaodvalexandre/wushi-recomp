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
