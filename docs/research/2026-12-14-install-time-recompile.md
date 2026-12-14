# Install-time recompile of the game's code (task 42, research)

Research only; nothing was built or run. Questions come from `docs/NATIVE_PORT.md` (phase 2: translate the player's
copy at install). Each fact is tagged **[measured]** (from our logs/repo), **[fetched]** (read on a page this run) or
**[inferred]** (my reasoning, needs a check).

## 1. What has to be compiled

- The recompiler finds 13,588 functions with 0 decode failures and generates in under a minute **[measured, docs/MKSM.md]**.
- The runner compiles in 425 unity batches of 32 functions; quick profile (`/O1 /Ob1`, 8 jobs) takes about 15 to 20
  minutes on the owner's PC, the link seconds **[measured, docs/MKSM.md]**. A player's PC with 4 cores would take
  roughly twice that, 30 to 40 minutes **[inferred]**; with 8 GB RAM and 8 jobs MSVC/clang may swap **[inferred]**.
- The game's code is 3,460 KB of MIPS in Ghidra's count; of it 2,386 KB is the game's own, 580 KB Havok, 324 KB CRI,
  81 KB Sony SDK, 88 KB libc **[docs/map/inventory.md]**. The SDK/CRI parts are replaced natively in the native port,
  so only about 2.9 MB of MIPS (game, Havok, libc) would need translating **[inferred]**, about 15 percent less work.
- The runner is 145 MB with debug info; without it, much smaller **[measured]**; the output must never be shared
  (it is derived from the game).

## 2. Which compiler can be shipped or fetched

| Option | Licence / terms | Size | Verdict |
|---|---|---|---|
| LLVM clang-cl + lld-link | Apache-2.0 with LLVM exceptions **[inferred from knowledge; the releases page fetched did not state it]**: redistributable with a notice | LLVM 23.1.5 Windows release: `.tar.zst` 264 MB, `.tar.xz` 860 MB (as the fetch reported; odd, recheck), plus an `.msi` of unknown size **[fetched, github.com/llvm/llvm-project/releases, 2026-11-03 assets]**. A trimmed copy (clang, lld, compiler headers only) is likely 60 to 120 MB **[inferred]** | Legal to bundle; needs a trimmed build and a pinned version |
| clang/lld alone | needs the MSVC/Windows SDK headers and import libs to link against | | Not enough on its own |
| MSVC Build Tools | Microsoft's redistribution page lists what may be copied with a program: the VC runtime merge modules (`Microsoft_VC143_CRT_*.msm`), `VC\redist` files unmodified, not `debug_nonredist` **[fetched, learn.microsoft.com .../2022/redistribution]**. It does **not** say the compiler, SDK headers, `kernel32.lib` or the UCRT libraries are redistributable; they are not on the list **[fetched: not stated]** | several GB | Do not bundle. Detect an installed one (vswhere, `Microsoft.VisualStudio.Setup.Configuration`) |
| Build Tools licence for end users | the post on the Build Tools licence for open-source projects could not be read (provenance refusal) **[not verified]** | | Check before suggesting the player installs it |
| zig cc (clang + bundled mingw-w64 headers/libs) | zig is MIT; mingw-w64 headers are public domain/ZPL/BSD-like **[inferred]**; the search showed no sizes | zig's Windows zip is about 80 MB **[inferred, unverified]** | The strongest candidate: one self-contained download, no Microsoft files, can target `x86_64-windows-gnu` |
| mingw-w64 GCC (winlibs) | GPL with runtime exception **[inferred]**; an 81.8 MB archive was seen on a sourceforge listing **[search result only]** | ~80 to 250 MB | Workable; GCC compile speed on the unity files unknown |

The runner is today built with MSVC flags and the project already links Windows libraries (raylib, Vulkan, miniaudio,
FFmpeg DLLs). Switching the **generated game code only** to clang or zig is a different, smaller risk than switching
the whole runner: ABI is the C++-free C-like interface of the generated functions plus `PS2Runtime`, **[inferred]**.
Mixing needs: the generated code compiled by one toolchain, the precompiled runtime (MSVC) linked as a DLL or static
lib with a C ABI boundary. Today the generated code includes runtime headers with C++ classes (std::, `PS2Runtime`),
so a C++ ABI mismatch (MSVC vs mingw) is a **blocker** unless the boundary is cut to C **[inferred, needs a design]**.
clang-cl keeps the MSVC ABI, so it is the safe choice if the runtime stays MSVC; it still needs the SDK libs.

Where would clang-cl get the SDK libs? Options: (a) require Visual Studio/Build Tools on the player's PC (large, not
what a player has); (b) ship the runtime/CRT import libs ourselves, which Microsoft's terms do not clearly allow
(see above); (c) generate import libs for system DLLs ourselves with `llvm-dlltool` or `lld-link`'s `/defArg`
from `.def` files (only names, no Microsoft files shipped) **[inferred, plausible]**, and link the CRT through the
UCRT DLL (`/MD`), whose `ucrt.lib` is also an import library, replaceable by a `.def` made from public export lists.
That is the cleanest legal path but needs a spike on Windows.

## 3. What can be precompiled

Everything that is not derived from the game: the PS2 runtime (GS, IOP, SPU2, VU1/VU0 translators, kernel), the
override module, the launcher, FFmpeg, raylib; shipped as a static lib or DLL plus headers. Only the 13,588 generated
functions and the generated stubs table must be compiled on the player's PC. The VU1 and VU0 translated programs
are generated from the ELF too (`tools/vu1gen`), so they join the install step, but they are few files.
Also consider: the generated code is the same for every PAL copy with the same ELF hash, but it may not be
distributed (derived work). A cache keyed by the ELF hash avoids a second compile after a repair or update, and lets
unchanged batches be reused when the recompiler or the runtime header changes only in part **[inferred]**.

## 4. Speed levers (all need a Windows measurement)

- Higher batch size and `/O1` or `-O1`; clang at -O1 on huge, simple functions is usually faster than MSVC /O1 **[inferred]**.
- Precompiled header of the runtime headers per batch; or a unity batch order that keeps the 425-batch count.
- Parallelism = min(cores, RAM / 1.5 GB) **[inferred]**; the launcher picks it.
- A fast first mode: keep Classic mode (the hardware-emulating runner) from a prebuilt interpreter while compiling;
  that needs the interpreter path to run the ELF without generated code, which the project has not got **[open]**.

## 5. Launcher: progress and failure recovery

Design, to build once the toolchain is chosen:
1. Steps: read disc map and ELF, hash it, run the recompiler (under a minute), compile 425 batches, link, verify.
2. Progress: the compile runs as child processes; the launcher counts finished batches (425 known up front) and shows
   percent and an estimate from the average time of the first 8 batches; cancel kills the process tree.
3. Resume: each batch writes its object file then a small marker; after a crash, power cut or cancel, the next run
   skips batches whose marker and input hash match. The link is always redone. The folder is keyed by the ELF hash
   and the recompiler/runtime versions, so an update invalidates only what changed.
4. Failure: out of disk (the object files are large; reserve and check, a 5 GB estimate **[inferred, measure]**),
   out of memory (retry the batch with one job), antivirus holding files (retry with backoff, say which folder to
   exclude), compiler crash (keep the log, offer the support report that `support_report.cpp` already redacts). Never
   leave a half-installed game: the new runner replaces the old one by a rename only after the link and a
   start-and-exit self-test succeed.
5. Disk use and clean-up: delete the objects after a successful link (keep the hash cache small), or keep them if the
   player wants fast rebuilds after updates.

## 6. Recommendation and open points

1. Spike on Windows, in this order: (a) clang-cl plus `.def`-generated import libs linking the existing runner; (b) zig
   cc if the C ABI boundary is cut. Measure time and RAM on a 4-core, 8 GB PC.
2. Decide the toolchain only after (1); until then keep Classic mode as is.
3. Check Microsoft's wording (Windows SDK licence, Build Tools licence) with a person before bundling anything of
   theirs; this run only read the VS 2022 distributable list. I am not a lawyer.
4. Not verified: sizes of a trimmed LLVM or zig on Windows, any compile times other than the owner's, the LLVM
   licence text (known, not fetched), the ABI claims.
