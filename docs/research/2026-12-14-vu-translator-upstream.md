# The VU1/VU0 translator as a PS2Recomp component: design and first step, 2026-12-14, cloud

Task 40. The owner wants everything generic in PS2Recomp (the fork's `wushi` branch, for a future recomp of another
game). This note says what is generic in `tools/vu1gen`, `src/vu1_runtime.cpp` and `src/vu0_runtime.cpp`, how it
becomes a component, how a second game finds its images, and what was done on Linux. **Certain** = read in the code or
run here; **inferred** = a design that has not been tried.

## What is generic, what is the game's

| Piece | Generic? |
|---|---|
| `tools/vu1gen/src` (decoder, flow, emitter, images parser) | yes. The only game input is the images file and the ELF. |
| `tools/vu1gen/runtime` (`vu1n_api.h`, `vu1n.h`, `vu1n_runtime.cpp`) | yes, no game names, header and one source. |
| `tools/vu1gen/difftest` (`vu1difftest`) | yes; needs `ps2_runtime` (the interpreter is the oracle) and, for captures, the game's launch records. |
| `tools/vu1gen/tests` (`vu1n_tests`) | yes; reads `config/vu1_images.txt` and `config/vu0_images.txt` for the images-file tests (the paths are compile definitions). |
| `src/vu1_runtime.cpp`, `src/vu0_runtime.cpp` | generic logic, MKSM names: `MKSM_VU1`, `MKSM_VU1_DUMP`, `MKSM_VU1_STATS`, `MKSM_VU0`, `MKSM_VU0_STATS`, `MKSM_VU0_IMAGE_DIR`, the tag `[mksm-vu1]` / `[mksm-vu0]`, and the entry points `mksmInstallVu1` / `mksmInstallVu0` called from `applyMksmOverrides`. |
| `config/vu1_images.txt`, `config/vu0_images.txt` | the game's: ELF addresses and hashes (no game data). |

Nothing in the glue needs a patch to PS2Recomp today (certain): it replaces the public MSCAL/MSCNT callbacks of
`PS2Memory` after `initialize()`, and the build adds the targets through `CMAKE_PROJECT_PS2Runtime_INCLUDE`
(`tools/vu1gen/cmake/ps2recomp.cmake`, a hook, no patch). Moving the component into the fork is therefore a copy plus
two small API decisions, not a rewrite.

## Design

**Where it lives (inferred).** In the fork's `wushi` branch, as a directory of its own, `ps2xVuTranslator/`
(not `ps2xRuntime/`: the generator is a build tool, the runtime part a small library): `src/` (generator),
`runtime/` (the translated programs' runtime), `tests/`, `difftest/`, `cmake/`. `ps2xRuntime/` gets the glue as
`src/lib/ps2_vu_translated.cpp` and `include/ps2_vu_translated.h`.

**Where the generator runs in the build.** Unchanged from today (certain): `add_custom_command` runs `vu1gen` at
build time with the game's ELF, the images files and an output folder in the build tree (never the repository: the
sources quote the game's microcode), and the generated sources are compiled into `vu1n_programs`, linked into the
runner. In the fork the call moves behind one CMake function so a game's CMake says:

    ps2x_add_vu_translation(<runner target>
        ELF <path to the game's ELF>
        VU1_IMAGES <file>  VU0_IMAGES <file>)

which defines the custom command, the two libraries and the link line. The option that builds the component's own
targets without a game (generator, `vu1n_tests`) is `PS2X_BUILD_VU_TRANSLATOR` (default ON; they need only a C++20
compiler). `vu1difftest` stays behind `TARGET ps2_runtime`.

**The runtime API (inferred).** One call replaces `mksmInstallVu1` / `mksmInstallVu0`:
`bool ps2xInstallVuTranslation(PS2Runtime &runtime)`, which reads `vu1nPrograms()` and `vu0nPrograms()` (the tables the
linked generated library defines; empty tables when the game has no images file, as `difftest/no_programs.cpp` does
today) and installs the callbacks. The environment names become `PS2X_VU1`, `PS2X_VU0`, `PS2X_VU1_DUMP`,
`PS2X_VU1_STATS`, `PS2X_VU0_STATS`, `PS2X_VU0_IMAGE_DIR` and the tags `[ps2x-vu1]`, `[ps2x-vu0]`; the game's
`z_settings.cpp` copies the `MKSM_*` names to them as it does for the diagnostics of task 36. The game calls the one
function from its override setup.

**Naming (certain).** The generator and library names are already neutral (`vu1gen`, `vu1n_*`, `Vu1nProgram`); only
`project(mksm_vu1gen ...)` in `tools/vu1gen/CMakeLists.txt` and the `MKSM_` / `mksm-` strings of the glue and
`PROGRESS.md` name the game.

## How a second game finds its images: the discovery step (inferred, not built)

A game's images file says which micro memories to translate. For MKSM it was written by hand from captured launches.
For another game the steps are:

1. **Record.** Run the game with the interpreter and record, at each MSCAL / MSCNT, the 16 KB micro memory (VU1) or 4 KB
   (VU0), its FNV-1a hash (the hash `vu1difftest` names captures by) and the entry address. `MKSM_VU1=verify` with
   `MKSM_VU1_DUMP` already writes `code_<hash>.bin` for launches that differ; a recording mode that writes every
   distinct image once, with a count of launches and the set of MSCAL addresses seen, is the missing piece (small:
   the glue already hashes the micro memory to pick a program).
2. **Rank.** Keep the images that cover most launches (MKSM: three VU1 images carry all the launches; the rest are
   interpreted for free). Launch counts decide what is worth translating.
3. **Locate in the ELF.** An image is translated from the ELF's bytes (so the build needs no capture), so each recorded
   image must be found in the ELF's loadable segments: search for the image's first bytes (the code is the same
   bytes the game DMAs up). Where the game uploads a longer block than the program (MKSM's routine sends 16 KB from the
   program's address, so an image is the program plus what follows it) the match gives the address of the program
   and the rest is whatever follows. VU0 micro memory assembled from several uploads (MKSM's) needs `piece` lines: found
   the same way, piece by piece, from the uploads' sources. **A game that loads its microcode from a data file and
   not from the ELF cannot be found this way**: the images file would need a `file <name> <offset>` form (the
   installer's disc map already reads files), a grammar change to decide when such a game is met.
4. **Fill in the rest.** `pairs` (the code's extent) from the first never-reached pair after the last E-bit path
   (`vu_flow` already computes reachability; the same exploration can propose it), `mscal` from the recorded
   entries, `subroutine` from the recorded JALR targets (any other target is left to the interpreter, so an incomplete
   list costs speed, not correctness).
5. **Check.** `vu1gen` refuses an ELF whose image has another hash, `vu1difftest` replays the captures against the
   interpreter (0 mismatches is the bar), and the glue's `verify:<n>` mode samples launches in the game.

A `vu1gen --discover <recording folder> --elf <ELF>` command that does 2 to 4 and writes a candidate images file is the
natural tool; it is not written here (it needs a recording of a game, and the cloud has none).

## First step, done (Linux)

The generator and its unit tests did not build with GCC (certain, new finding): the arithmetic of `runtime/vu1n.h`
uses SSE4.1 (`_mm_min_epi32`) and GCC wants `-msse4.1`; and one test, "fast helpers on hand-picked values" (a product
that is a denormal, `1.0 - 2^-140`, which must truncate to the float below 1.0), failed because GCC folded the
expression with round-to-nearest: the translated arithmetic runs under a changed MXCSR (round toward zero), so the
build must tell the compiler the rounding mode is not the default.

- `tools/vu1gen/cmake/targets.cmake`: GCC and Clang get `-msse4.1 -frounding-math -ffp-contract=off` on every target
  of the component (MSVC's `/fp:precise` was already there). With them `vu1n_tests` passes: **44 cases, 2172 checks, 0
  failed**, built from the folder as a project of its own in 12 s on 2 cores (Ubuntu 24.04, g++ 13, Release). Without
  `-frounding-math`, 1 check fails.
- `scripts/linux-tests.sh` builds the folder (step 5b) and runs `vu1n_tests` with the other suites.
- Inferred, for Windows: the new flags are GCC/Clang only (the MSVC branch is untouched), so the Windows build is
  unaffected; a Clang build of the generated programs would need the same flags, which the function above sets.

## Order of work, when the owner decides

1. Copy the component into the fork (`ps2xVuTranslator/`) and add `ps2x_add_vu_translation`; the MKSM repository's
   `tools/vu1gen` becomes a pointer (the games' repositories keep only their images files).
2. Add `ps2_vu_translated.cpp` with `ps2xInstallVuTranslation` and the `PS2X_*` names (a patch with a test: a fake
   program table and a fake micro memory, the same checks `runtime_tests.cpp` makes of the runtime).
3. Aliases in `src/z_settings.cpp`; `src/vu1_runtime.cpp` and `src/vu0_runtime.cpp` are deleted, `applyMksmOverrides`
   calls the one function.
4. `vu1gen --discover` when a second game exists.
Each step can be checked on Linux except the game's own build and run (the picture and the speed are Windows work).
