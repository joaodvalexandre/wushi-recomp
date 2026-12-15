# Why a room load waits: the EE game thread's sleeps (task 43)

Read on 2026-12-15 from the pinned PS2Recomp tree (`e563698` plus `patches/0001`..`0122`), by a cloud run with no game
and no GPU. **Certain** = read in the code; **inferred** = a reading that only a Windows run can confirm.

Measured before (Windows, `docs/MKSM.md` 2026-12-15): each room change freezes the picture 4 to 6 s, the game thread
waits 50-65 % of the load in `EeScheduler::waitForEvent`, the game's code a few per cent, the disc reads are answered at
once.

## Every way the game thread sleeps

The "game thread" runs `EeScheduler::run()`; guest EE threads are green threads inside it. The host thread only sleeps
in two places, both in `EeScheduler.cpp`:

1. **`waitForEvent()`** (certain). Reached from `run()` when no guest thread is ready and no invocation is pending. It
   waits on `m_eventCv` until (a) an event is posted (`postEvent`: `Stop`, `ExternalWake`, `Dmac`; only `ps2_runtime.cpp`
   `postEeEvent` and MPEG code call it), or (b) the earliest *host* deadline in `m_deadlines` (the next `VBlankStart`
   or `VBlankEnd`, an alarm) or of the EE timers. On a timeout it accounts the cycles up to the deadline.
2. **`processDueDeadlines()`** (certain). When the EE cycle count has caught up with a deadline whose host time has not
   come, it waits (`wait_until`) to that host time: the pacing of vertical blanks to 60 Hz. A thread that computes
   faster than real time is paced here, not lost.

Everything else a guest thread does is *logical* waiting, a state change plus a switch to another guest thread
(`blockCurrent`, then `throwTransfer(Block)`), with no host sleep unless nothing else is ready, which is case 1:

| Wait | Where | Woken by | Fixed delay / polling |
|---|---|---|---|
| `SleepThread` | `sleepCurrent` | `wakeupThread` / `iWakeupThread` (guest code, handlers) | none |
| `WaitSema` | `waitSemaphore` | `signalSemaphore` (guest, handlers, `dispatchSifCommand`) | none (no timeout) |
| `WaitEventFlag` | `waitEventFlag` | `setEventFlag` | none |
| `WaitVSyncTick` | `waitVSync` | the `VBlankStart` event (`completeVSync`) | one vertical blank, by design |
| MPEG / external | `waitExternal` | `ExternalWake` event | none |
| `DelayThread`, `sceCdDelayThread` | the CD stub returns 0 at once (certain); the kernel's `DelayThread` was not found as a host sleep | n/a | none |
| SIF RPC (`sceSifCallRpc`) | `Syscalls/RPC.cpp`: the IOP side runs inside the call; with `rmode` waiting the guest polls `sceSifCheckStatRpc` | the IOP finishing | none |
| CD reads | answered by the file layer in the call (task statement: "answered at once") | n/a | none |

## The finding: IOP to EE commands are only seen at the next deadline (certain code, inferred effect)

With the IOP on its own thread (`patches/0062`), the IOP's commands to the EE (`isceSifSendCmd`, which the sound and
streaming drivers use to answer the game: `PS2IopHostAdapter::sendSifCommand`) are queued by `queueIopSifCommand` and
**handed to the EE only from `advanceIopEeCycles`** (`drainIopSifCommands`), which runs when the game thread *accounts
cycles*. `queueIopSifCommand` posts nothing to `m_eventCv`.

When every guest thread is waiting for exactly such an answer (a semaphore the SIF command handler signals), the
scheduler is idle in `waitForEvent()`, nothing accounts cycles, the command sits in the queue, and the wait ends at the
next deadline: **the next vertical blank, up to 16.7 ms later**. A load that is a chain of N request/answer pairs
between the EE and the IOP then takes N frames instead of N times the IOP's own latency. That matches "a load that
runs at the frame rate" in the task, and the idle share (50-65 %) with the game's code at a few per cent. It is
**inferred** that the load is such a chain; the diagnostic below measures it.

## What was added (off by default)

- `PS2X_TRACE_WAITS=1` (`patches/0123`): per second, `[ps2x-waits]` lines with the host time summed by kind:
  `idle:posted-event`, `idle:deadline` (the idle wait of case 1, by what ended it) and `thread <id> sema <n>`,
  `eventflag <n>`, `sleep`, `vsync`, `external <type>`, `mpeg <type>` (a guest thread from blocking to being made
  ready, with count and maximum). Pure sums in `runtime/ps2_wait_trace.h`, tested.
- `PS2X_IOP_WAKE=1` (`patches/0123`): `queueIopSifCommand` posts a no-effect event (`Dmac`) so the idle scheduler wakes,
  and `run()` drains the queued commands right after `waitForEvent()`. Not verified against the game.

## On Windows

```
set MKSM_DEBUG_MENU=1
set PS2X_TRACE_WAITS=1
scripts\run.cmd 120          # Select, Map Select, load a room; read logs\run_err.log for [ps2x-waits]
```
Then compare with `set PS2X_IOP_WAKE=1`. In the first run look for `idle:deadline` with a large total and a count
near 60 per second during the load (each ending on a vertical blank) and a `thread N sema M` with the same count. If
`PS2X_IOP_WAKE=1` turns the freeze from 4-6 s to well under a second, the finding is confirmed; if `idle:posted-event`
dominates instead, the wait is the IOP's own speed (the IOP thread ticks every 1 ms, `iopThreadLoop`, so that is a
1 ms granularity per round trip: look at `kTick`).
