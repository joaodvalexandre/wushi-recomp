# Review of the native renderer (`patches/0102` and its successors), 2026-12-14, cloud

Scope: `gs_native_backend.cpp` (the producer side: `Submit`, `resolveTexture`, `transferWritten`, `noteTarget`; the window
side: `Present`, `drawOne`, `writeRect`, the HD loader), `gs_native_rules.h`, the `ps2_runtime.cpp` part. Read in the
tree with every patch to `0117` applied; no GPU, so nothing below was run against the picture. **Certain** = read in the
code or shown by a test; **inferred** = a reading of the logic that Windows has to confirm.

## What was changed (`patches/0118`, tests in `ps2_gs_tests.cpp`, 580+ tests pass on Linux)

- The three rules that need no GPU moved into `gs_native_rules.h` and are tested: `blendInput` (which input a blend
  factor takes: the dual-source alpha for As, the target's alpha for Ad, the constant for FIX; `glFactor` now only
  maps it to GL names), `storedAlpha` / `dateBit7` (the target keeps alpha / 128 in 8 bits, DATE reads bit 7 back as
  "above 254"; the test runs all 256 alphas: bit 7 read back equals the GS's bit 7 for every one), `FieldVote` (the
  field vote of a target: first picture decides, a tie is field 0, counts halved above 4096; replaces the inline code
  of `Present`, same arithmetic).
- `m_traceNow` is a `std::atomic<bool>`: `Present` wrote it under the record lock, `Submit` read it without (a data
  race, harmless in practice, diagnostics only).
- The HD pack key of a texture (`hdFor`) is built from `GSTextureHash` (tested by the tests of `0084`); nothing in it is
  specific to the native backend, so nothing was moved.

## Findings, no change made

1. **HD pictures' GL textures are never released (certain, memory).** `hdFor` keeps every picture it was asked for in
   `m_hd.images` for the life of the backend (`shared_ptr<HdImage>`), `hdTexture` makes `image.gl` once, and nothing
   deletes it: `FreeTexture` erases only `m_glHd[id]` and the texture's own GL name. So every HD picture drawn in a
   session stays in GPU memory (BC7 with mipmaps, a few MB each in a big pack) and in `m_hd.images`. The old GPU
   backend has `PS2X_HD_IDLE` and `PS2X_HD_BUDGET_MB` (`patches/0093`); this backend has none. A fix needs a design
   (an LRU on the window thread keyed by the last frame a picture was drawn in, deleting `gl` and setting it to 0 so
   `hdTexture` loads it again from `data`, which is freed after upload: the cache entry must be read again).
   Not done: the Windows side has to measure the growth first (`PS2X_HD_TRACE=1` and the GPU memory over a play
   session).
2. **A DATE draw copies the whole target (certain, speed).** `copyOfTarget` blits the entire GL target (up to
   `640*8 x 448*8` at the largest scale) before each draw with DATE, and before each draw that reads its own target
   as a texture; it is made once per draw. The health orb and similar effects issue many such draws a frame. The copy
   could be limited to the draw's scissor box (the draw cannot read outside it; a self-read texture can, so that case
   needs the texture's box as well). Inferred cost: Windows measure.
3. **Alpha above 128 saturates in the blend (certain from the code, fidelity).** The target keeps alpha / 128 in an
   unsigned 8-bit channel and the dual-source output is `c.a / 128`; both clamp to 1.0, so a source or destination
   alpha of 129 to 255 (the GS allows up to nearly 2.0 as a blend factor, `Cs * As / 128`) blends as 128. PCSX2 needs
   a shader blend for this; the native backend does not have it. Whether the game uses such alphas where it shows
   is for Windows to say (the log of `PS2X_NATIVE_TRACE=<picture>` prints `alpha` per draw).
4. **Depth in a float (certain, inferred effect).** `Vtx::z` is `z / 2^32` as a float (24-bit mantissa): the low 8
   bits of a 32-bit Z are lost, and two decals a few counts apart in front of a surface can tie or flip. A 24-bit
   (`zpsm == 1`) or 16-bit buffer is exact. If z-fighting shows in 32-bit-Z scenes, the depth attachment could hold the
   integer part split in two, or the draw could use `gl_FragDepth` from an integer vertex attribute.
5. **Memory of the targets (inferred).** A target is `fbw*64*sx` by `height*sy` RGBA8, with `sx` up to 8: 5120 x 3584
   (73 MB) for a 640x448 buffer at the largest scale, plus a depth texture per Z buffer used; with the game's 6 to 8
   buffers at 4K and `display.resolution = 2` this is about 1 GB. Worth a cap (e.g. 4x) or a warning in the log.
6. **`PS2X_NATIVE_FIELD_SHIFT` is any integer (certain, minor).** The shift is `0.25 * sy * value` lines; only 0
   and 1 mean anything (-1 is the other direction). A larger value is an experiment, not a mistake, so it was not
   clamped.

## Checked, no problem found

- **Submit versus Present.** `m_rec` is written under `m_recMutex` (`Submit`, `transferWritten`, `Reset`,
  eviction, `FreeTexture`) and swapped with `m_replay` under it in `Present`; the window thread then reads only
  `m_replay` and its own GL state. The producer-only state (`m_textures`, `m_targets`, `m_pageGen`, `m_gen`,
  `m_lastTex*`, `m_hd.images`, `m_hd.index`) is touched by the thread that calls `Submit` and the transfers only
  (the GS thread, `patches/0114`, or the VIF1 thread with `PS2X_GS_THREAD=0`); `Present` does not read it.
  `m_haveLastKey = false` in the swap makes the next draw open a new `Draw` command.
- **Present while GL is not ready.** The record is swapped out and the stale `m_replay` is cleared by the next swap:
  nothing grows.
- **The HD loader.** `HdImage::state` is the hand-over: the loader writes `w, h, levels, bc7, data` before the release
  store, the window thread reads them after the acquire load; `data` is freed and `gl` set on the window thread only,
  once. `cached` points into the cache's index, which is never resized. The job queue is under `m_hd.mutex`; the
  destructor stops and joins the loader (jobs still queued are dropped, their images freed with the map).
- **Texture eviction.** An evicted entry's ids are freed by `FreeTexture` commands in the same record, after the draws
  that used them (the commands replay in order). The cached last-texture key (`m_lastTex*`) is set from the current
  key after the eviction loop, which also never evicts the current entry, so a freed id cannot be handed out again.
  The `earlier` list is bounded by 8 per entry and freed with its entry.
- **The shared scratch texture.** `writeRect` and `copyOfTarget` both use `m_scratch`, and both keep `m_scratchW/H`
  in step with its storage (`writeRect` reallocates it to the rectangle's size, `copyOfTarget` checks the size before
  use), so a `writeRect` between two copies makes the next copy reallocate: correct, though it can reallocate each time
  an upload alternates with DATE draws. DATE and the self-read texture share one copy per draw (`copy` is memoized),
  and both want the target as it was before the draw. The scratch is attached only to `m_readFbo` / `m_drawFbo`, never
  to the `m_fbos` cache, so deleting it leaves no stale cached framebuffer.
- **GL state after `Present`.** Framebuffer, viewport, program, VAO, array buffer, unit 0's texture and the active
  unit, sampler bindings 0 and 1, colour and depth masks, depth function, blend equation, function and colour, and the
  blend, depth, cull and scissor switches are restored; raylib binds its textures at each batch and sets its own pixel
  store alignment on upload. Unit 1's 2D binding is left on the scratch texture (harmless: raylib uses unit 0).
- **Field parity.** The vote is per target and advances once per new picture (`drawGen` moved since the last time it
  was shown), so a picture shown twice or late votes once; a target only transfers write (a movie) never votes. A
  target's first picture decides its parity until the next one (a one-vote majority): at most one wrong frame.
- **Integer maths.** `pagesOfRect` adds `x + w - 1`, `bw * 64`, `base + row * perRow + col` in 32 bits from values
  bounded by the GS registers (a transfer is at most 2048 wide, `tw`/`th` are capped at 10, `fbw` at 63), then `% 512`;
  no overflow is reachable. `size_t(p + 1) * 8192 <= vramSize` guards the page hash. The scale clamp (1 to 8) bounds
  the GL sizes; the scissor and viewport are cast from floats of those.
- **The rules in the header against the GS manual.** Texture functions (MODULATE, DECAL, HIGHLIGHT, HIGHLIGHT2, with
  and without TCC, alpha included) match the manual and the shader; `displayRect` takes DW, DH, MAGH and the field
  buffer (INT and FFMD) from the right bits.

## For Windows

`scripts\build.cmd -Tests` (the new tests run there too), then a normal run with `PS2X_GS_BACKEND=native`: nothing
should look different (the changes are the trace flag and two moves of pure code). Findings 1 and 2 want
measurements: GPU memory over a long session with the HD pack (task manager's GPU memory), and the frame time in the
rooms with the health orb at `display.resolution = 2`.
