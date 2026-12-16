# To validate: the switch from PS2Recomp to ps2x-toolkit

A note for the local session on Windows (2026-12-16), written by a cloud session. Nothing in `vu1-native` changes
except this file: the work is on the branch **`cloud/2026-12-16-toolkit-submodule`** (commit `8986d01`), to build and
run here before it is merged.

## What the branch changes

- The submodule `PS2Recomp/` (the fork `joaodvalexandre/PS2Recomp`, upstream `e563698` plus `patches/0001`-`0128`
  applied by the build) is replaced by **`ps2x-toolkit/`**: the project's own toolkit, `joaodvalexandre/ps2x-toolkit`
  (private), `master` at `809e2e9`.
- `patches/` is deleted. `scripts\build.ps1` no longer applies patches: it checks out the toolkit commit the
  repository records for the submodule (`scripts/common.ps1` reads it from the index, `$ToolkitCommit`).
- The build folders move from `PS2Recomp\out\` to `ps2x-toolkit\out\`. The launcher looks for the game there, the
  tool wrappers in `tools/` call `ps2x-toolkit/tools/`, `tools/vu1gen/devbuild.cmd` reads `MKSM_VU1_TOOLKIT`
  (was `MKSM_VU1_PS2RECOMP`).
- `AGENTS.md` (layout and rules: a toolkit change is a commit in `ps2x-toolkit`, then the submodule is moved),
  `README.md`, `CREDITS.md` (ran-j still thanked, as the origin of the toolkit), `.recomp.json` and `CLAUDE.md` name
  the toolkit. Research notes in `docs/` keep their sources. `docs/MKSM.md` has a section for the switch.

What the toolkit at `809e2e9` holds, against the old build (pinned commit plus the 128 patches):

1. The same base and the 128 patches, applied as one commit (`7cd4e0e`).
2. 13 upstream fixes taken after the base (listed in the toolkit's `UPSTREAM.md`). **They were never in the game's
   build**: a difference in the game after the switch may come from one of them.
3. Android, PS Vita (top level) and Studio removed; the CI workflow removed.
4. Comments made neutral: the `// MKSM:` marker, `patch NNNN` and `patches/NNNN` pointers, "Ko-op/Versus" and a level
   name. Two CMake strings changed with them, on both sides: the `raudio.c` line is now marked
   `PS2X: stereo stays in front`, and the variable `mksmRect` in the code `ParallelGSTextureHook.cmake` writes into
   paraLLEl-GS is `hookRect`.

Verified in the cloud (Linux, CPU GS backend, no Vulkan): `ps2x_tests` 604/604, the three IOP suites, `vu1n_tests`,
`vu1n_glue_tests` and the Python tests of `tools/tests`. **Not verified**: anything on Windows, the paraLLEl-GS build
(it is where `hookRect` lands), the game build, a run.

## Steps

1. Check out the branch and let git set up the new submodule:

   ```
   git fetch origin
   git checkout cloud/2026-12-16-toolkit-submodule
   git submodule sync
   git submodule update --init ps2x-toolkit
   ```

   The old `PS2Recomp\` folder stays on disk, untracked (it holds `out\`: the old builds, the generated code and the
   paraLLEl-GS checkout). Keep it until the switch is validated, then delete it. To save the paraLLEl-GS clone
   (about 216 MB), it can be moved first: `move PS2Recomp\out\parallel-gs ps2x-toolkit\out\parallel-gs` (create
   `ps2x-toolkit\out` first). The rest of `out\` is rebuilt.

2. Full build with the tests: `scripts\build.cmd -Reset -Tests`. Expected:
   - the step `ps2x-toolkit at 809e2e9...` and no `applying NNNN-....patch` lines;
   - the C++ generated again from the ELF (a new build folder), the runner built;
   - `ps2x_tests` all passed, the three IOP suites, `vu1n_tests`, `vu1n_glue_tests`, `launcher_tests`;
   - the CMake line `raylib: stereo output kept in the front speakers (raudio.c)` on the first configure;
   - paraLLEl-GS compiles (`gs_interface_transfer_tails.cpp`, patched by `ParallelGSTextureHook.cmake`).

3. A run to the first level: `scripts\run.cmd`, then play a little, as after any runtime change. Look at the picture
   (3D, HUD, HD textures), the sound (front speakers on a surround device), the movies, a save and a load.

4. `WuShiLauncher.exe` from `ps2x-toolkit\out\build-launcher` finds the game build and starts it.

5. The tools: `python -I -m unittest discover -s tools/tests`, and one wrapper on the game, e.g.
   `python tools\ee_disasm.py game\SLES_535.24 0x100000`.

## If something breaks

- A build error in paraLLEl-GS around `textureReplacementHook` or `hookRect`: `ps2x-toolkit/ps2xRuntime/cmake/ParallelGSTextureHook.cmake`
  (the strings it searches for and the ones it writes).
- A difference in the game that the old build did not have: compare with `vu1-native` (still the old submodule and
  patches); the 13 upstream fixes in `ps2x-toolkit/UPSTREAM.md` are the first suspects.
- A fix goes into `ps2x-toolkit` as a commit (on its `master`, or a branch), then here
  `git -C ps2x-toolkit checkout <commit>` and `git add ps2x-toolkit` on the branch.

## When it works

Merge `cloud/2026-12-16-toolkit-submodule` into `vu1-native`, record what was verified in `docs/MKSM.md`, delete this
file and the old `PS2Recomp\` folder. The fork `joaodvalexandre/PS2Recomp` is then no longer used by the game.
