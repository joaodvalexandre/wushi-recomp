# Stress tests for older hardware (2026-12-18)

What the game needs from a PC, measured on one machine (Ryzen 7 5800X, 8 cores / 16 threads at 3.8 GHz, RX 6950 XT
16 GB, 32 GB RAM, Windows 11) with older processors simulated, and what the runtime changed for two cores.

## How

- The route `forest_map9` of `tools/pad_routes.txt` (with `MKSM_DEBUG_MENU=1` and `continue.txt` on slot 2): Continue
  into Wu Shi Map 06 (about 25-35 s of loading), play there, then the debug Map Select's Forest Map 9, the heaviest
  room (loaded at about 75 s), 105 s in all, sound on, the quick build, the GPU backend unless named.
- The frame rate is the game's own (the vertical blanks it drew, the `spu2:` line of `PS2X_TRACE_AUDIO=1`), every 5 s:
  the window's vertical sync does not count. The windows at 25-35 s and 65-75 s are the loads.
- An older PC is simulated by the process's affinity (which threads it may use) and a job object's CPU rate hard cap
  (`JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP`, in 1/100 % of the whole machine: 625 is one thread of the 16). The cap
  stands for a slower clock and an older core together; the profiles are estimates from single-thread benchmarks
  (a 2016 Skylake core about 60 % of a Zen 3 core, a 2010 Westmere about 36 %, a 2010 Core 2 about 30 %).
- Memory: the job object's commit limit (`JOB_OBJECT_LIMIT_PROCESS_MEMORY`); video memory from the GPU's performance
  counters (`\GPU Process Memory(pid_*)\Dedicated Usage`).

| Profile | Threads (affinity) | CPU cap |
|---|---|---|
| this PC | 16 | none |
| i5, 2016 (4 cores) | 4 cores, one thread each (`0x55`) | 15 % |
| two full cores | 2 cores (`0x5`) | none |
| i3, 2016 (2 cores) | `0x5` | 7.5 % |
| i3, 2010 | `0x5` | 4.5 % |
| Core 2 Duo, 2010 | `0x5` | 3.75 % |
| one thread | `0x1` | none |

## Results

Frames a second, every 5 s, the ranges outside the loads:

| Profile | Wu Shi Map 06 | Forest Map 9 |
|---|---|---|
| this PC, HD | 60 | 60 |
| i5 2016, HD and classic | 60 | 60 |
| two full cores | 57-60 | 56-60 |
| i3 2016, HD | 48-57 | 38-47 |
| i3 2010, HD | 18-32 | 21-25 |
| Core 2 Duo 2010, classic | 8-26 | 6-22 |
| one thread (no cap), HD | 49-56 | 26-48 |

- The textures do not decide it: classic and HD are within 2 frames a second on every profile.
- Memory: about 545 MB committed with the HD pack (630 MB on one thread), 210-315 MB of video memory (classic, HD).
  Under a commit limit of 512 MB the game ends in the AMD OpenGL driver after about 35 s; 1 GB runs. Windows pages
  instead of failing on a real PC with little RAM, so 2 GB is the floor and 4 GB comfortable.
- A PS2's processor (one thread at 0.5 % of the machine) does not get through the boot.
- Folding threads back onto the game thread on two cores (`PS2X_IOP_THREAD=0`, `PS2X_VIF1_THREAD=0`,
  `PS2X_GS_THREAD=0`, VIF1 and IOP together) changes 1-3 frames a second either way; paraLLEl-GS (the GPU backend's
  compute) is slower than the default there (Forest 29-37).

## The change for two cores (toolkit `ca5d51c`)

The GS thread's producer and worker and the VIF1 sync spun a short while before sleeping, which pays only with
cores to spare: on two the spin takes the core the awaited thread needs. They now spin only with 6 usable threads or
more (`ps2HostSpinWaits`, `PS2X_SPIN_WAITS=0|1` decides instead), and the window's pacing waits on a condition
signalled at the vertical blank instead of polling every 250 us. Measured again (the PC locked, the display off; a
control run with the old spins, `PS2X_SPIN_WAITS=1`, under the same conditions):

| Profile | Wu Shi Map 06 | Forest Map 9 |
|---|---|---|
| this PC | 59-60 | 60 |
| i3 2016, old spins | 50-57 | 39-48 |
| i3 2016 | 50-58 | 39-49 |
| i3 2016, classic | 51-59 | 38-50 |
| two full cores | 58-60 | 56-58 |
| i3 2010 | 19-35 | 21-28 |
| Core 2 Duo 2010 | 4-29 | 18-21 |

A gain of 1-3 frames a second on the weak dual cores: what limits them is the game thread's own work (the
recompiled game code, the VU0 programs and the EE's side of the hardware), which the next step profiles.

## Specifications, as measured

- Recommended: a 4-core processor from 2016 or later (an i5-6500 class), 4 GB RAM, a GPU with OpenGL 3.3 / Vulkan and
  1 GB of video memory (2 GB with the HD pack): 60 everywhere.
- Minimum: a dual-core with two threads per core or two fast cores (an i3 from 2016 plays at 40-58, the heaviest
  rooms at 40), 2 GB RAM, 512 MB of video memory with classic textures.
- Below that (2010 dual cores) the game runs at half speed or less.
