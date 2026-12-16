# Severing PS2Recomp from upstream: state and strategy (2026-12-16, cloud)

Written by a cloud run at the owner's request. **Certain** = measured in the trees; **proposal** = needs the owner's call.

## 1. What is new upstream

The fork's `main` (the only upstream copy this session can read; `ran-j/PS2Recomp` itself is not attached) is **25 commits
past the pinned `e563698`** (2026-10-23), all from 2026-11-24 and 2026-12-10/11. Whether upstream has moved since the
fork's last sync could not be checked from here.

**The series cannot be rebased on it.** `git apply --check` of `patches/0001` already fails on the new tree, and the
rest cascade: upstream's new commit `ccc1655` (boot hangs, IOP module loading) lands its own SPU2 (`iop_spu2.cpp`, +669
lines), SIO2, dmacman and format imports, which overlap our patches 0040..0045/0085 (our SPU2, libsd, sound sink). Moving
the pin means resolving that by hand, once, and then every later bump the same way. That is the cost of staying
connected, and the reason to cut.

### The 25 commits, one by one (branch `cloud/2026-12-16-standalone` of the fork)

Cherry-picked onto the series' tree with `-x` (the commit message names the upstream hash):

| Upstream | What | Result |
|---|---|---|
| `86030f5` include `<cstring>` in a test | applied |
| `cdcf3f0` Studio: pin ImGuiFileDialog | applied (Studio is then removed) |
| `3df8710` CMake: SSE4.1 for GCC/Clang | applied |
| `61bad59` `/Qspectre-` only for cl.exe | applied |
| `e787811` VU0 S1/S2 test independent of cwd | applied |
| `d13b819` README | applied |
| `de1bf51` VCALLMSR reads CMSAR0 (was out of bounds `vi[27]`) | applied; a real recompiler fix |
| `7214150` MMI: `sa[3:0]` for PSLLH/PSRLH/PSRAH | applied; a real fix |
| `9f3e303` VU1: vf0 constant for the lower instruction of a pair | applied |
| `4a2fad2` FPU: CVT.S.W rounds toward zero | applied |
| `4c7e184` skip Ghidra map entries with unaligned start | applied |
| `4056daf` all four VU memories through the special-address path | applied |
| `4977b3d` VU1 EFU sub-opcode numbering | applied |
| `ccc1655` boot hangs, IOP module loading | **not taken**: overlaps our IOP/SPU2 work (31 files conflict); read it and port the part that matters (the BIOS-only CD search) by hand |
| `2ab89fa`, `0ce49d1` MSVC inline / strict float in the CPU rasterizer | **not taken**: the CPU rasterizer is not used (paraLLEl-GS, native); conflicts with our changes there |
| `fdeaa66` MOVZ/MOVN keep rd's upper half | **already in our series** (same fix, our own comment): the conflict is one comment line; only its two tests could be added |
| `acf2354`, `5810e20`, `5261e83` EE thread syscalls return the thread id / priority restored on dormant | **to port by hand**: overlaps our `patches/0072` (thread syscalls return id); take the missing parts and the tests |
| `abaf0ca`, `9a095c3` IOP DeleteThread refuses non-dormant / timrman period | **to port by hand**: test-file conflicts only |
| `0c8516b` wrap VIF MPG uploads within micro memory | **to port by hand**: conflicts with our VIF1 interpreter changes (0028, 0033, 0059) |
| `0d4ef9d`, `a25c97a` DMA chain limit, TADR/ASR form, packet QWC | **to port by hand, carefully**: our patches 0015, 0051, 0069 changed the same DMA code |

## 2. The cut

**Proposal** (the owner's decision; nothing here needs a force push or touches upstream):

1. **A new repository of the owner's**, with a name that is not PS2Recomp's (suggestion: a short neutral name for the toolkit).
   Its first commit is the tree of `cloud/2026-12-16-standalone` (so it starts with the series already applied, no
   `patches/`), with a **`UPSTREAM.md`**: the upstream URL, the last commit read (`a25c97a` of the fork's main, 2026-12-11),
   the list of upstream commits taken or ported (table above) and the ones skipped on purpose. The fork's history is not
   needed: the pinned commit plus one commit per patch in `wushi` stays as the archive; keep the fork itself as the record.
2. **The game repository** replaces the `PS2Recomp/` submodule with the new repository (same path), and loses the machinery
   that existed only for patching: `patches/`, the apply loop and `$PS2RecompCommit` in `scripts/common.ps1` / `build.ps1`,
   the patch step of `scripts/linux-tests.sh`, and the "Editing or adding a patch" rule of `AGENTS.md`, which becomes
   "change the toolkit's own source, with a test". `docs/CLOUD_TASKS.md`'s rules about the fork branches go the same way.
   This needs a Windows build to prove (`scripts\build.cmd -Reset -Tests`), so it is a step for the local session, in one
   commit that can be reverted.
3. **Upstream intake from then on**: no merges, no rebases. Now and then (the owner's choice: by release, or when a game
   shows a bug) read upstream's log, and port a fix by hand as a normal commit in the toolkit that says
   `ported from upstream <hash>`; record it in `UPSTREAM.md`. The cherry-pick table above is the first entry.
4. **Licence**: PS2Recomp is **GPLv3** (`LICENSE`). Cutting the history does not change that: the toolkit stays GPLv3,
   upstream's copyright notices and the licence text stay, and `UPSTREAM.md` credits ran-j and the contributors. (The game
   repository links the toolkit, so its own licensing follows from that: worth the owner's attention before a public
   release.)

## 3. Cleanup backlog for the new toolkit (in this order; each a commit with the tests passing)

1. Done on the standalone branch: Android, PS Vita and Studio removed at the top level (`android/`, `vita/`,
   `ps2xStudio/`, their CMake hooks). **Left**: the platform ifdefs and Vita/Android sections inside
   `ps2xRuntime/CMakeLists.txt` and `src/lib/ps2_android_runtime.cpp`: removing them needs a Windows build to confirm.
2. The marker `// MKSM:` (about 600 lines): once the repository is the owner's own it marks nothing. A mechanical pass
   can remove it (it keeps its text), after the cut and with the diff checked by the tests. The owner's decision.
3. The project name `PS2RetroX` (root `CMakeLists.txt`), `PS2X_*` variables, the `ps2x*` folder names: keep, they are
   stable names the game already uses; only the root project name and the README need the toolkit's own identity.
4. Move the toolkit's own features out of upstream's big files: `ps2_runtime.cpp` (3.2k lines), `EeScheduler.cpp` (2.5k),
   `Stubs/MPEG.cpp` (2.8k), `gs_native_backend.cpp` (2.3k), and split the 7k-line `ps2xTest/src/ps2_gs_tests.cpp` by area.
5. `games_database.cpp` (803 lines of disc ids; the runtime runner uses it) and `sce_symbol_database_data.h` (12 MB, the
   analyzer's SDK signatures): both are data, keep; move to a `data/` folder if the build time of the header hurts.
6. Linux: left for later, as the owner decided (the recipe and its stubs stay as they are).

## 4. Why (the owner's words, 2026-12-16)

The aim is the owner's own recompilation repository, with its own configurations, renderer (paraLLEl-GS now, the native
one later) and integrations that upstream does not have. That shapes the plan above: the new repository is a product, not
a patched copy. Its README, name and layout describe its own stack; upstream is credited in `UPSTREAM.md` and read as a
source of fixes, not followed. Items 2 and 4 of the cleanup backlog (drop the marker, split the big files) serve that
directly and should come soon after the cut, while the diff against upstream still matters little.
