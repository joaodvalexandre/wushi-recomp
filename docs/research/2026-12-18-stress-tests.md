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

## Where the time goes, and two more fixes

The host profile (`MKSM_PROFILE=host`) on the i3 2016 profile showed every thread mostly waiting (the game thread 72 %,
VIF1 97 %, GS 86 %): no one thread is the limit, the process as a whole runs out of its CPU budget and a frame
that misses a vertical blank waits for the next. `MKSM_TRACE_HOST_THREADS=1` (new) gives each thread's share, in per
cent of one processor thread, on this PC in Forest Map 9: the game thread 32-53, GS 23-27, VIF1 22-25, the window
21-24 (in the menus too), the driver's threads 8-16, the IOP 3-6, and the frame panel's sampler 12; 130-170 in all,
where the i3 2016 profile allows about 120.

- The frame panel's sampler took a snapshot of every thread of the machine twice a second (and the GPU counters,
  a wildcard query over every engine): now the handles are kept and the snapshot taken every 5 s, the GPU read every
  2 s: 12 per cent of a thread down to 1-2. (The test runs show the panel; players do not.)
- The window, with a frame cap above 60 (the test settings had `display.framerate = 240`), ended each frame in
  raylib's busy wait on the timer, about 15 per cent of a thread: without spare processors it now sleeps until the
  next frame's time (toolkit `43a8929`). With the default of 60 (one frame per vertical blank, waited on a
  condition) the window thread takes 1-5 per cent.

Measured after both (the PC locked):

| Profile | Wu Shi Map 06 | Forest Map 9 |
|---|---|---|
| i3 2016, `framerate = 240`, panel | 54-60 | 45-53 |
| i3 2016, `framerate = 60`, panel | 58-60 | 50-56 |
| i3 2016, `framerate = 60`, no panel (a player's default) | 56-60 | 49-54 |
| i3 2010, `framerate = 60`, no panel | 36-48 | 31-40 |

The i3 2016 profile now uses 80-93 per cent of a thread in the Forest, under its 120: what is left is the chain
of a frame (the game thread waits for VIF1, VIF1 for the GS) and the CPU rate cap's own throttling, which a real dual
core does not have. The specifications above stand, the minimum now nearer 50-60.

## The final pass (a player's defaults: `framerate = 60`, no frame panel)

Every profile with the HD pack and with the classic textures, toolkit `43a8929` (the PC locked):

| Profile | HD: Wu Shi Map 06 | HD: Forest Map 9 | Classic: Wu Shi Map 06 | Classic: Forest Map 9 |
|---|---|---|---|---|
| this PC | 60 | 60 | 60 | 60 |
| i5 2016 | 60 | 60 | 60 | 60 |
| two full cores | 59-60 | 59-60 | 60 | 58-60 |
| i3 2016 | 58-60 | 50-56 | 57-60 | 45-56 |
| i3 2010 | 33-48 | 27-37 | 34-48 | 28-34 |
| Core 2 Duo 2010 | 28-39 | 22-29 | 30-40 | 24-34 |

The textures still make no difference. Specifications, as measured:

- **Recommended**: a 4-core processor from 2016 or later (an i5-6500 class, or two modern cores), 4 GB of RAM, a GPU
  with OpenGL 3.3 and Vulkan and 1 GB of video memory (2 GB with the HD pack): 60 everywhere.
- **Minimum**: a dual core from 2016 (an i3-6100 class): 57-60 in most rooms, 45-56 in the heaviest; 2 GB of RAM;
  512 MB of video memory with the classic textures. Keep `display.framerate` at 60 there.
- Below that (the dual cores of 2010) the game runs at half speed to two thirds.
