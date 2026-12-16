# PS2Recomp as a generic toolkit: audit of the patched tree (task 48)

Read on 2026-12-16 from the pinned tree (`e563698` plus `patches/0001`..`0128`), by a cloud run. **Certain** = found by
searching the patched tree; the series was applied from the pinned commit before and after the rewrite.

## What was searched

Every line of the patched tree that names this game, its launcher or its disc: `MKSM`, `WuShi`, `Wu Shi`, `SLES_5*`,
`535.24`, `53524`, `warrior`, `shrine`, the game's title words, game addresses in comments and examples. The two data
files that list other games (`games_database.cpp`, `sce_symbol_database_data.h`: upstream's, hold many `SLES-*` ids) are
not this game's and stay as they are.

## What stays

- The change marker `// MKSM:` (also `# MKSM:`, `/* MKSM: */`, `// MKSM 0111:` with a patch number) in about 600 lines:
  the owner's choice of 2026-12-16 (it marks what is not upstream's).
- No `MKSM_*` variable is read inside PS2Recomp. The only one named in the runtime was in a comment and a test message.
- Defaults: no game id, file name or address is a default anywhere in the runtime (checked: no `SLES`, no `.WAD`, no
  game path). The one remaining game-looking numbers are test data: `ps2xVuTranslator/tests/images_tests.cpp` uses
  two ELF addresses (`0x49BAE0`, `0x49B448`) as sample values of the images-file parser; they are just numbers there.

## What was rewritten (inside the patch files, so the series still applies in order)

| Where (patch) | Was | Now |
|---|---|---|
| `Kernel/Stubs/GS.cpp` (sceGsLoadImage) | "MKSM's CLUT uploads" | "a game's CLUT uploads" |
| `Kernel/Stubs/Pad.cpp` | "MKSM reads its buttons ... at 0x212808" | "A game may read its buttons ..." (address dropped) |
| `ps2xIOP/.../iop_spu2.cpp`, `iop_spu2.h` | "(MKSM: was linear ...)", "the ones of the game" | neutral |
| `ps2xIOP/tests/iop_import_tests.cpp` | "MKSM loads every sound bank" | "a game may load ..." |
| `ps2xTest/src/code_generator_tests.cpp` | "MKSM's wait-for-VU1 loop (0x24EA10)" | "A game's wait-for-VU1 loop" |
| `ps2xTest/src/ps2_runtime_interrupt_tests.cpp`, `ps2_runtime_kernel_tests.cpp`, `ps2_memory_tests.cpp`, `ps2_gs_tests.cpp`, `pad_input_tests.cpp` | "MKSM" as the game in comments | "a game" |
| `include/runtime/cd_disc_map.h` | "(the WuShi launcher)" | "(a launcher)" |
| `include/runtime/ps2_bringup_trace.h` | "the MKSM override module ... its MKSM_* names" | "a game's override module ... its own names" |
| `include/runtime/ps2_discord_rpc.h` and its test | "Playing MKSM", `large_text` "MKSM" | "Playing a game", "Example" |
| `ps2xTest/src/ps2_memory_tests.cpp` (window title) | `"MKSM"` | `"Example"` |
| `ps2xTest/src/ps2_gs_tests.cpp`, `ps2_discord_rpc_tests.cpp` | `mksm_pack_index_test`, `/tmp/mksm-discord-test-XXXXXX` | `ps2x_...` |
| `cmake/ParallelGSTextureHook.cmake` | generated identifiers `mksmRegs`, `mksmImage` | `hookRegs`, `hookImage` |
| `ps2xVuTranslator/src/main.cpp`, `tools/ee_disasm.py` | `<SLES_535.24>`, `0x24D050` as the example | `<game ELF>`, `0x100000` |
| `ps2xVuTranslator/glue/*.cpp` | "docs/MKSM.md", "the game repository" | neutral |
| `include/runtime/gs/gs_types.h`, `ps2_gs_tests.cpp` | `MKSM_DEINTERLACE=0` | `PS2X_DEINTERLACE=0` |

`MKSM_DEINTERLACE`: the runtime never read it (the game module did, `src/mksm_overrides.cpp`). The module now reads
`PS2X_DEINTERLACE`, and `src/z_settings.cpp` copies `MKSM_DEINTERLACE` to it when only the old name is set, so the
player's settings and scripts keep working.

## Not done, on purpose

- The cmake text patch in `ps2xRuntime/CMakeLists.txt` that matches `"MKSM: stereo stays in front"` is a marker string
  used to detect an already patched file; renaming it would change nothing for a game.
- Renderer: paraLLEl-GS stays the default backend, `PS2X_GS_BACKEND=native` an option, the Android and PS Vita ports
  are untouched.
- Code that is really this game's: none found in the patches (the game's behaviour is in `src/`).
