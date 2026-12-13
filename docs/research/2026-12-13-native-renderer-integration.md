# Native renderer: integration map of the PS2Recomp runtime (2026-12-13)

Read-only research of the patched working tree `PS2Recomp/ps2xRuntime` (nothing edited, built or run). Paths below are
relative to it; `file:line` is the tree as of 2026-12-13. "Decoded backend" means a backend whose `UsesRawCommands()` is
false (today only `GSCpuBackend`); "raw backend" is paraLLEl-GS (`UsesRawCommands()` true).

## 1. Backend interface and types

### 1.1 The interface (`include/runtime/gs/gs_backend.h:10-51`)

- Lifecycle: `Initialize(vram, size)` (:15) gets the 4 MiB host GS memory pointer (`PS2Memory::m_gsVRAM`, `ps2_memory.h:430`;
  nothing else reads it, grep of `getGSVRAM` finds only `ps2_runtime.cpp:977`); `Reset()` (:16).
- Raw-only hooks, default no-ops: `UsesRawCommands` (:18), `ProcessGIF` (:19), `WriteRegisterRaw` (:20),
  `ReadRegisterState` (:21), `GetReadbackCount` (:22), `VBlank` (:46).
- Decoded commands: `Submit(GSPrimitiveBatch)` (:24), `LoadClut(tex0, texclut)` (:25), `BeginTransfer(GSTransferCommand)`
  (:27), `UploadImage(data, bytes)` (:28), `ClearFramebuffer(ctx, rgba)` (:35).
- Ordering/sync: `Flush` (:30), `TextureFlush` (:31), `Sync(GSSyncReason)` (:32).
- Output: `Present(GSPresentationRequest) -> PresentationFrame` (:33), `ConsumeLocalToHostBytes` (:36).
- VRAM access: `ReadVram` (:38), `WriteVram` (:39), `SnapshotVram` (:40), `GetTransferSnapshot` (:41).
- `SetPictureSettings(samples, progressive)` (:50), default no-op, "from any thread".

### 1.2 Types (`include/runtime/gs/gs_types.h`)

- `GSVertex` (:103-118): `x,y` float in pixels (raw 12.4 value / 16, still including XYOFFSET), `z` double (an integer 0..2^32-1;
  24 bit for XYZF), `r,g,b,a` u8, `q` float, `s,t` float (ST), `u,v` u16 (UV, 14 bits, 10.4 fixed: texel = value / 16), `fog` u8.
- `GSFrameReg` (:120): `fbp` (9 bit, pages of 8 KiB = 32 blocks, `GSInternal::framePageBaseToBlock` = `fbp << 5`,
  `ps2_gs_common.h:42`), `fbw` (units of 64 pixels), `psm`, `fbmsk` (32 bit mask, set bit = keep).
- `GSZbufReg` (:128): `zbp`, `psm` (frontend stores `((v>>24)&0xF)|0x30`, so 48 Z32, 49 Z24, 50 Z16, 58 Z16S;
  `gs_frontend.cpp:1562-1568`), `zmask`.
- `GSScissorReg` (:135) x0,x1,y0,y1 (inclusive, 11 bit); `GSXYOffsetReg` (:159) `ofx,ofy` raw 12.4 (backends use `>> 4`).
- `GSTex0Reg` (:143): `tbp0` (blocks), `tbw` (64-pixel units), `psm`, `tw,th` (log2), `tcc`, `tfx`, `cbp`, `cpsm`, `csm`, `csa`, `cld`.
- `GSTexaReg` (:165): `ta0`, `aem`, `ta1`. `GSTexClutReg` (:172): `cbw,cou,cov`.
- `GSContext` (:179-193): the registers of one context (FRAME_n, SCISSOR_n, TEX0_n, XYOFFSET_n, ZBUF_n) plus raw 64-bit
  `tex1, miptbp1, miptbp2, clamp, alpha, test, fba` (decoded only by the backend: CLAMP wrap modes bits 0-3, MINU/MAXU 4/14, MINV/MAXV 24/34;
  ALPHA A/B/C/D bits 0-7 and FIX 32-39; TEST ATE 0, ATST 1-3, AREF 4-11, AFAIL 12-13, DATE 14, DATM 15, ZTE 16, ZTST 17-18; FBA bit 0).
- `GSPrimReg` (:195): `type, iip, tme, fge, abe, aa1, fst, ctxt, fix`. `GSPrimType` (:8): point, line, linestrip, triangle, tristrip, trifan, sprite.
- `GSDrawState` (:233-250): `context` (the active one, chosen by PRIM.CTXT), `prim`, `texa`, `texclut`, `pabe`, `scanmsk`,
  `dimx`, `dthe`, `colclamp` (raw), `fogR/G/B` (FOGCOL), derived `textureWidth/Height` (1 << min(tw,10), `gs_frontend.cpp:1920-1921`)
  and `linearFilter` (TEX1 MMAG or MMIN 1/4/5/6/7, `:1922-1927`; no mip levels, LOD, K, L).
- `GSPrimitiveBatch` (:252): `std::array<GSVertex,3> vertices`, `vertexCount`, `state`.
- `GSTransferCommand` (:259): `bitbltbuf (sbp,sbw,spsm,dbp,dbw,dpsm)`, `trxpos (ssax,ssay,dsax,dsay,dir)`, `trxreg (rrw,rrh)`, `direction`
  (0 host to local, 1 local to host, 2 local to local, 3 none).
- `GSTransferSnapshot` (:267): position, total/copied pixels, direction, `localToHostPendingBytes`.
- `GSPresentationRequest` (:277-295): raw `pmode, smode1, syncv, smode2, dispfb1, display1, dispfb2, display2, bgcolor`,
  `vsyncTick`, `field` (CSR bit 13), `deinterlace`, `contextFrames[2]`, and the "preferred source" hack
  (`preferredSource, preferredDestFbp, hasPreferredSource`).
- `PresentationFrame` (:297-322): CPU `pixels` (RGBA8), `width`, `height`, `displayFbp`, `sourceFbp`, `usedPreferred`,
  `deinterlaced`, field data for the weave (`fieldSequence`, `fieldParity`, `fieldBuffer`, `previousPixels/Parity/Buffer`);
  `operator bool` is false when `pixels` is empty (:318-321), so a frame without CPU pixels counts as "no frame".
- `GSSyncReason` (:324): `Finish, LocalToHost, Presentation, DebugReadback, Reset`. The frontend only issues Finish
  (`gs_frontend.cpp:1697-1703`), Presentation (:698-699), DebugReadback (:207) and Reset (:165, :1874); `LocalToHost` is never issued.

### 1.3 Which calls the frontend makes, per primitive kick

- **One batch is one primitive**, never a list: `vertexKick` (`gs_frontend.cpp:1747-1827`) needs 1 (point), 2 (line, linestrip,
  sprite) or 3 (triangle, strip, fan) vertices, calls `buildDrawBatch(needed)` (:1906) and `Submit` once (:1799) if the kick
  is a drawing kick (ADC clear: XYZ2/XYZF2, not XYZ3/XYZF3). Strip and fan keep the previous vertices
  (`m_vtxQueue` shifting, :1810-1820); `vertices[0..2]` come in kick order with no winding or culling information.
  A backend that wants batches (an OpenGL one must) has to accumulate by itself.
- **State is complete in every batch**: the full `GSDrawState` is copied each time (`buildDrawBatch`, :1906-1931):
  active context registers, PRIM (after PRMODECONT selection, :1371-1397), TEXA, TEXCLUT, PABE, DIMX, DTHE, COLCLAMP,
  SCANMSK, FOGCOL. TEX0 of the context is as of the kick, but its palette is not: the CLUT is loaded at the moment of the
  TEX0/TEX2 write (below), not at draw time.
- `LoadClut(tex0, texclut)` is called on **every** TEX0_1/TEX0_2 write and TEX2 write (`gs_frontend.cpp:1462`, `:1493`); the
  backend applies CLD itself (CPU backend: 0, 6, 7 nothing, 1 load, 2/3 load and remember CBP, 4/5 load if CBP changed;
  `gs_cpu_backend.cpp:558-593`) by reading the palette from GS memory at that moment.
- `BeginTransfer` is called at every TRXDIR write (`:1603-1617`) with a copy of BITBLTBUF/TRXPOS/TRXREG; for direction 2 (local to local)
  and 1 (local to host) the CPU backend does the whole transfer inside `BeginTransfer` (`gs_cpu_backend.cpp:1467-1482`).
- `UploadImage(data, bytes)` is called for every IMAGE-format qword run and every HWREG write (8 bytes) (`:1619-1624`, `:1830-1834`),
  the pixels in the source format, 24 bit packed as 3 bytes, 4 bit as nibbles, possibly split in any chunk size.
- `Flush()` + `Sync(Finish)` on the FINISH register (`:1697-1703`) and on reset; `Flush()` + `Sync(Presentation)` then
  `Present()` once per host latch (:698-701); `TextureFlush()` on the TEXFLUSH register (`:1634-1636`). **There is no flush per
  draw**: Flush is rare, so a deferring backend decides itself when to cut a batch (state change, upload, TEXFLUSH, readback).
- `ClearFramebuffer(ctx, rgba)` from the game-side stubs only (`GS.cpp:1281`, `:1292`, via `GS::clearFramebufferContext`
  `gs_frontend.cpp:1836-1841`); it fills the scissor rectangle of the context honoring FBMSK and FBA.
- `ConsumeLocalToHostBytes` only from the `sceGsExecStoreImage` stub (`GS.cpp:765`) after `syncVif1Worker`.
- `ReadVram`/`WriteVram` are forwarded by `GS::ReadVram/WriteVram` (`:1893-1904`) but nothing outside `src/lib/gs` and the tests calls them.
- `SnapshotVram`: `GS::snapshotVRAM` (`:198-211`, after `Sync(DebugReadback)`), used by `refreshDisplaySnapshot` for the
  `MKSM_GS_DUMP` recorder (`src/runner/trace_gs_dump.cpp:53-64`), by `setRasterBackend` when swapping backends (`:1876-1886`), and by the
  CPU backend's own `Present` (below).

## 2. Frontend and the path to the window

### 2.1 GIF packets for a decoded backend

- Entry: `GS::processGIFPacket(data, size, path)` (`gs_frontend.cpp:841`) under the recursive `m_stateMutex` (:843). The path number is
  ignored by decoded backends (one global tag/state; the raw path forwards it to `ProcessGIF`, :844-848). Fast paths
  `processNativePackedGIFPacket` (:947) and `uploadImageNative` (:1003-1021) feed the same register writes
  (callers `ps2_memory.cpp:2425`, `:2500`).
- Tag loop (:872-946): `PRE` writes PRIM; `PACKED` goes to `writeRegisterPacked` (:1093: PRIM, RGBAQ with Q from the preceding ST, ST+Q, UV, XYZF2 with ADC in bit 47 of the high word,
  XYZ2, FOG, XYZF3, XYZ3, A+D), `REGLIST` to `writeRegisterUnlocked` per 64-bit register (:1283, the big switch to :1735, odd NLOOP*NREG padded),
  `IMAGE` and the reserved FLG=3 to `processImageData` -> `UploadImage` (:1830). `m_curQ` is reset to 1.0 at each tag (:882); Q == 0 is read as 1 (:1114, :1328).
- Frontend state held outside the batches: current RGBAQ/ST/UV/FOG, `m_vtxQueue` of 6, PRIM versus PRMODE (`m_prmodecont`),
  both contexts, TEXA, TEXCLUT, BITBLTBUF/TRXPOS/TRXREG/TRXDIR, FOGCOL, PABE, DIMX, DTHE, COLCLAMP, SCANMSK.
  SIGNAL, LABEL and FINISH update `GSRegisters::siglblid`/`csr` (:1684-1735); the privileged display registers
  (DISPFB1/2, DISPLAY1/2, BGCOLOR aliases 0x59-0x5f) are stored into `GSRegisters` (:1721-1743).
- The decoded frontend does **not** write GS memory for uploads: `UploadImage` is the backend's job (the CPU backend swizzles each
  pixel into `m_vram`, `gs_cpu_backend.cpp:1484-1590`). The same for CLUT (read from `m_vram` in the backend) and transfers.
  GS memory is therefore owned by the backend; the frontend only hands it the pointer (`init`, :113-122; `setRasterBackend`, :1864-1891).
- When a decoded backend is selected, `PS2Memory::m_gifPathsStateful` stays false: VIF1 DIRECT data that continues an IMAGE packet is
  re-wrapped with an IMAGE tag (`ps2_vif1_interpreter.cpp:347-379`; `setGifPathsStateful(true)` is only called for the raw backend, `ps2_runtime.cpp:1093`).
- The "preferred display source" heuristic is frontend state: `updatePreferredDisplaySourceForDraw` (:1933-1962) watches full-screen
  alpha-blended sprites (ALPHA 0x64 with FIX 0x60/0x80, FST, CTXT 1) and records the texture as the buffer to display; it is handed to
  `Present` in the request (:508-531). A GPU backend that tracks render targets can ignore it.

### 2.2 Presentation and the field weave

- Window thread: `UploadFrame` (`ps2_runtime.cpp:462`) calls `rt->gs().latchHostPresentationFrame()` once per EE vsync tick (:475-481)
  -> `GS::latchHostPresentationFrame` (`gs_frontend.cpp:675`): builds the request under `m_stateMutex` (:688), then under
  `m_backendLifetimeMutex` only (not `m_stateMutex`) runs `Flush(); Sync(Presentation)` for decoded backends (:696-700) and `Present(request)` (:701).
  The game thread can therefore be inside `Submit` while the window thread is inside `Flush/Sync/Present`; the backend must lock internally
  (the CPU backend does, one `m_mutex` per call).
- Field weave (`GsFieldBlend`, `gs_field_blend.h`, applied at `gs_frontend.cpp:704-733`): runs on `frame.pixels` when
  `!frame.deinterlaced`, field blending is on (`setFieldBlending`) and `GsFieldBlend::applies(smode2)`; max 512 rows
  (`kMaxPresentationRows`, :708) and it can double the height (`frame.height` returned). With `fieldSequence != 0` it weaves the field with `previousPixels`
  (:717-728). A backend that returns `deinterlaced = true` skips it (:704); `deinterlace=false` in the request (set by `GS::vblank`, :767) means "show fields one by one".
- Afterwards the frame is stored in `m_hostPresentationFrame` (:744-750); `copyLatchedHostPresentationFrame` (:775-839) copies it to the caller,
  accepting packed rows (`width*4`) or the CPU backend's fixed 640-pixel stride (`kHostFrameWidth`, :15, :810-813).
- `GS::vblank` (:760-773) returns at once for a decoded backend (:765); the EE thread calls it every vertical blank
  (`src/lib/Kernel/EeScheduler.cpp:2024`).

### 2.3 From the frame to the window (`src/lib/ps2_runtime.cpp`)

- Texture: `FB_WIDTH 640`, `FB_HEIGHT 512` (:115-116); `run()` makes `frameTex` from a blank 640x512 image (:2860-2861) and sets bilinear or point
  filtering from `ps2HostSmoothScaling()` (:2865, :2986-2990).
- `UploadFrame(tex, rt, outW, outH)` (:462-610), on the **window thread** (the thread of the `run()` loop: `ThreadNaming "WindowThread"`, :2868, loop :2893-3022):
  `copyLatchedHostPresentationFrame` into `s_scratch` (:496); if there is none, keeps the last picture for a while (`ps2HostKeepsLastPicture`),
  then black (:500-519); a larger picture grows the texture (`UnloadTexture` + `LoadTextureFromImage`, up to 4096 per side, :550-560);
  the rows are copied (top-left corner) into `s_uploadBuffer` and `UpdateTexture(tex, ...)` (:585) uploads them: a full CPU round trip per presented frame.
  `PS2X_SHOT_DIR` picture shots read the same `s_scratch` (:586-606).
- Drawing: `DrawTexturePro(frameTex, srcRect{0,0,w,h}, dstRect, ...)` (:3009) in `BeginDrawing()/EndDrawing()` (:2993, :3017); `dstRect` is the 4:3 (or `m_displayAspect`) rectangle
  letter-boxed in the window (`ps2HostPictureRect`, `include/ps2_host_aspect.h:17-31`); then the debug UI (:3010) and the game's overlay
  (`ps2DrawHostOverlay`, :3014). All raylib calls (`InitWindow`, `SetTargetFPS`, `UpdateTexture`, `DrawTexturePro`, `GetScreenWidth`) are on the thread that called `PS2Runtime::initialize`/`run` (the main thread, `src/main.cpp:217`, `:229`).
- **Where a backend can hand over a GPU texture instead of pixels** (not done today; the parallel backend reads its picture back to host memory, `gs_parallel_backend.cpp:215-217`):
  1. `PresentationFrame` (`gs_types.h:297`): add a handle (for example `uint32_t glTexture`, its size, `flipY`) and make `operator bool` accept it.
  2. `GS::latchHostPresentationFrame` (`gs_frontend.cpp:741-757`) stores only `std::vector<uint8_t>`; add a latched GPU handle beside it
     plus an accessor (the `copyLatched...` call returns false for a frame without pixels).
  3. `UploadFrame` (`ps2_runtime.cpp:462-610`): when the handle is set, skip the scratch/`UpdateTexture` path and the 4096 growth; return the texture's size as `outWidth/outHeight`.
  4. `run()` (:3009): draw a raylib `Texture2D` wrapping the GL id (`Texture2D{id, w, h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8}`), with a negative source height if the texture is a framebuffer
     attachment; `SetTextureFilter` for the scaling mode.
  5. Picture shots (:586) need a `glReadPixels` fallback or are skipped for GPU frames.
  6. The backend needs the output size (window or picture rectangle) to render at window resolution: no virtual exists (SetPictureSettings carries only SSAA and progressive); add a
     `SetOutputSize(w,h)` called from the window loop (the window thread knows `picture.width/height`, :2997-3003).

## 3. CPU backend (reference semantics) `src/lib/gs/gs_cpu_backend.cpp`

Everything is done on the shared 4 MiB GS memory in the GS's swizzled layout through per-PSM read/write tables (`ps2_gs_memory.h`, `ps2_gs_psm*.h`; table set up at :453-515).
Each call takes `m_mutex` (:552, :560, ...). A GPU backend can keep this as its **CPU truth** and read textures from it.

- **Rasterization**: `DrawSprite` (:1166-1281): integer pixel rectangle from `int(v.x) - (OFX>>4)`, at least 1 pixel, scissor-clipped, colour/Z/fog from **v1**,
  texture coordinates interpolated across the rectangle at pixel centres. `DrawTriangle` (:1282-1399): bounding box clipped to the scissor, barycentric with centre sampling and 1e-4 edge epsilon, Z, colour (Gouraud only if `iip`, else v2's flat colour),
  S/T/Q or U/V interpolated, then `SampleTexture`. `DrawLine` (:1400-1466) Bresenham, `GS_PRIM_POINT` one pixel (:840-846). No GS edge rules, no AA1, no scanmsk.
- **Texturing** (`SampleTexture` :1062-1165): FST uses `u/16, v/16`, else `s/q * W, t/q * H` (`fabsQ`, :22); wrap per `CLAMP` (repeat, clamp, region clamp, region repeat, :104-123); texel read from GS memory by `tex0.psm/tbp0/tbw`
  (`ReadTextureVramUnlocked`, page cache :672); formats CT32/24/16/16S/Z*, T8/T4/T8H/T4HL/T4HH through `LookupCLUT` (:1019-1058), the CLUT held as 512 u16 filled by `LoadClut` (:595-641, CSM1 swizzle :278-283, CSM2 from TEXCLUT); `applyTexa` (:52-80) for CT16/CT24 alpha (TA0, TA1, AEM).
  Bilinear (`lerpChannel`, 4 taps at `-0.5`) when `linearFilter`; **no mipmaps, LOD or MIPTBP**.
- **Combine** (`combineTexture` :228-276): TFX MODULATE `(t*v)>>7` clamped, DECAL, HIGHLIGHT (adds Va), HIGHLIGHT2; TCC picks texture or vertex alpha.
- **Fog** (:859-868): if FGE, `c = (fog*c >> 8) + ((255-fog)*FOGCOL >> 8)` per channel.
- **Pixel pipeline** (`WritePixel` :853-1017): scissor (:856); alpha test with `ATST/AREF` and `AFAIL` (KEEP, FB_ONLY, ZB_ONLY, RGB_ONLY; :125-196); destination alpha test (DATE/DATM, :198-217); Z test ZTST 0 never, 1 always, 2 `>=`, 3 `>`
  (:918-935) read from `ZBUF` in the frame's `fbw` stride; alpha blending (`abe`, PABE skip when source alpha MSB clear, ALPHA A/B/C/D/FIX as `((A-B)*C>>7)+D`, :947-985, results clamped); FBA ORs 0x80 into alpha (:987); FBMSK (:994); RGBA32 destination alpha preserved for RGB_ONLY (:999);
  16-bit frame conversion (:1005, `Rgba8888ToRgba5551` :27); the depth write unless `zmask` (:1013). CT24 destination alpha reads as 0x80 (:907).
  Not implemented: DTHE/DIMX dithering, COLCLAMP, mip/LOD, AA1, SCANMSK, texture-coordinate precision rules, Z24/Z16 wrap quirks beyond what the PSM writer does.
- **Transfers**: `UploadImage` writes pixels one at a time into GS memory per DPSM (:1485-1601, nibble packing for T4); local to local (:1591-1630) and local to host (:1631-1700) run inside `BeginTransfer`,
  host reads served from `m_localToHostBuffer` by `ConsumeLocalToHostBytes` (:1701-1712).
- **Present** (`GSCpuBackend::Present` :1850-1863, `PresentFromLocalMemory` :1864-1984): snapshots all 4 MiB (`SnapshotVram`), runs a `thread_local` second backend on the copy, decodes PMODE (`decodePmode` :379-388: EN1, EN2, MMOD, AMOD, SLBG, ALP), SMODE2 (INT, FFMD, :396-399),
  DISPFBn (FBP, FBW, PSM, DBX/DBY origin :339-359), DISPLAYn (DW+1/(MAGH+1) by DH+1, halved in interlaced frame mode, :318-337; clamped to 640 x 512; below 64 falls back to 640x448), then copies the frame
  (`CopyFrameToHostRgba` :1772-1849, RGBA8 at a fixed 640-pixel stride, `kHostFrameWidth` :306), blends CRT1 over CRT2 or over BGCOLOR (about :1900-1940), alpha forced to 255, `applyFieldPresentation` (odd/even line doubling) in field mode (:401-415).
  It also applies the "preferred source" hack and a heuristic when buffer 0 is black (both in the `copySource` lambda of `PresentFromLocalMemory`). A native backend replaces this by sampling its own render targets for the DISPFB rectangle.

## 4. Threading

- **EE (game) thread**: `EeScheduler::run` in the std::thread created in `PS2Runtime::run` (`ps2_runtime.cpp:2871-2891`, named `GameThread`); it calls GS register stubs (`GS.cpp:118-123`, `clearFramebufferContext`), the vertical blank (`EeScheduler.cpp:2024`) and, when `PS2X_VIF1_THREAD=0`, the DMA/VIF1/VU1 paths.
- **VIF1 worker** (`Vif1Thread`, `PS2Memory::startVif1Worker`, `ps2_memory.cpp:2052-2062`, started in `PS2Runtime::initialize`, `ps2_runtime.cpp:1062-1063`): runs VIF1, GIF DMA and the VU1 programs; PATH1 (XGKICK, `vu/ps2_vu1_core.cpp:941`, `src/runner/vu1_runtime.cpp:610`), PATH2 (DIRECT) and PATH3 packets arrive in `GS::processGIFPacket` from here
  (through `GifArbiter::setProcessPacketFn`, `ps2_runtime.cpp:991-992`) or from the game thread; they are serialized by `GS::m_stateMutex` (recursive, `gs_frontend.h:191`). **So `Submit` can come from either thread**, never concurrently with another `Submit`.
  `syncVif1Worker` (`ps2_memory.cpp:2078`) makes the game thread wait for the worker before it touches GS-visible state.
- **GS thread** (`GsThread`): MKSM patch 0047, `src/lib/gs/gs_threaded_backend.cpp`. `CreateThreadedGSBackend(inner)` wraps a **raw** backend: `ProcessGIF`, `WriteRegisterRaw`, `UploadImage`, `Flush`, `TextureFlush`, `Sync`, `VBlank` are queued
  in a 64 MiB ring and run in order by the worker thread (:337-377); `Present`, `ReadRegisterState`, `GetTransferSnapshot`, `SetPictureSettings` go straight to the inner backend (:188-232); data-returning calls drain first (:194-220).
  Its decoded entry points (`Submit`, `LoadClut`, `BeginTransfer`, `ClearFramebuffer`) drain the ring and run synchronously on the caller (:126-153), and the header says it is "only for backends that take raw commands" (`gs_threaded_backend.h:10`).
  A decoded native backend therefore either runs on the caller's thread (not wrapped) or owns its own queue and render thread.
- **Window thread**: the main thread. It owns raylib's OpenGL context (raylib 5.5, `GRAPHICS_API_OPENGL_33`, 3.3 core profile: `rcore_desktop_glfw.c:1383-1396` of the fetched source, `CMakeLists.txt:79-84`): `InitWindow` is called in `PS2Runtime::initialize` (`ps2_runtime.cpp:1069`) on this thread and
  every raylib call (`UpdateTexture`, `DrawTexturePro`, rlImGui debug UI, `ps2DrawHostOverlay`, the F2 menu) runs in the `run()` loop. It calls `latchHostPresentationFrame` -> `Flush/Sync/Present` (`ps2_runtime.cpp:479`) at each new vsync tick.
  No GL, GLFW or glad symbol is used anywhere in the runtime outside raylib (grep of `src` and `include`); the runtime links raylib only, which bundles GLFW (`GetWindowHandle()` returns the `GLFWwindow*`, `rcore_desktop_glfw.c:704`) and has `rlLoadExtensions`, `rlLoadTexture`, `rlLoadFramebuffer` in `rlgl.h`.
- **IOP thread / audio thread**: independent of the GS.
- **What an OpenGL backend must respect**: (a) the context is current on the window thread only; `Submit` arrives on the EE or VIF1 thread, so GL work either is recorded into a command list and replayed on the window thread
  inside `Present` (a vsync-paced replay at 60 per second; but `ConsumeLocalToHostBytes`, `ReadVram`, `Sync(Finish)` from the EE thread would then wait on the window thread) or runs on a render thread owning a **shared** context
  (create a hidden window with `glfwCreateWindow(..., share = GetWindowHandle())` on the window thread inside the backend factory, `glfwMakeContextCurrent` on the render thread; textures are shared, FBOs and VAOs are not, so the presented texture is
  an attachment of an FBO created by the render thread and sampled by the window thread after a fence). (b) `m_backendLifetimeMutex` is held across `Present` and `SetPictureSettings`; `m_stateMutex` is held across every command from the game side. (c) The window thread calls `Flush`, `Sync`, `Present`
  while the game thread submits: internal locking is mandatory. (d) The factory runs inside `PS2Runtime::initialize` right after `InitWindow` (`ps2_runtime.cpp:1066-1103`), the right place and thread to read the GL context.

## 5. Backend selection

- Compile time: CMake cache variable `PS2X_GS_BACKEND` = `CPU` or `PARALLEL_GS`, default `PARALLEL_GS` (`CMakeLists.txt:422-436`, fatal error for other values and for non Windows/Linux-desktop PARALLEL_GS); `PARALLEL_GS` includes `cmake/ParallelGS.cmake`
  (FetchContent of parallel-gs at a pinned commit, adds `gs_parallel_backend.cpp` and `gs_png_decode.cpp` to `ps2_runtime`, links `parallel-gs`, defines `PS2X_GS_PARALLEL=1` privately, `ParallelGS.cmake:44-53`). The CPU/frontend/threaded sources are always compiled (`CMakeLists.txt:400-407`).
- Run time: only in `PS2Runtime::initialize` (`ps2_runtime.cpp:1074-1101`, inside `#ifdef PS2X_GS_PARALLEL`): the env `PS2X_GS_BACKEND` is compared with `cpu`/`CPU` only; anything else tries `CreateParallelGSBackend(m_memory.gs())`
  (`gs_parallel_backend.cpp:2139`), wraps it with `CreateThreadedGSBackend` unless `PS2X_GS_THREAD=0`, `m_gs.setRasterBackend(...)`, `m_memory.setGifPathsStateful(true)`; an exception keeps the CPU backend (:1096-1100).
  Without a selection the `GS` constructor already owns a `GSCpuBackend` (`gs_frontend.cpp:108-111`).
- The launcher/game writes `PS2X_GS_BACKEND` only through the environment (the settings table has `display.supersampling` and `display.resolution`, `src/settings_ini.h:26-27`; no row for the backend).
- To add `native`: a third value in that `if`, a new factory (for example `CreateNativeGSBackend()`), no `setGifPathsStateful(true)` (decoded commands), no `CreateThreadedGSBackend` wrapper, and a CMake source entry (an option or always compiled; it needs only raylib/GL, no Vulkan).
  Tests construct backends through `gs.setRasterBackend(...)` (`ps2xTest/src/ps2_gs_tests.cpp:5752`, `:5867`, `:6595`), which is the place for a test of the new backend's decoded contract.

## 6. HD texture replacement: what is reusable

Backend independent (standard C++, no Vulkan):
- `gs_texture_hash.h`: PCSX2-compatible texture and palette hashes from a raw GS memory image (`GSTextureHash::textureHash`, `paletteHash`, `paletteFull`, `bits`, `layoutOf`; needs xxhash). Reads the swizzled bytes directly; a backend with GS memory on the host (as the CPU backend) can call it with `m_vram` as is.
- `gs_texture_pack_index.h` (`PackIndex`, `scanFolder`, `Key` = texHash, clutHash, bits), `gs_texture_cache.h` (`Reader`, `Writer`, scene log `learn`/`read`, `fingerprint`, `pathFor`; BC7 images with mip chains, `useMemory`), `gs_texture_residency.h` (`Policy`, `chooseReleases`, env `PS2X_HD_BUDGET_MB`/`PS2X_HD_IDLE`).
- `gs_texture_replacer.h`: `Created` (the description of a texture use: TEX0, TEX1, TEXA, CLAMP, MIPTBP1/2, last-CLUT TEX0, rect, samples, longTerm), `eligibility` (skip reasons), `keyOf(vram, Created, key)`, `BlockTags` (content tags per 256-byte block, Valid/Unknown/Drawn states, `Shadow` copy of uploads), all fed by the data the caller gives.
- `gs_png_decode.cpp` (`ps2xDecodePngRgba8`, uses raylib's image loader) and `gs_texture_page_cache.h` (CPU backend's page cache).

Tied to paraLLEl-GS and **not** reusable as is:
- `ParallelGS::TextureReplacementHook` (`gs_texture_replacement_hook.h:11-34`, a hook patched into paraLLEl-GS's `gs_interface.cpp` by `cmake/ParallelGSTextureHook.cmake`; cookies are Vulkan cached-image identities, `replacement` returns `Vulkan::ImageHandle`).
- `struct TextureReplacer` (`gs_parallel_backend.cpp:491-~1420`): mixes the reusable parts above with Vulkan image creation (`upload(vulkan.device)`, `Vulkan::ImageHandle`), the worker that decodes/loads pictures (`decodeLoop`, :747-757), the GIF-stream observers (`observeGIF`, `observeRegister`, `tagWrites`, `imageStarts`, `gifOffset`, :1428-1650) and the release logic. The naming flow
  (a texture described by TEX0/CLAMP/TEXA at draw time -> `keyOf` -> `results` map -> loaded picture) can be reproduced in the native backend with `Created` filled from `GSDrawState` and `keyOf(m_vram, ...)`; the GL texture is then bound instead of the decoded GS texture,
  sampled over the whole texture (the hook's contract: the replacement is of the whole texture, no bias, CLAMP region of the whole texture).
- The UI-facing entry points `ps2xSetTextureReplacements`, `ps2xTextureReplacementsAvailable`, `ps2xTextureReplacementsScene` and their atomics are **defined in `gs_parallel_backend.cpp:112-140`** and called by the game module (`src/runner/mksm_overrides.cpp:2854`, `:5554`, `:5951`; `z_settings_menu.cpp:324`);
  a native backend (or a build without PARALLEL_GS) needs them moved to a neutral file or re-defined.
- The environment surface (`PS2X_HD_TEXTURES`, `PS2X_HD_CACHE`, `PS2X_HD_CACHE_MEMORY`, `PS2X_HD_TRACE`, `PS2X_HD_SOLID`, `PS2X_HD_BUDGET_MB`, `PS2X_HD_IDLE`) is read in `TextureReplacer::open` (`gs_parallel_backend.cpp:711-767`).

## 7. Anything that assumes paraLLEl-GS

- `GS::vblank` (`gs_frontend.cpp:760-773`) and the whole `fieldSequence/previousPixels` weave (:717-728) exist only for the raw backend; for a decoded backend `vblank` returns and the weave runs on one latched frame per host tick (:714).
- `SetPictureSettings` (`gs_frontend.cpp:1856-1862`): the game's `display.supersampling` and `display.resolution` rows reach it through `mksm_live::applyPicture` (`src/runner/mksm_overrides.cpp:6040-6046`); a backend that does not override it ignores them (the native one needs its own resolution rule).
  `setFieldBlending(false)` for `display.deinterlace` (`:2656`, `:6014`) is frontend-side and works for every backend.
- `ReadRegisterState` is called by `getDebugSnapshot` only for a raw backend (`gs_frontend.cpp:263-264`); a decoded backend gets register state from the frontend's own copy (`:226-260`), so the debug panel (`ps2_debug_panel.cpp:1519`, `:1588`) works unchanged.
- `SnapshotVram`/`lockDisplaySnapshot` (`MKSM_GS_DUMP` recorder, `trace_gs_dump.cpp:53-64`) work with any backend that can return its 4 MiB GS memory; a GPU backend that keeps render targets on the GPU must read them back and fold them into the image first.
- `UsesRawCommands` selects the packet path in `processGIFPacket`, `processNativePackedGIFPacket`, `writeRegisterUnlocked` (:1285), `latchHostPresentationFrame` (:696), `vblank` (:765), `getDebugSnapshot` (:263), and `m_gifPathsStateful` (`ps2_runtime.cpp:1093`).
- `kMaxPresentationRows = 512` and the 640x512 host texture (`ps2_runtime.cpp:115-116`) are CPU-backend assumptions; the raw backend already bypasses them with larger packed pictures (texture growth `:550-560`).
- The frame counter (`ps2_frame_counter::noteVBlank`, `EeScheduler.cpp:2029`) and the window pacing (`ps2HostPaceToGame`, `ps2_runtime.cpp:2915-2937`) work from the EE vsync tick, not from the backend.
- `GS::reset` (`:123-189`) sets both contexts' FBW to 10 and scissor 0..639 x 0..447 (:184-188), the defaults a backend must be ready for (render-target sizes come from the registers, not from fixed 640x448).

## Integration plan (minimal, in order)

1. `include/runtime/gs/gs_types.h`: extend `PresentationFrame` with an optional GPU image (handle, size, flip flag, a `gpu` bool) and make `operator bool` true for it; add nothing to the other structs.
2. `include/runtime/gs/gs_backend.h`: add `virtual void SetOutputSize(uint32_t w, uint32_t h) {}` (window picture rectangle, called from the window thread); no other virtual changes.
3. `src/lib/gs/gs_native_backend.cpp` + `include/runtime/gs/gs_native_backend.h` (new): `class GSNativeBackend final : public GSRasterBackend`, `UsesRawCommands() == false`.
   - Keep the 4 MiB GS memory on the host exactly as `GSCpuBackend` does (reuse its swizzle tables, `UploadImage`, local-to-local/local-to-host transfers, CLUT table, `ConsumeLocalToHostBytes`, `SnapshotVram`, `GetTransferSnapshot`) so uploads, CLUT and transfers stay bit-exact and `keyOf` works on it.
   - `Submit`: accumulate primitives into a vertex buffer with their state; cut the batch on a change of the relevant state (FRAME, ZBUF, TEX0/CLAMP/TEX1, ALPHA, TEST, PRIM bits, scissor, XYOFFSET), on `UploadImage`/`BeginTransfer`/`TextureFlush`/`Flush`/`Sync`/readback.
   - Render targets: draw into GPU textures keyed by (FBP, FBW, PSM) at window resolution (scale factor), Z in a float/uint depth attachment per ZBUF; a texture read from a region that a render target covers must be satisfied from the target (render-to-texture, the display copy sprites), other textures from the host GS memory decoded to GL textures
     (cached by TEX0/TBP/CLUT hash, invalidated by uploads and TEXFLUSH). Anything that cannot be sampled (a host read of a target's region, `ReadVram`, `SnapshotVram`, local-to-host) forces a readback of the target into the host GS memory.
   - Shader: the PS2 pipeline from section 3 (STQ and UV, modulate/decal/highlight, fog, alpha test with AFAIL, blend equation A/B/C/D, FBMSK, FBA, PABE, DATE); depth via a fragment shader compare for exact Z32 where needed.
   - Thread model: own render thread with a shared GL context (section 4) and an internal command queue (the EE/VIF1 threads only queue); `Present` fences and returns the GPU image of the DISPFB area (PMODE/SMODE2/DISPLAY decode copied from `gs_cpu_backend.cpp:318-399`), `deinterlaced = true`.
4. `src/lib/gs/gs_texture_replacements_api.cpp` (new): move the three `ps2x...Replacement...` functions and their atomics out of `gs_parallel_backend.cpp:112-140` so both backends and the game module link without Vulkan; optional: a native-backend adapter of the reusable parts of section 6 (HD pictures as GL textures).
5. `src/lib/gs/gs_frontend.cpp`: in `latchHostPresentationFrame` store the GPU handle with the latched frame (:741-757), skip `GsFieldBlend` for it (already skipped when `deinterlaced`, :704); add `GS::latchedGpuFrame()`; nothing else changes, `Submit` etc. already work.
6. `src/lib/ps2_runtime.cpp`: `UploadFrame` (:462-610) and `run()` (:2993-3012): use the GPU image directly (no `UpdateTexture`), call `SetOutputSize` each frame from the picture rectangle (:2997-3003), release the texture at exit (:3036); and the backend selection (:1074-1101): accept `PS2X_GS_BACKEND=native`, create it after `InitWindow`, do **not** call `CreateThreadedGSBackend` or `setGifPathsStateful(true)`; keep the CPU backend as the fallback when GL setup fails.
7. `CMakeLists.txt` (:400-407 list, :422-436 option): add the new source (and a `NATIVE` value of `PS2X_GS_BACKEND` if it should be buildable alone; a build with `PARALLEL_GS` can keep the old default and add the file unconditionally); define the GL loader dependency (raylib's bundled GLFW include path, or glad).
8. `ps2xTest/src/ps2_gs_tests.cpp`: a decoded-contract test (batch accumulation, state cut points, CLUT-at-TEX0, upload then draw) with the GL part behind an interface so it runs headless; game-side settings (`src/settings_ini.h` row for the backend, `display.*` mapping to `SetPictureSettings`/`SetOutputSize`) only afterwards.
