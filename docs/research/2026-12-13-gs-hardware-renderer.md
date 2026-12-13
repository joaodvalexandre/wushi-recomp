# Drawing the PS2 GS on a modern GPU: what it takes (research, 2026-12-13)

Read-only research for stage A of `docs/research/2026-12-13-native-renderer-design.md` (native GS renderer, 1x and 2x
of the window). Nothing was changed in the repository; no PCSX2 text is copied.

## 0. Sources and confidence

- **Every fetch of PCSX2's code failed.** WebFetch refused `raw.githubusercontent.com/PCSX2/pcsx2/master/pcsx2/GS/Renderers/HW/GSRendererHW.cpp`
  and the `github.com/.../blob/...` and repository pages with `PROVENANCE_REQUIRED` ("URL not in provenance set"). So
  GSRendererHW.cpp, GSTextureCache.cpp, GSHwHack.cpp, GSState.cpp and the shaders were **not read**. No other route was
  tried (rules of the task). Every PCSX2 statement below is from knowledge: file and function names are the ones I
  remember and may have moved in 2026 versions; check them before relying on a name.
- Marks: **(H)** read in this repository's docs/code (the census, the integration map, the map note); **(M)** from
  knowledge of the GS manual or of PCSX2, fairly sure; **(L)** guess or half-remembered.
- Rank column: **A** the game needs it on every 3D or menu frame (census), **B** common, **C** seen rarely, **D** not
  seen in the census, build later or never. Census = design doc, "What the game asks of the GS" (H).
- Reference oracle (H): paraLLEl-GS is already in the tree and draws the same GIF data, so each feature can be
  checked at 1x against it (`PS2X_SHOT_DIR`, `MKSM_GS_DUMP`) without PCSX2.

## 1. How PCSX2's hardware renderer is organised (M)

- `GSState.cpp` (software side shared by all renderers): `GIFRegHandler*` per register, vertex queue and kick
  (`GSState::VertexKick`, `ADC` skip, strip/fan queue), `GSState::Flush` (draw the accumulated vertices), transfers
  (`GIFRegHandlerTRXDIR`, `Write`, `Move`, `Read`), CLUT load on TEX0 writes (`GSClut` in `GSLocalMemory.cpp/GSClut.cpp`),
  `GSLocalMemory` = 4 MiB GS memory with the swizzle tables. In this repo the equivalent is
  `gs_frontend.cpp` (H): one `GSPrimitiveBatch` per primitive with full state.
- `GSRendererHW::Draw()` is one long function. In order (M): bail out on masked frame and Z; update the vertex trace
  (`GSVertexTrace::Update`: bounding box, primitive class, min/max of colour and alpha, whether Z is constant, whether
  UV spans match XY spans = "1:1 copy", filter decision); look up the source texture and the destination target
  (`GSTextureCache::LookupSource`, `LookupTarget`); apply per-game hacks (`GSHwHack.cpp`: `OI_*` skip-draw and
  special-case, `CU_*` after-lookup fix-ups, `GSC_*` per-CRC hacks; none fit MKSM, skip all); decide
  texture shuffle / channel shuffle; fill the pipeline description (`EmulateBlending`, `EmulateZbuffer`, `EmulateATST`,
  `EmulateTextureSampler`, `EmulateChannelShuffle`, `EmulateTextureShuffleAndFbmask`); choose the barrier mode for
  shader blending (`GetPrimitiveOverlap`); `SetupIA` (vertex expansion of sprites, lines, points); `DrawPrims`;
  then mark the target dirty-written and the memory pages it covers (`GSTextureCache::Target::m_valid`, dirty rects).
- Shaders (M): one uber-pixel-shader per backend (`tfx.glsl` for GL, `tfx.fx` for D3D, `tfx.glsl` for Vulkan with
  specialisation/defines) driven by a key struct (`PSSelector`: tfx, tcc, fst, fmt, aem, pal, wms/wmt, adjs/adjt,
  ltf, fog, date, atst, afail, fba, dither, blend a/b/c/d, colclip, pabe, fbmask, ...), plus small convert shaders
  (`convert.glsl`: `ps_copy`, depth to colour and back, palette conversion, shuffle, `ps_datm*`, interlace/present
  filters). The vertex shader (`tfx_vs`) does the XY to clip transform with scale, XYOFFSET and half-pixel terms, Z
  scaling, and, for sprites, expansion with geometry shader or a vertex-id expand.

## 2. (a) Feature table

Colour/texture pipeline per pixel, in GS order: rasterise, texture fetch (sample, clamp, palette) -> texture function
-> fog -> alpha test -> (DATE, depth test) -> blend -> COLCLAMP -> dither -> FBA -> frame mask -> write.

| # | GS feature | PCSX2 (file, function) | GPU mapping | Upscaling note | MKSM rank | Conf |
|---|---|---|---|---|---|---|
| 1 | Primitives: triangle, strip, fan, sprite (axis aligned rectangle from 2 vertices, flat, colour/Z of the 2nd), line, point | GSState `VertexKick`; GSRendererHW `SetupIA`, `ConvertSpriteTextureShuffle`; vertex shader | Triangles: indexed lists (decompose strips/fans). Sprite: 2 triangles from a vertex-id expand or a geometry shader, colour, Z, fog from vertex 2, UV linear between the 2. Lines/points: quads of 1 px * scale (low use) | A sprite edge lies on pixel boundaries only when coordinates are integer; see 3.1 (half pixel). Lines and points need width = scale | A (strip 92k, sprite 11k, triangle in menu, fans); lines/points D | M |
| 2 | Shading: IIP Gouraud vs flat; kick vertex = last | `GSVertexHW` colour + flat flag; VS `iip` | Gouraud colour `noperspective`; flat copies the last-kicked vertex colour into all 3 (do it in the CPU when making triangles: with batches of one primitive in kick order (H) the last of the three is the kick vertex for strip and fan too) | none | A | M |
| 3 | Interpolation: colour, UV, fog affine in screen space; ST/Q perspective | tfx shader (`ST/Q` varying divided in fragment) | UV (FST) and colour `noperspective`; for STQ send s,t,q (q interpolated linearly) and divide per pixel, or send s/q after division per pixel in the fragment shader | Same | A | M |
| 4 | Texture formats CT32, CT24, CT16, CT16S, T8, T4, T8H, T4HL, T4HH, Z-formats as textures | `GSLocalMemory::ReadTexture*` (`ReadTexture32/24/16/8/4/8H/4HL/4HH`, `GSTextureCache::Source::Update`, `m_palette_map`, `ps_convert_*` shaders) | Decode from the CPU shadow of GS memory to RGBA8 (or R8 indices + palette in a 256x1 texture, palette applied in shader). CPU-decode to RGBA8 is simpler and what the design says; the cost is that bilinear after palette lookup comes for free (correct) and one decode per (texture, palette) pair. PCSX2 uses indices on the GPU to share one 8-bit texture across palettes and does manual 4-tap bilinear in the shader for palettes | Decode once at native size; upscaling does not touch textures except HD packs | A: T8 73k, T4 20k, CT32 5.4k. T8H/T4HL/T4HH: the game's own record knows PSM 0x1B, 0x24, 0x2C (H, map note 1.2) but the census saw none; keep a decoder slot | M, H for census |
| 5 | Swizzle layouts | `GSLocalMemory` tables (`blockTable32`, `columnTable32`, `pageOffset*`) | CPU decode: page 8 KiB, 32 blocks 256 B; CT32 page 64x32 px, CT16 64x64, T8 128x64, T4 128x128. 24-bit: 3 bytes in a 32-bit word | -- | A | M |
| 6 | Pre-swizzled "upload T8/T4 as CT32 of half the size" | not special in PCSX2 (it decodes from memory by the TEX0 format) | **Fine for the CPU shadow design**: the transfer writes words by CT32 rules, the texture read applies T8/T4 rules to the same words. This is why decoding from the shadow (not from the asset) is robust. The repo's map note shows the game does this by P2N flag bit 3 (H) | a render target at the same address in a different format must be dropped (see 4) | A | H |
| 7 | CLUT: CBP, CPSM (CT32/CT16/CT16S), CSM1 (swizzled 16x16 for 8-bit, entry reorder bits 3-4) / CSM2 (linear, TEXCLUT), CSA (4-bit offset), CLD load control 0..5, entry count 256 or 16 | `GSClut::Write`, `GSClut::Read32`, `GIFRegHandlerTEX0/TEX2`, `GSTextureCache::Palette` | Snapshot the 256 (or 16) entries **at the TEX0/TEX2 write (H: `LoadClut`)** because the CLUT may change before the draw; key the texture cache on the palette hash. CT16 palette: 5551 expand, alpha from TEXA (TA0/TA1/AEM). Apply CLD rules (load only when CBP/CSA changed for CLD 4/5) | -- | A (every T8/T4 draw) | M |
| 8 | CLUT written by draws (a palette rendered on the GPU) | `UserHacks_CPUCLUTRender`, `GPUTargetCLUTMode`, `GSTextureCache::Read` | Not needed unless a dump shows a draw into CLUT pages. The map note says the game loads some CLUTs with `sceGsExecLoadImage` (H): CPU path | -- | D | M |
| 9 | TEXA (TA0, TA1, AEM): alpha of CT24/CT16 texels | tfx `PS_AEM`, `ta` constants | CT24: alpha = TA0; CT16: bit15 ? TA1 : TA0; AEM: texel RGB 0 gets alpha 0. CT32 and CLUT CT32 alpha is as stored (0x80 = 1.0) | -- | C (CT16/CT24 not in census) | M |
| 10 | TEX0 size TW/TH (log2, up to 1024) and TBW stride | `GSTextureCache::LookupSource`, `GetTextureMinMax` (used rectangle) | Decode `1<<TW` x `1<<TH` (or only the rectangle the UVs touch: PCSX2 does the latter for big textures; `UserHacks_estimate_texture_region`) | -- | A | M |
| 11 | Wrap modes CLAMP.WMS/WMT: repeat, clamp, region clamp, region repeat (MINU/MAXU, MINV/MAXV) | tfx `clamp_wrap_uv`, `PS_WMS/PS_WMT`, `PS_ADJS/ADJT`; sampler address mode when texture = target region | Repeat/clamp: sampler REPEAT/CLAMP_TO_EDGE when the texture is the full power-of-two size. Region modes: fragment shader arithmetic on texel coordinates (`(u & min) | max` for region repeat; clamp to [min,max]). With bilinear, the edge taps must wrap/clamp the same way, so do the wrap in the shader before sampling when region modes are used (4 taps) | Do the wrap in texel units before normalising: independent of scale | A repeat/clamp; B region (not seen: census says so) | M |
| 12 | TEX1: MMAG/MMIN (nearest, linear, mip modes), LCM, MXL, L, K; MIPTBP1/2 | `GSRendererHW::EmulateTextureSampler` (`ltf`, LOD), `hw_mipmap` option, `GSTextureCache::Source` mip levels, `PS_AUTOMATIC_LOD`, `PS_MANUAL_LOD`, trilinear hack | Bilinear = sampler LINEAR (PS2 bilinear is the usual 2x2 around uv-0.5 texel: same as GPU). Mip levels: upload each level from MIPTBP, LOD in the shader: `lod = L-scaled log2 of 1/Q * ... + K` for STQ (LCM 0), constant K for LCM 1; "MIP_L/MIP_K" keywords are in the game's materials (H, map note 0), so some textures are mipmapped. GS mip uses a trilinear *off* (nearest level) by default modes; PCSX2 does not blend levels unless the trilinear option | At 2x the LOD should be adjusted (+1 bias) so the same level is chosen as at native scale when drawing a texture at 2x size, or keep native LOD: PCSX2 keeps the GS LOD (screen-size relative changes are ignored) | B (mips exist in the game; census did not count) | M, L for lod formula |
| 13 | FST vs STQ | `PS_FST`, VS passes UV or STQ | FST: UV 12.4 texel units / texture size. STQ: s/q * size | -- | A (both: sprites FST, models STQ, L) | M |
| 14 | Texture functions modulate / decal / highlight / highlight2 and TCC | tfx `tfx()` / `ps_tfx` (`PS_TFX`, `PS_TCC`) | modulate: C=clamp(Ct*Cv*255/128), A = TCC ? At*Av*255/128 clamped : Av. decal: C=Ct, A = TCC ? At : Av. highlight (2): C=clamp(Ct*Cv*255/128 + Av), A = TCC ? clamp(At+Av) : Av. highlight2 (3): same C, A = TCC ? At : Av. Colours are 0..255 with 0x80 = 1.0: vertex colour up to 2x brightens. Without TME the vertex colour is the pixel colour | -- | A: tfx0, tfx3 23k, tfx1 (post) | M |
| 15 | Alpha scale: 0x80 = 1.0 | blend tables in `GSDevice` (`m_blendMap`), `EmulateBlending`, `PS_BLEND_*`, `BLEND_*` flags | Keep render-target alpha as the raw byte (exact for FBA, FBMSK, Ad, AFAIL) and scale in shaders by 255/128; **fixed-function factors cannot exceed 1.0**, so a source alpha above 0x80 (up to 1.99) needs shader blending or is clamped. The design's "alpha stored raw/128" makes fixed-function Ad right for Ad <= 0x80, but loses alpha above 0x80 (UNORM8 clamps at raw 0x80 = 1.0 -> 255... and raw 0xFF is clipped). Decide by measuring the alpha values the game writes (run a counter on the dump) | -- | A | M |
| 16 | Alpha blend (A-B)*C+D, A,B,D in {Cs, Cd, 0}, C in {As, Ad, FIX} | `GSRendererHW::EmulateBlending`, `GSDevice::m_blendMap` (table indexed by the ALPHA code: op, src factor, dst factor, flags), blend mix modes `BLEND_MIX1/2/3`, `BLEND_ACCU`, `BLEND_NO_REC`, `BLEND_C_CLR*`, option "blending accuracy" (minimum..maximum) | Cases of the census (H) all fixed-function: (Cs-Cd)*As+Cd = SRC_ALPHA, INV_SRC_ALPHA (As scaled so 0x80 = 1: output alpha of the shader = As*255/128 clamped); (Cs-Cd)*FIX+Cd = CONSTANT_ALPHA / blend constant, INV; (Cs-0)*Ad+Cd = DST_ALPHA, ONE (needs the target alpha at scale 1.0 = 0x80); (0-0)*FIX+Cd = ZERO, ONE with constant; (Cs-0)*FIX+Cd, (Cs-0)*FIX+0 = CONSTANT, ZERO; (0-Cs)*FIX+Cd = REVERSE_SUBTRACT; (Cs-Cd)*FIX+0 = needs Cs*FIX - Cd*FIX: SRC factor FIX and DST factor FIX with SUBTRACT; (Cs-0)*As+Cd. Needs shader blending (copy/barrier): (Cs-Cd)*C+D with D=0 and C=As or Ad unless factor tricks; any case where A!=B with both Cs and Cd and D!=Cd (PCSX2 BLEND_MIX), C>1 (alpha above 0x80), COLCLAMP=0 wrap, PABE | Blending is per pixel: scale-independent. Shader blending needs the destination at the pixel: GL texture barrier (4.5), Vulkan feedback loop or a copy | A (9 forms in census); shader-blend cases: none in census (D) | M (H for the forms) |
| 17 | Alpha test ATE, ATST (never always less lequal equal gequal greater notequal), AREF | `EmulateATST`, `PS_ATST`, `PS_AFAIL` | Fragment `discard` on the source alpha after the texture function (alpha 0..255 compared to AREF; 0x80 = 1.0 does not matter, compare bytes) | -- | A: gequal, greater, never | M |
| 18 | AFAIL: KEEP, FB_ONLY (write colour and alpha, not Z), ZB_ONLY (Z only), RGB_ONLY (RGB only, no A, no Z) | `EmulateATST` + `GSRendererHW::Draw` afail handling (`m_conf.ps.afail`, depth write off / colour mask switch, in some modes a second draw) | Two draws: pass 1 = passing pixels (discard the failing), full writes; pass 2 = failing pixels only (inverted test), colour mask RGB or RGBA, depth write off (RGB_ONLY: colour mask RGB; FB_ONLY: mask none, Z off; ZB_ONLY: colour mask none, Z on). Order: depth test still applies in both. Skipping pass 2 when vertex-trace says all alpha pass (min alpha >= AREF and a texture without alpha < AREF) is the main saving | Same | A: **`gequal 0x80 fail rgb` 23k** (H) | M |
| 19 | Depth: ZBUF (ZBP, PSM Z32/Z24/Z16/Z16S, ZMSK), TEST ZTE/ZTST (never always gequal greater) | `EmulateZbuffer`, `GSDevice` depth state, depth texture `D32F/D32S8`, VS Z scaling, `PS_ZCLAMP`, `PS_ZFLOOR`, `DisableDepthSupport` | D32F (or D24S8, but D32F exact for 24-bit): `z / 2^24` for Z24 in the vertex shader, clip control zero-to-one (GL 4.5 `glClipControl`) or `z*2-1`; test GEQUAL/GREATER as GL_GEQUAL/GL_GREATER; ZMSK = depth mask; ZTE=0 = ALWAYS. Z beyond the format (>0xFFFFFF) clamp. Sprites use the 2nd vertex Z. GS interpolates Z as integer: GPU float interpolation differs by 1 ulp; z-fighting between coplanar GS decals is where it shows | At 2x the depth buffer is 2x; a scratch Z that is also a colour source (4.3) needs the conversion pass | A (Z24, gequal, greater, always, writes on and off) | M |
| 20 | Fog: FGE, FOGCOL, vertex F (XYZF2) | tfx `fog_blend`, VS passes `Fog` varying | After the texture function: `C = (F*C + (255-F)*FOGCOL) / 256`, F interpolated affine (noperspective). Alpha untouched | -- | A (fog 20k) | M |
| 21 | Dither DTHE + DIMX 4x4 | `PS_DITHER`, `dither_matrix` | Only matters when the target is CT16 (5 bits per channel): add the matrix before truncation. On CT32 targets the GS does not visibly dither | None at 32 bits | D (no 16-bit targets seen) | M |
| 22 | COLCLAMP | `PS_COLCLIP`, `EmulateBlending` colclip modes, HDR 16-bit target (`ps.hdr`) | 1: clamp blend result to 0..255 (the GPU does it for UNORM8). 0: wrap modulo 256: needs shader blending and a mask, PCSX2 only in high blending accuracy with an RGBA16F-style intermediate. Texture function output is always clamped | -- | D (assume clamp; log if COLCLAMP=0 appears) | M |
| 23 | FBA (force alpha MSB) | `PS_FBA` | In the shader: `a |= 0x80` of the written alpha (CT32: alpha byte bit 7; CT16: A bit) | -- | D | M |
| 24 | PABE (blend only if As MSB) | `PS_PABE`, dual-source trick in `EmulateBlending` | Shader: if As < 0x80 output blend factors (1,0); needs dual-source blending or shader blend | -- | D | M |
| 25 | FRAME FBMSK (per-bit write mask of the 32-bit word) | `PS_FBMASK`, `EmulateTextureShuffleAndFbmask`, `GSDevice` colour mask | Byte-aligned masks = glColorMask (FF000000 = no alpha write: **free** (H census)). **7F000000** = only alpha bit 7 written: not a colour mask; if alpha only ever holds 0 or 0x80, writing `(As & 0x80) ? 1.0 : 0.0` with a mask-free alpha is equal; if it holds other values, a read-modify-write is needed (shader blend). Check on the dump what the alpha channel holds | -- | A (FF000000, 7F000000) | M |
| 26 | SCISSOR, 11-bit inclusive, per context | `GSState::GIFRegHandlerSCISSOR`, `GSRendererHW` scissor clamp to target | `glScissor` in target pixels * scale; intersect with the target; field mode: Y*2 | Scissor edges are on source pixels: x0*scale .. (x1+1)*scale | A | M |
| 27 | XYOFFSET (12.4, per context) and PRIM coordinate window | VS `vertex_scale/offset`, `GSVector4 ofxy` | Subtract OFX/OFY (in 1/16 px), divide by 16, scale to clip space. The pixel-centre convention (see 3.1) | Half pixel, see 3.1 | A | M |
| 28 | PRMODE vs PRIM (PRMODECONT), two contexts, CTXT | `GIFRegHandlerPRIM`, `m_env.PRMODECONT` | Done in the frontend already (H, `gs_frontend.cpp:1371-1397`) | -- | A | H |
| 29 | Frame formats of the target: CT32, CT24, CT16, CT16S | `GSTextureCache::Target` with `m_type` (RenderTarget/DepthStencil), `ps_convert_rgba8_16bits` | Keep one RGBA8 texture per target; CT16 targets would need 5-5-5-1 emulation (dither, quantise): census saw none | -- | CT32 A; CT16 D | M |
| 30 | DATE / DATM (destination alpha test) | `DestinationAlphaMode` {Off, Stencil, StencilOne, PrimIDTracking, Full}, `m_conf.destination_alpha` | Stencil trick (clear stencil by Ad MSB then test) or a shader read; only needed when TEST.DATE is set | -- | D | M |
| 31 | Field rendering, FFMD, display circuits, DISPFB, MAGH/V, interlace | `GSRenderer::VSync`, `GSDevice::Interlace` (weave, bob, blend, adaptive), `m_regs->SMODE2` | The design's rule (H): draw each field at full height (Y doubled, the 0.5-line offset removed) and present directly; no weave. PCSX2 draws the field at native scale and weaves/bobs when presenting; its deinterlace modes are the reference for a later "Weave" option | Field height * 2 * scale | A | H |
| 32 | AA1 (edge AA by coverage alpha) | ignored (treated as off, approximations) | Ignore | -- | D | L |
| 33 | Local transfers: host->local, local->host, local->local; TRXPOS, TRXREG, BITBLTBUF | `GSState::Write/Read/Move`, `GSTextureCache::InvalidateVideoMem`, `InvalidateLocalMem`, `Read` | Host->local: update the CPU shadow (swizzle by DPSM), mark covered pages dirty (invalidate cached textures, update target rects: 4). Local->host: read back the target to the shadow (`glGetTexImage` + swizzle) first. Local->local: copy in the shadow, and between targets as a texture copy | -- | A (uploads), local-to-host rare (H integration 1.3: `LocalToHost` never issued) | M |
| 34 | Depth/colour reinterpretation (channel shuffles, texture shuffles) | `EmulateChannelShuffle`, `EmulateTextureShuffleAndFbmask`, `ConvertSpriteTextureShuffle`, shaders `ps_convert_*`, `ps_shuffle` | Only when a draw reads format X and writes format Y at once. MKSM needs just "depth read as colour" (4.3); a dump of the post-effect batches must show the psm pairs (FRAME psm / TEX0 psm) to know | -- | C (post effects: depth as colour) | M |

### 2.1 What the first-order ranking says

A (every frame): triangle/strip/sprite, T8/T4 palette decode with CLUT snapshot, modulate/highlight2/decal, alpha
blend (9 forms, all fixed-function), alpha test with AFAIL RGB_ONLY, Z24 gequal/greater/always with write masks,
fog, frame masks FF000000/7F000000, scissor/XYOFFSET, render targets as textures, uploads. B: STQ/FST perspective,
mipmaps (MIP_L/MIP_K in materials), region wrap, texture size variety. C: depth as colour, CT16/CT24 texture alpha
(TEXA), local-to-host. D: dither, PABE, FBA, DATE, AA1, CT16 targets, COLCLAMP=0, line/point.

## 3. (b) Upscaling problems and PCSX2's fixes

All (M) unless said. The root: the GS draws on a pixel grid with texel and pixel centres aligned by construction;
a target at scale S samples the same source texels at finer positions, so any rounding the PS2 hid becomes visible.

### 3.1 Half-pixel and rasterisation convention
- GS vertex coordinates are in pixels with 4 fractional bits and the pixel centre on integer coordinates (L: verify
  against paraLLEl-GS at 1x, which has the exact GS rule). A GPU puts the centre at +0.5. So the VS needs a constant
  offset; the exact value is the first thing to calibrate against paraLLEl-GS output: draw a lattice of sprites at
  integer and half-integer coordinates and compare.
- `UserHacks_HalfPixelOffset` (modes off, normal, special, special aggressive, native, native with texture offset):
  `GSRendererHW` adds a per-draw offset (in destination pixels scaled) that moves vertices (and in the "special"
  modes the texture coordinates of sprites) by up to a half-pixel * (scale-1). It cures one-pixel-wide shifts and
  halos in effects that draw full-screen sprites of a blurred copy. For a 1:1 pipeline (scale S, vertices * S) the
  natural choice is "native": scale vertices by S, no fudge, and treat every sprite as covering whole pixels.
- Top-left fill rule: GS and GPU both use one; at 12.4 snapped vertices the differences are on exact-edge pixels
  only (L).

### 3.2 Sprites and texture rounding
- **Sprite UV interpolation**: for a sprite the GS maps UV linearly between the two vertices at the pixel centre
  (u0 + (x+0.5-x0)*du/dx). At scale S the centre fractions differ; a 1:1 copy gets UV values off by (S-1)/(2S)
  texel, so a nearest sampler picks the wrong texel near edges and bilinear blends neighbours.
- **Round sprite (`UserHacks_round_sprite_offset`, off / half / full)**: round UVs of sprite draws to the nearest
  texel edge (half for 2D sprites with 1:1 or integer-ratio scaling, full for any) so edges do not bleed. Needed for
  menus and fonts at 2x (our 2D layer: the game's font and Flash shapes are sprites or textured triangles (H)).
- **Align sprite (`UserHacks_align_sprite_X`)**: fixes vertical lines in a full-screen sprite drawn as columns:
  aligns the sprite's left/right edge to the texel grid by adjusting the vertex X by a fraction when the draw is a
  64-pixel-wide strip. The PS2 SDK's full-frame copies often come as 32 or 64 px strips (L for this game: check
  `ScreenCopy` draws in a dump).
- **Merge sprite (`UserHacks_merge_pp_sprite`, `GSRendererHW::MergeSprite`)**: merges consecutive sprites that are
  edge-adjacent with the same texture state into a single larger sprite; removes seams between strips and cuts draw
  count. Seams happen because each strip rounds its UV edge separately.
- **Force even sprite position (`UserHacks_ForceEvenSpritePosition`)**: moves odd sprite coordinates for a few games.
  Not relevant.
- **Texture offset (`UserHacks_TCOffsetX/Y`)**: adds a constant in texel units (scaled by 1000 in the option) to the
  UV of every draw; a manual patch for a game whose effect looks shifted at 2x. Not needed if the half-pixel rule is
  right.
- **Bilinear upscale (`UserHacks_BilinearHack`/"Texture filtering: Bilinear (PS2)" vs "Bilinear (Forced)" / "Nearest";
  `GSVertexTrace` filter classification)**: if the sprite's UV span equals its XY span (1:1 copy) a GS bilinear fetch
  at pixel centres equals nearest; at scale S it would blur. PCSX2 detects the 1:1 case and forces nearest. Same for
  screen-aligned strips with integer scale. Generalised: bilinear only where the draw magnifies or minifies.
- **Texture inside RT (`UserHacks_TextureInsideRt`)**: texture whose base is inside a target (page offset): uses a
  scaled sub-rect of the target. Our case: scratch targets at fixed addresses, exact-base hits.
- **Auto flush (`UserHacks_AutoFlush`)**: when a draw samples the target it is drawing into (feedback), flush per
  primitive and use a texture barrier. Post-effects that sample the front buffer into a different target do not need
  it; a blur or "add back" draws into the display buffer from a *different* target (H): no feedback.
- **CPU sprite render (`UserHacks_CPUSpriteRenderBW/Level`)** and **CPU CLUT render**: render tiny sprite draws or
  palette draws on the CPU instead of upscaling; irrelevant.
- **Wild Arms hack, skip draw range, disable partial invalidation, read texture cache on close, disable safe
  features, disable render fixes, estimate texture region, native palette draw, trilinear filter**: per-game or
  debug controls; none needed for a single known game (the census replaces the per-game CRC hack tables).
- **Dithering scaled/unscaled**: dither pattern at 1x resolution or per scaled pixel; CT32 targets: no dither.
- **Mipmaps at higher scale**: PCSX2 keeps the PS2's LOD formula, so a minified texture at 2x looks sharper only via
  HD packs; fine.

### 3.3 Other scale problems
- **Post effects with hard-coded pixel offsets** (the 16-tap blur of offset sprites, H): in normalised UV the same
  taps remain, at 2x the blur is denser but the same radius. The 320x128 scratch targets scale too.
- **Targets read by CPU** (local-to-host): at scale S read back downsampled (PCSX2 `GSTextureCache::Read` then
  `ResizeTexture`/box filter). Rare here.
- **Z precision**: D32F is fine at any scale.
- **Memory**: 4 MiB GS memory vs targets: at 2x of a 1080p window a CT32 target is ~33 MB; fewer than ten targets.
- **Page alignment of targets**: a target of FBW 10 and 224 lines at 2x = 1280x448 for 1x-of-640; at "window
  resolution" scale = window height / 448 (non-integer, e.g. 2.41): sampling by normalised UV handles non-integer S;
  rounding of sprite edges does not (sprite edges land on fractions: use the `round sprite` rule, in `floor`
  of the scaled edge for the left/top and `floor` for the right/bottom of the same line to keep abutting sprites
  abutting) (L). **A non-integer scale is where PCSX2's fixes are weakest** (it supports integer multipliers only).

## 4. (c) The texture cache

### 4.1 PCSX2's (M)
`GSTextureCache` keeps three lists: `m_src` (sources: textures made from GS memory, hashed per page-set and format
and palette, with `m_dirty` counters), `m_dst[RenderTarget]` and `m_dst[DepthStencil]` (targets: base page TBP, width
in pages, PSM, scaled size, `m_valid` rect in PS2 pixels and a dirty-rect list), and the palette cache.
- `LookupTarget`/`LookupSource`: a source whose address range overlaps a target of a compatible format becomes a
  copy or alias of the target (`m_from_target`); a mismatched format on the same pages forces a conversion (depth
  to colour via a convert shader, colour to depth, 16 to 32 bit, 8H palette channel).
- Writes by `Write/Move` (transfers) go through `InvalidateVideoMem` (kill/dirty targets and sources in the range);
  GPU writes through `Target::UpdateValidity`/`m_dirty` rects; CPU reads of memory the GPU wrote through
  `InvalidateLocalMem`/`Read` (read the target back into the shadow). Sources are hashed (XXH) on first use since the
  last invalidation when the page is dirty (`GSTextureCache::Source::Update`).
- Eviction: by age and total VRAM budget.

### 4.2 What this game needs (the census, H)
Targets: display buffers 0x000, 0x046 (CT32 640x224); depth 0x08C (Z24); scratch 0x12C and 0x14C (CT32 and Z24,
320x128). Reads of targets: CT32 5.4k primitives, Z24 200. So the cache is **exact-address only**:
- Target table: key (base page, PSM class [colour / depth]); fields: GPU texture (RGBA8 or D32F), size in PS2 pixels,
  FBW, scale, a "gpu-owned pages" bitmap (512 pages of 8 KiB), a dirty-from-host rect list.
- **Page ownership map** (512 entries): who last wrote each page: `CPU shadow` (upload) or target id (draw). A texture
  lookup: all pages of the texture's range -> if owned by one target with the same base: read that target (colour as
  is; depth through a convert pass); if owned by several or mismatching: fall back to read the targets back into the
  shadow (`glGetTextureSubImage` + swizzle) then decode: correct and slow, log it (`[mksm-gs] fallback`). Expect
  none in normal play.
- Host->local transfer into pages owned by a target: if it covers the whole target, drop the target's ownership; if
  partial, upload the rect to the target (decode CT32 rows to RGBA8) and keep it. A draw into pages owned by the CPU
  shadow creates/ finds a target and takes ownership.
- Source cache: key (TBP0, TBW, PSM, TW, TH, TEXA if CT16/24, CPSM/CSA/CLD result via palette hash, and the memory
  generation of the pages). One generation counter per page, bumped on every host write; a source stays valid until a
  covered page's counter moves. Characters are re-uploaded **every frame** into alternating banks (H, map note 1.3):
  counters move although the content is the same: on a counter change hash the covered bytes (XXH3 of ~64 KB is a
  microsecond or so) and reuse the decoded texture on equal hash; with HD packs the hash is the pack's name key (H:
  `gs_texture_hash.h`).
- Palette: snapshot of the CLUT at the TEX0/TEX2 write (up to 256 entries), 64-bit hash for the key.
- Depth read as colour: a convert pass `Z24 D32F -> RGBA8 words`: z_int = round(z*2^24); R = z_int & 0xFF,
  G = (z_int>>8)&0xFF, B = z_int>>16, A = 0 (Z24 stores the top byte as 0 or as the previous colour alpha: **check on
  a dump what the game reads: the G/B bytes only, or the whole word**). **Layout trap**: a Z page and a CT32 page
  have the same page size but a different order of blocks inside (the PSMZ32 block table is a mirrored version of
  PSMCT32's); a Z-buffer read as a CT32 texture with the same base is, in GS memory, a block-permuted picture. PCSX2's
  convert shader works on whole-target to whole-target; if the game's post effect samples depth as colour with
  the straight CT32 addressing and the result is a scrambled image that the game's own filter uses (a fog or glow
  gate), the converter must apply the same block permutation (or treat the texture as a read from the shadow of
  Z-ordered data). **Verify first with a dump: compare the paraLLEl-GS picture of that pass.** (M for the layout fact,
  L for how the game uses it.)
- Colour -> depth (a draw writing a Z buffer with CT32 texture, the clear-to-depth tricks): `ps_convert_rgba8_float32`;
  not seen (D).
- Channel shuffles: skip until the census of a second scene shows one (D/C). T8H/T4HL/T4HH sources read the alpha byte
  of a CT32 target: needs a "channel to R8" convert; the game has the formats in its records (H) but never drew them
  in the dumps.
- Clear detection: draws of a full-target sprite with flat colour and no blend = clear: use `glClear` (PCSX2
  `TryTargetClear`), saving fill rate at 2x. (B)
- The post effects (H, design): frame -> 320x128 down-sample (a textured sprite from a target to another smaller one,
  bilinear), 16-tap blur of offset sprites (`fix 0x13`, additive `(Cs-0)*FIX+Cd` into a scratch), add back to the
  display buffer: three target-to-target passes with fixed-function additive blending. All exact-address hits.
- Minimal cache for one game, in short: page ownership map + target table with exact base + source cache keyed by
  address/format/palette/page generation + CLUT snapshot + depth convert pass + read-back fallback with a log line.
  Everything else in PCSX2's cache (partial overlaps, target merging, 16-bit targets, hacks) is for the 3000-game case.

## 5. (d) API choice for a window shared with raylib

| | OpenGL 4.5 (shared context) | Vulkan |
|---|---|---|
| Fit with raylib (H: raylib draws the window, `UploadFrame` + `DrawTexturePro`, currently a CPU round trip) | raylib has a GL context (3.3 core by default, 4.3 build option). Make a second context sharing objects with it: GLFW (`glfwCreateWindow(w,h,"",NULL,share = raylib's window handle)` with `GLFW_VISIBLE=false`, hints 4.5 core) or WGL `wglCreateContextAttribsARB(hdc, share, attribs)`; make it current on the GS thread. The finished picture is a GL texture visible in both contexts; the window thread wraps it in a raylib `Texture2D{id,...}` and draws it; a fence (`glFenceSync`/`glWaitSync`, plus `glFlush` on the producer) orders the two threads (M). Separate contexts have separate state: raylib's batcher cannot be disturbed | Windows cannot create a Vulkan swapchain on a window that already has an OpenGL pixel format (`VK_ERROR_NATIVE_WINDOW_IN_USE_KHR`, M). Options: (1) render in Vulkan offscreen and **read back** to CPU (what the Vulkan paraLLEl-GS path costs today, H) and upload to GL; (2) share the image: `VK_KHR_external_memory_win32` with `GL_EXT_memory_object_win32` and semaphores `GL_EXT_semaphore_win32` (works on NVIDIA/AMD/Intel Arc and recent Intel; hybrid-GPU laptops break when the two APIs pick different GPUs); (3) drop raylib's GL window and present with Vulkan, rewriting the overlay, the frame panel, F2 menu, the Steam-overlay interplay |
| Needed features | 3.3: dual-source blend (`ARB_blend_func_extended`), sampler objects, geometry shader. 4.2: image load/store. 4.3: compute, SSBO. 4.4: `ARB_buffer_storage` (persistent mapped vertex ring). 4.5: DSA, `ARB_texture_barrier` (shader blending, same-target reads), `ARB_clip_control`, `glGetTextureSubImage`. All in core in 4.5; Intel Skylake+ (Windows driver), AMD GCN, NVIDIA Kepler+ | Vulkan 1.1+; dual-source blend feature, `VK_EXT_attachment_feedback_loop_layout` or per-draw copies for shader blend, mutable pipeline state through `VK_EXT_extended_dynamic_state`; pipeline cache |
| Code cost | Smallest: ~3 to 4k lines (context, programs, textures, buffers, framebuffers, uber shader, converts). Driver does hazards and layout transitions | 2 to 3 times more: instance, device, memory allocator, descriptors, pipeline variants (a PCSX2-style selector with a pipeline cache), barriers, swap/interop |
| Performance | One thread is enough: 20-30 k triangles and a few hundred draws a frame is nothing for GL; texture upload via PBO; barrier cost only for shader blending (not needed in the census) | Lower CPU overhead per draw: not the bottleneck here |
| Shader compile hitching | Variants compiled at first use: stalls of 10-100 ms on some drivers; mitigate with an uber shader (switches as uniforms), warm-up of variants seen in a scene list (`Packs/...scenes`-like), `glGetProgramBinary` disk cache | Pipeline creation stalls the same; `VkPipelineCache` helps |
| Risk | Intel/old drivers have GL bugs (PCSX2's GL backend carries workarounds; M); GL on Wine/Proton goes through wined3d/Mesa for the Steam Deck (works, M) | Interop fragility (see above); more validation work |
| Debugging | RenderDoc and driver tools work; `glReadPixels` for `PS2X_SHOT_DIR` | RenderDoc, validation layers |
| Verdict | **Recommended, as the design already says** (4.5 core, shared context, fence). Keep the render code behind a small `Device` interface (textures, buffers, draw) so a Vulkan or D3D11 port stays possible | Only if the interop is acceptable. D3D11 (PCSX2's Windows default) shares only through `WGL_NV_DX_interop2`: not better than GL |

Costs worth naming for GL: two threads need each context current on one thread only; deleting shared textures while
the other context uses them is safe in GL after the last unbind but a fence is needed for the picture; the resolution
setting reallocates targets (do it on the GS thread at a frame boundary); sRGB: keep targets linear UNORM8 (PS2 math
is on gamma-encoded values) and let raylib's present draw them plainly.

## 6. (e) Minimal set and order of work

### 6.1 What a typical 3D frame needs (from the census, H)
Primitives: strip triangles (92k), sprites. Textures: T8/T4 via CLUT, CT32 sources; tfx 0 (modulate) and 3
(highlight2, alpha from the texture), fog. Blend: 9 forms, fixed-function with scaling. Alpha test gequal/greater with
AFAIL KEEP and RGB_ONLY. Z24 gequal with writes on/off. Frame masks FF000000/7F000000. Scissor, XYOFFSET. Then the
end-of-frame post effects (target-to-target sprites, depth as colour). Field offset rule.

### 6.2 What a 2D menu needs
Triangles/sprites with CT32/T8/T4 textures, tfx modulate/decal, alpha blending `(Cs-Cd)*As+Cd`, no depth (ZTST ALWAYS),
scissor, the 4:3 box and the wide fixes are the override module's (H), the renderer draws wider. Nearest/bilinear
choice by the 1:1 sprite rule; round-sprite at the scale.

### 6.3 Order (adds detail to the design's 6 steps; one verifiable result each, compared with paraLLEl-GS)
1. **Offline replay harness**: a console tool that plays an `MKSM_GS_DUMP` through the frontend into the new backend
   with no game: fastest loop, no PS2 game running, one batch at a time; plus `tools/gs_dump.py` already decodes it
   (H). The paraLLEl-GS picture of the same tick is the expected image (from `PS2X_SHOT_DIR`).
2. Context, shared texture, fence, present; clear colour at 1x and 2x.
3. Vertex path: batching of primitives into one vertex buffer, flush at state change (a draw call = a run of
   primitives with equal state; the vertex trace's min/max alpha, Z and UV-span flags computed on the CPU while
   batching), triangles with Gouraud colour, XYOFFSET, scissor, half-pixel calibration with a test lattice.
4. Shared-memory shadow + transfers (swizzle write for CT32/CT24/CT16, T8/T4 via CT32 upload rule, 8H later) and the
   texture decoders with CLUT snapshot; textured triangles with FST, modulate. First picture: the main menu.
5. Alpha blend table (fixed-function), alpha scale, alpha test with discard, then AFAIL two-pass; frame masks.
6. Z24 depth buffer (D32F), tests, writes, fog. First picture: a level without post effects.
7. Sprites (expansion, flat attributes), STQ perspective, wrap modes, 1:1 sprite nearest rule, round/align/merge as
   needed at 2x.
8. Render targets as textures (page ownership map), the three post-effect passes, depth-as-colour convert (check the
   block-layout trap), clear detection.
9. Field mode, the scale setting (window height / 448, 1x; 2x), down-sample for presentation.
10. Second census (cutscene, Ko-op, boss, Start menu) with a feature counter in the backend that logs any
    unimplemented state (PABE, COLCLAMP=0, FBA, DATE, CT16 target, shuffles, TEXA, AA1, lines/points) once per scene
    as `[mksm-gs-unsupported]`; fill gaps in rank order. Mipmaps, region wrap, TEXA at this step.
11. HD textures (name from the decoded block hash), then shader-compile warm-up and the default backend switch.

### 6.4 Risks to settle with the first dumps (cheap checks)
1. Alpha range written to targets (any alpha above 0x80? bit pattern of FBMSK 7F draws): decides raw vs raw/128.
2. Z-as-colour: does the post effect read the Z24 pages with straight CT32 addressing (block-permuted picture)?
3. Whether `ScreenCopy` draws full-screen sprites in 32/64-pixel strips (align/merge sprite relevance).
4. Pixel-centre convention and half-pixel at 1x vs paraLLEl-GS (calibrate, not guess).
5. Whether the game's vertex alpha ever exceeds 0x80 with blending on.
6. Mipmapped draws (TEX1 with L/K, MIPTBP set) in a level.
