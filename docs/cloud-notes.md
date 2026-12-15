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
