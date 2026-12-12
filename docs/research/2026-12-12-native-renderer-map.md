# How MKSM renders: a map for a native renderer (2026-12-12)

Read-only reverse engineering of the PAL ELF `SLES_535.24` (no build, no run): `tools/ee_disasm.py`, the generated
code in `PS2Recomp/ps2xRuntime/src/runner` (function boundaries, call graph) and two throw-away scripts that list the
`lui`+offset data references and `jal` callers of an address and the strings a function references. Goal: hook the
game at the asset/model level so a native PC renderer can replace paraLLEl-GS fed with raw GIF/VIF packets (as
Zelda64Recomp/RT64 do), and replace HD textures by asset identity instead of hashing GS memory.

Confidence: **high** = read in the code and consistent with an earlier run or doc; **medium** = read in the code,
not seen at run time; **low** = inferred. Addresses are EE addresses of the PAL ELF. "rec" is a texture record
(section 1.2), `mgr` the texture manager.

The ELF keeps its source file names as assert/allocation tags, which name most of the renderer:

| String | Address | Functions that reference it |
|---|---|---|
| `c:/Projects/Ps2/Renderer/Texture/TextureManager.cpp` | 0x585B40 | `ReadBMPFile` 0x269FE0, `New_ReadBMPFile` 0x26A290, `ReadTGAFile` 0x26A568, `ReadP2NFile` 0x26A818, `New_ReadP2NFile` 0x26ABE0, `ReadPNGFile` 0x26B030, `BindTexture` 0x26B800, `GetVRAMBlock` 0x26C3F8, `Constructor` 0x26D0B0, `FreeTextureMemory` 0x26D1C8 (each tag string, 0x585B78-0x585D28, is referenced from exactly that function) |
| `.../Renderer/Character/ps2render.cpp` | 0x585400 | `tgtInitGraphics` 0x2314E0, `Build_Shadows` 0x23E608, `Allocate_Spad_Addrs_For_Update` 0x2453F8 and 0x24D078 |
| `.../Renderer/Character/ps2Setup.cpp` | 0x5857C0 | `Process_Character_Data` 0x255940, `AssignModelInstance` 0x255430, `tgtMakeShadowGeometry` 0x254EF0, `Process_PME_Model` 0x25A080, `New_Process_Background` 0x25A408, `New_Process_Character` 0x25CD20 / 0x2609C0, `Associate_InstanceModel` 0x25B6B8 |
| `.../Renderer/Character/ps2BasicPrimitives.cpp` | 0x585348 | `CreateWorkBuff` 0x230750 |
| `.../Renderer/Effects/meshdraw.cpp` | 0x585A30 | `New_ProcessMesh` 0x262EA0 |
| `.../Renderer/BoneDetach.cpp` | 0x5851C8 | `CreateDetachableBoneData` 0x21FF08 |
| `.../Renderer/ScreenCopy.cpp` | 0x5862E0 | `RegisterScreenCode` (post-processing, 0x2751xx-0x27D6D0 region) |
| `"Missing Material %d"` | 0x585748 | 0x24E648 |
| Material keywords `ENVIRONMENTMAP`, `MIP_L`, `MIP_K`, `USCROLLS`, `VSCROLLS`, `ANIMATESPEED` | 0x585968-0x5859A8 | model setup (ps2Setup.cpp) |
| Others with renderer relevance | | `Paradox/Anim/pxAnimMesh.cpp` 0x588590, `pxAnimStream.cpp` 0x5886A0, `Paradox/Font/Font.cpp` 0x592DD0, `Paradox/Flash/Anim2DManager.cpp` 0x592898, `Paradox/Utility/TextureRegions.cpp` 0x593448, `Paradox/Utility/TextureWriter.cpp` 0x591C70, `Mka/Source/Gamecode/GameMain.cpp` 0x57ED50 |

## 0. What the docs already state (not redone here)

- Texture packs, PCSX2 hashing, the paraLLEl-GS texture cache and where a replacement can be substituted:
  [2026-12-11-hd-textures.md](2026-12-11-hd-textures.md) (and the two 2026-12-12 texture-name notes). The present
  note gives the *game-side* identity that those GS-side hashes stand in for.
- Flash front-end clips: per-shape draw `0x22F510`, bitmap identity = the clip's CRC, texture cache `0x755330`
  keyed by CRC, texture manager `*(0x4F0164)`, records of 0x430 bytes (at most 321), interface vtable 0x585D38,
  per-draw upload `0x26B800` with `sceDmaSend` at 0x26BA70: [2026-12-10-frontend-labels.md](2026-12-10-frontend-labels.md).
- Font queue/draw (`0x37E878`, `0x37EA18`, glyph packer `0x37E4B8`), sprite objects (`0x265F50`, list renderer
  `0x266B10`), screen rectangles (`0x24BC60`, `0x2FA260`): [2026-12-10-widescreen-2d.md](2026-12-10-widescreen-2d.md).
- Fields, display modes, the VIF1 stream sizes (about 111,000 quadwords a frame in the opening shot, 563 VU1
  launches, no MSKPATH3), the VU1 upload routine `0x23E0A0` and the five VU1 images: `docs/MKSM.md` (2026-11-05 to
  2026-11-12) and `config/vu1_images.txt`.

## 1. Textures

### 1.1 Disc formats (medium)

`CreateTexture` **0x269BB8**`(mgr, id, data, fmt, t0 = heap, t1 = persistent)` dispatches on `fmt & ~0x80`:
0 = BMP (`New_ReadBMPFile` 0x26A290), 1 = TGA (0x26A568), 2 = PNG (0x26B030, chunks `PLTE`, `IDAT`, `tRNS`, `IEND`),
3 = **P2N** (`New_ReadP2NFile` 0x26ABE0), the PS2-native format every game path seen here uses (the Flash clips,
the texture packages, the font all pass 3). Bit 0x80 = keep the pixels in the loaded file instead of copying
(sets rec flag 0x200 in `+0x16`, so `BindTexture` does not free them).

P2N header, as `New_ReadP2NFile` reads it (no magic is checked; bytes 0x00-0x0F not read by this reader):

| Offset | Field |
|---|---|
| +0x10 | width (u32) |
| +0x14 | height |
| +0x18 | bits per pixel: 32, 24, 16, 8, 4 -> PSM CT32, CT24, CT16, T8 (0x13), T4 (0x14) |
| +0x20 | non-zero -> CLUT pixel format CT16 (`rec+0xE = 2`), else CT32 |
| +0x24 | pixel data size in bytes |
| +0x28 | palette size in bytes (0x80 for 4-bit: 32 entries; 0x400 for 8-bit) |
| +0x30 | flags: bit 2 = data stored at 1.5x (`rec+0x16 |= 4`, with the global 0x678094), bit 3 = **pre-swizzled for a CT32 upload** (`rec+0x1C = 1`: an 8-bit texture is uploaded as CT32 of w/2 x h/2, a 4-bit one as w/2 x h/4; this is the "4-bit textures uploaded as 32-bit images of half the size" of `docs/MKSM.md`) |
| +0x34 | offset of the pixel data from the header |
| +0x38 | offset of the palette from the header |

Palette fix-up at load (0x26ADC0-0x26AF38): an entry whose RGB is `FF00FF` (magenta key) becomes 0 (transparent),
alpha 0 becomes all 0, and any alpha other than 0 and 0x80 sets `rec+0x16 |= 1` (translucent texture).

Containers: textures arrive inside packages read with `0x212728(pkg)` = sub-file count and
`0x212738(pkg, i, &ptr, &size)`. Loaders that turn a package into textures (each sub-file one texture):
`0x25EFA8` (generic), `0x25CB10` (map/background: package type 1 goes to `0x24DB78`, which also post-processes),
`0x224F58`, `0x25EE10`/`0x25EEB0` (one texture: create, then upload at once through vtable `+0x24`),
`0x25EF58(id, data, fmt, x)` (one texture; used by the Flash loader 0x373548, 0x131E78, 0x35ED98),
`0x37DFC8` (font: id from `inst+0x6ED4`, persistent, bound at once, slot kept in `inst+0x6EF8`).
The package loaders are called from asynchronous-load completion callbacks such as `0x1D07B8`, which pass the
request's first word as the package id (request layout: `+0` id, `+4` buffer freed afterwards, `+8` package,
`+0x1C` descriptor; low confidence that `+0` is the WAD resource id: confirm with a trace).

### 1.2 The texture manager (high for the layout read here, medium for field meanings)

`mgr = *(0x4F0164)`; `*(0x4F0160) = mgr + 4` is its interface (vtable 0x585D38, entries `{s16 delta; fn}` at
8-byte steps, the call takes the function at `vt + off + 4`).

| vtable `+off` | Function | Role |
|---|---|---|
| +0x0C | 0x26D9B8 `(mgr, slot)` | free slot (clears valid, flags; forgets "last bound") |
| +0x14 | 0x26DC50 | (slot release helper, not read) |
| +0x1C | 0x26DB48 `(mgr, actor, n)` | n-th texture whose group (`+0x244`) is the actor's model group (`modelInst+0x101C`) |
| +0x24 | **0x26B800 `BindTexture(mgr, slot, force, freeAfter)`** | allocate VRAM, upload, send the TEX0 packet |
| +0x2C | 0x26E038 | (not read) |
| +0x34 | 0x26DA78 `(mgr, group)` | free every non-persistent texture of a group |
| +0x3C | 0x26DA28 `(mgr, slot)` | clear the "uploaded" flag, returns whether it was set |
| +0x44 | 0x26DCE8 | (not read) |

Plain functions: `0x26BCA8(mgr)` allocates a slot; `0x26D848(mgr, slot)` -> record pointer (`slot < 0x141`);
**`0x26D878(mgr, id)` -> the record whose `+0x240 == id`** (FindTextureById); `0x26D8C8` the same on the low 16 bits;
`0x26CD90(mgr, slot, &w, &h)`; `0x26CDB8`/`0x26CDD8` get/set TBP (`+0x20`); `0x26CDF8`/`0x26CE18` get/set CBP
(`+0x12`); `0x26CD50(mgr, slot)` re-allocates VRAM; **`0x26D5A0(mgr, slot)` -> TEX0 (`+0x230`)**; `0x26D550(mgr,
slot, x)` rebuilds the bind packet and returns TEX0; `0x26D350`/`0x26D418` rebuild the upload chain (and kick it).

Texture record (0x430 bytes, `rec = *(mgr+0x20) + slot*0x430`, slots 0..320):

| Offset | Content |
|---|---|
| +0x00 | pixel data pointer (EE memory) |
| +0x04 | u8 valid |
| +0x08 / +0x0A | width / height (u16) |
| +0x0C | PSM (0 CT32, 1 CT24, 2 CT16, 0x13 T8, 0x14 T4; 0x1B, 0x24, 0x2C also handled) |
| +0x0E | CPSM of the CLUT (0 or 2) |
| +0x10 | TBW, `(w + 63) / 64`, with a special case for palette formats |
| +0x12 | CBP (CLUT VRAM block) |
| +0x14 | u16 "uploaded" (resident in VRAM) |
| +0x16 | flags: 1 translucent, 4 (P2N flag 2), 0x10 (skipped by 0x26DB48), 0x200 pixels owned by the file |
| +0x18 | own slot number |
| +0x1A | persistent (CreateTexture `t1`; never freed by group) |
| +0x1C | P2N "upload as CT32" flag |
| +0x20 | TBP0 (VRAM block, from `GetVRAMBlock` 0x26C3F8) |
| +0x24 / +0x28 | palette size / pixel size |
| +0x38 | palette data pointer |
| +0xA0 | `sceGsLoadImage` record for the pixels (`0x269E90` fills it, never sent as such) |
| +0x100 | `sceGsLoadImage` record for the CLUT (16x16 CT32/CT16 for 8-bit, 16x2 for 4-bit) |
| +0x160 | bits per pixel |
| +0x168 / +0x16A | width / height again (the Flash draw scales UVs by them) |
| +0x190 / +0x198 | TEX1 / MIPTBP-like values computed with `logf` in `0x26B408` |
| +0x1A4 | pointer to the bind packet (TEX0/TEX1/CLAMP..., A+D, built by `0x26B408`) |
| +0x230 | **TEX0** (64-bit; read by every draw path) |
| +0x240 | **texture id** (u32, CreateTexture's `a1`) |
| +0x244 | group id (u16, `mgr+0xC` at creation: the model or level that owns it) |
| +0x250 | the upload DMA chain (built by `0x268900`) |

**The id.** Every package loader passes `id = (sub-file index << 16) | package id` (0x25F044-0x25F04C,
0x25CC0C-0x25CC14, 0x224FF4, 0x24DCA4-0x24DCB0). So within a package the id is the texture's index, and the package
id names the asset. The Flash path keeps its own identity besides (the clip CRC, frontend-labels note).

### 1.3 Upload to GS memory (high for the chain, medium for when it runs)

`BindTexture` 0x26B800: if not yet uploaded (`+0x14 == 0`): `GetVRAMBlock` -> `+0x20`; `0x269E90(rec, tbp)` fills
the load-image records; **`0x268900(mgr, rec+0x250, rec, last=1)` builds a DMA chain**; it waits for GIF DMA
(channel 2, `D2_CHCR` 0x1000A000) to be idle and starts it itself (`D2_TADR` = chain, `CHCR = 0x105`, at
0x26B9E0-0x26BA0C): **the upload is PATH3**, not part of the VIF1 list. Then `0x26B408` builds the TEX0 packet at
`+0x1A4`, which is sent with `sceDmaSend(*(0x661890), *(rec+0x1A4))` at 0x26BA70. With `freeAfter` the EE copy of
the pixels is freed (unless flag 0x200).

The chain of `0x268900` (libpkt helpers 0x384C38.. 0x384FB8 = add a dword, 0x384D58 = CNT tag, 0x384DD0 = REF tag):
`CNT`: GIFtag A+D, `BITBLTBUF` (DBP = `+0x20`, DBW = `+0x10`, DPSM = `+0xC`; the SBP field gets the low bits of the
pixel pointer, harmless), `TRXPOS` 0, `TRXREG` w x h (halved for the CT32 upload), `TRXDIR` 0, GIFtag IMAGE;
**`REF` -> `rec+0x00`, the pixel data in EE memory**; then for palettes `TEXFLUSH`, `BITBLTBUF` (DBP = CBP
`+0x12`, CPSM), `TRXREG` 16 x 16 or 16 x 2, IMAGE tag and **`REF` -> `rec+0x38`, the palette**. So the GIF IMAGE
data that reaches the GS is read straight from the record's buffers.

Characters stream their textures every frame: `Process_Character_Data` 0x255940 gives a character a contiguous slot
range (`obj+0x100C .. +0x1008`) and, in `0x2556F0`, builds **two** chains (`obj+0x1024`, `obj+0x1020`), one per
VRAM bank: before each it moves every slot's TBP and CBP by `+/- *(0x66B920)` and calls `0x268900` per slot.
Per frame `0x231768` (called from the frame renderer at 0x241DFC and, inferred, from a DMA-end handler: its address
is stored at 0x4F5444) takes the next queued entry of the frame-parity list (`obj+0x1908 + 4*parity`) and kicks
`obj+0x1020` or `+0x1024` on GIF DMA with `0x26D2E8(chain, &spin)` (again `D2_TADR`/`CHCR 0x105`). So character
textures are re-uploaded through PATH3 each frame into the bank the current frame samples. Open: `docs/MKSM.md`
(2026-11-11) counted "1 MB of texture data in 68 uploads through DIRECT" in a frame's VIF1 chain; whether the runtime
reports the PATH3 chains under that name or a second path exists through VIF1 DIRECT was not settled here (a
`MKSM_GS_DUMP` with the DMA channel would settle it).

### 1.4 Use at draw time (high)

- 3D: the mesh builders take a material's slot and read **TEX0 through `0x26D5A0(mgr, slot)`**; callers: 0x22CF48,
  0x239ED8, 0x23A510 (twice), 0x2445F8, 0x246BA8, 0x2482E8, 0x248B90 (twice). `0x26D550` (rebuilds the bind packet)
  from 0x24DE08, 0x24E280, 0x259F20.
- Flash 2D: `0x22F510` reads `rec+0x230` itself (frontend-labels note).
- Sprites: `0x265F50` resolves the slot with `0x26D848` (widescreen note: `obj+0x128` texture).
- Font: TEX0 of the font record (`inst+0x6EF8`), uploaded once, persistent.

## 2. Models

### 2.1 Loading (medium)

Model processing at load time, by name: `Process_PME_Model` 0x25A080, `New_Process_Background` 0x25A408 (map
geometry), `New_Process_Character` 0x25CD20 / 0x2609C0, `Associate_InstanceModel` 0x25B6B8, `AssignModelInstance`
0x255430, `Process_Character_Data` 0x255940 (character textures and the bone names `l_pinky00` ... `s_blade`,
`flap`, `hat_top`, `dummy_`, `spear_`), `New_ProcessMesh` 0x262EA0 (effect meshes), `tgtMakeShadowGeometry`
0x254EF0, `CreateDetachableBoneData` 0x21FF08 (`l_thigh`, `r_thigh`, `body_cap`). Material flags come as keyword
strings (`ENVIRONMENTMAP`, `MIP_L`, `MIP_K`, `USCROLLS`, `VSCROLLS`, `ANIMATESPEED`). The mesh file layout itself
was not decoded (next step: dump one character package and read `New_Process_Character`).

### 2.2 Instances, the render list, skeletons (high for the code, medium for meanings)

- **Actors**: array at **0x5E3A80**, 15 entries of **0x33C0** bytes (0 = player 1; the in-game render 0x2F44C8
  walks `i = 1..14` at `0x5E3A80 + i*0x33C0`). `actor+0x68` model-instance index, `+0x70` hidden, `+0x74`, `+0x78`
  flags, `+0x1E0E`.
- **Model instance table** at **0x668A20**, 0x18-byte entries indexed by `actor+0x68`: `+8` model instance,
  `+0xC` actor, `+0x10` render type 0..8. `0x2AE818(actor)` returns the model instance.
- **Render list** at **0x65E698** (rebuilt each frame): `+0` total, `+4 + 4*type` count per type, `+0x28 + 4*type`
  tail, `+0x4C + 4*type` head (linked list of table entries). `0x236A48(actor)` appends an actor to its type's list
  (called by the in-game render 0x2F44C8, the pause/front-end views and the loading screen); it is cleared at the
  end of the frame renderer (0x241FB4) and in 0x24AB50.
- **Skeleton**: model instance `+0x18` bone array, `+0x30` bone count, bones of **0x1C0** bytes: `+0x00` local
  matrix (4x4 float, its translation row taken from `+0xB0`), `+0x40` parent bone pointer, `+0x50` **world matrix**,
  `+0x8C` = 1.0, `+0xA0` world position, `+0xB0` local offset, `+0x150` state (-1 skip, 0 to do, 1 done), `+0x15B`.
  **`0x245A60(modelInst)`** computes the world matrices parent first (`world = parent.world * local` with
  `0x213F78`, the VU0 `MulMatrix`; `0x213F08` sets a translation, `0x213F28` reads one), or, when `*(0x4F53B0)` and
  `modelInst+0x38 < 0xDC`, through the scratchpad/VU0 path `0x2453F8(modelInst, 0, 1)`
  (`Allocate_Spad_Addrs_For_Update`). `modelInst+0x1000` = "updated this frame", `+0x1A0`, `+0xDF8` attached
  effects (drawn by 0x26ED18), `+0x101C` texture group.
- The frame renderer runs `0x245A60` for the render-list types 2 and 3 and the player list head (`+0x50`) before
  any packet is built (0x2417E8-0x241934); a tick whose 3D render is skipped still runs it for actors 1 and 2
  through `0x24D020` (section 3).

### 2.3 Packet building and the VU1 programs (medium)

`0x24C510` (after the frame renderer, once a frame) -> `0x236B08`, then unless `*(0x4F4E20)` **`0x2401F0`**, the
3D/2D pass builder, then `0x22CBB0`. `0x2401F0` uploads VU1 code with `0x23E0A0` and calls, in order: `0x24D198` ->
`0x2492F0` -> **`0x243288`** (-> `0x23A510`, which binds textures with `0x26D5A0` and calls the material helpers
0x26E140, 0x26E178, 0x26E200); `0x23FF50` -> `0x23FC90` (-> `0x235A68` -> **`0x2328B8`**, 0x31B0 bytes, the
largest builder, and `0x246F80`); **`0x23E200`** (-> `0x2360B8`, `0x246F80`); `0x265C68`; `0x2636E0` (VIF1 DIRECT
helpers 0x385388..0x385610); `0x246F80`; then the 2D: `0x266B10` (sprite lists) and `0x267358`. The builders
write into the frame's VIF1 list, cursor `*(0x661A00)`, start `*(0x661A04)`; the frame renderer starts it with
`D1_TADR = *(0x661A04)`, `D1_CHCR = 0x145` (chain, TTE) at 0x241E80-0x241EC4 (also 0x24ACC8).

Which builder uses which VU1 image (the EE code computes MSCAL addresses as label minus image base, so the image
base appears as a data reference): `game` 0x49E6F0 and `gametail` 0x49FBC0 in 0x2328B8, 0x243288, 0x246F80,
0x23E200, 0x2401F0, 0x24CD40; `cut` 0x4A2370 in 0x231D60, 0x2328B8, 0x2360B8, 0x23A510, 0x243288, 0x23E200,
0x23EAC0, 0x23F988, 0x23FC90, 0x2401F0, 0x24CD40; `front` 0x49BB70 in the ScreenCopy/post-processing functions
0x274690 and 0x278E90-0x27D5CC; `small` 0x49BAE0 in 0x22AFA0. Low confidence on which builder is the skinned
character pass: candidates 0x2328B8 (walks the type lists through 0x23EAC0/0x23F988, many matrix products) and
0x243288 (uses the 0x1C0 bone stride); the world/map pass is not yet told apart. Next step: log, per builder, the
render-list entry it is drawing and the MSCAL entries it emits (one `MKSM_TRACE_*` run).

Where the matrices live each frame: bone world matrices in the instance's bone array (`+0x50` of each 0x1C0 record)
after `0x245A60`; the camera/view matrix was not located in this pass (to find: the matrix the builders send in the
first UNPACK of a launch).

## 3. The frame

### 3.1 Program and game loop (high)

- `main` **0x2131E8**: sets the PAL flag `*(0x4E5CAC) = 1` (the port switches the game to its NTSC mode, see
  `docs/MKSM.md` on `sub_00476C38`), then `*(0x642B1C) = 50` and `*(0x4F5010) = 256` lines if the flag is set, else
  60; boots the IOP, then
  runs the top state machine **0x1DB9F8** (object 0x5E12C8; `0x37AC30` current state, `0x379FE0` runs it,
  `0x37AC10` sets the next; ends on state 1). States are registered by `0x1D8990` as (init, update, exit)
  triples; the state table is at `sm+0x48`, 0x1C bytes a state.
- **In-game per-tick update 0x1D7738** (reached from the state update 0x1DC4A8): pads (`0x2C6B40`, `0x212950`),
  sound/stream (`0x319CB8`), game logic (`0x174A90`, `0x345AB0`, `0x318D70`, `0x317868`, `0x120EC8`, `0x1D6B78`,
  `0x1D73E0`), **`0x1D6C50`** (more logic; also decides the render skip below), then **`0x2F44C8`** (render), then
  `0x1D69F8`, `0x2F4350`, `0x1CCF10`. **One logic tick, one render call**: no catch-up loop.
- **`0x2F44C8` (in-game render)**: if the skip flag `*(0x642B18)` is clear: **`0x2416A0`** (the frame renderer),
  `0x236A48` for actor 0 and the visible actors 1..14, then `0x24C510` (packet build) and the HUD text; if it is set: only `0x24D020` for
  actors 1 and 2 (skeletons, no drawing).
- **Skip rule (`0x1D6C50`)**: frame counter `*(0x5E0B00)`++; with the PAL flag (or `*(0x4E5CB4)`) the 3D render is
  skipped when `counter % 6 == 0`: **the logic runs at 60 ticks a second in both regions and PAL shows 5 of every
  6**. A debug mode `*(0x6F8628)` = 1/2/3 skips all but every 6th/3rd/2nd. In the NTSC mode this port uses, no
  tick is skipped. (high for the code; that this is the PAL speed correction is inferred.)
- So the logic step is fixed at one 60 Hz tick; when a frame takes longer than a field, the game slows down rather
  than stepping further (consistent with `docs/MKSM.md`'s "frame rate snapping to 30 and 20").

### 3.2 Frame renderer and vblank wait (high)

**`0x2416A0`** (one call per rendered frame; many front-end and fade loops call it too, e.g. the 4-frame flush
`0x1DBA78`):
1. if `*(0x4F4E20)` == 2, restart the previous VIF1 list if one is pending;
2. skeletons of the render list (2.2);
3. `0x24B828`, `0x24D9E8`, D_CTRL, `0x22CE08`, an animation-counter loop over the object table at 0x6683D8
   (count `*(0x668A18)`, speed `+0x19C`, phase `+0x1A0`; inferred: texture/UV animation), ScreenCopy
   register setup through `0x27D6D0(reg, value)` (FRAME_2 0x4E, XYOFFSET_1 0x18, FRAME_1 0x4C...), `0x2281E8`;
4. `0x2F6D58` = font flush (widescreen note), **`0x274690(0x67BA58)`** = frame sync and display/draw buffer
   setup, `0x2F6DD0` clears the font queues, `0x266FD0` x2 = sprite layers (sent with `sceDmaSend`);
5. `*(0x4F5034)`++ (frame counter), `sceDmaSend` of the per-frame GS setup packet at 0x4A5FD0, resets the
   texture-stream counters and kicks the first character texture chain (`0x231768`), `0x236F10`, then starts the
   VIF1 list (0x241E80).

**Frame sync `0x274940`** (from `0x274690`), screen object **0x67BA58**:
- if `screen+4` (0x67BA5C) is set: wait until the vblank counter `*(0x67BA9C)` (incremented by the vsync callback
  **0x26F2A0**) is at least `last + 2` and its parity equals `*(0x67BE24)`: frame mode, 30 pictures a second;
- else (the mode the game uses): toggle the buffer index **`*(0x4F5038)`** and busy-wait until `GS CSR.FIELD`
  (bit 13 of 0x12001000) equals it (`0x224358`/`0x224368` read timers T0/T1 to decide whether to wait at all:
  elapsed below 100 or above 1000 T1 ticks); `*(0x67BE28)` = the vblank count. **One picture per field at 60 Hz,
  drawn for the field it will be shown in.** `0x274690` then sets `screen+0x30/+0x34` to the half-line offset
  (8 = 0.5 px in 12.4) of that field, and `0x24AB50` derives the index from CSR.FIELD the same way and calls
  `0x275870` (PutDispEnv of that buffer) and `0x275270` (PutDrawEnv of the other).
- So: interlaced, **field rendering** (FFMD 1, 640x224 fields in NTSC per `docs/MKSM.md`), double-buffered by
  `*(0x4F5038)`, which also selects the double-buffered packet lists (e.g. `0x231768` and 0x241D78).
- Other vsync paths: `sceGsSyncV` wrapper `0x24D050` (loader and menu waits), CRI's `0x4158D8` (movie/ADX server),
  `0x272E08` (movie swap with `sceGsSwapDBuff`). The vsync callback 0x26F2A0 also counts `*(0x678750)` (used by
  the loader 0x378D08/0x3794B0) and calls the hook `*(0x4FB0C0)`.

Consequence for a native renderer with interpolation: the natural "tick" boundary is one call of `0x1D7738`
(equivalently one call of `0x2F44C8`); world state for a tick is complete when `0x2416A0` has run `0x245A60` for the
render list. Snapshot per tick: actor transforms, bone world matrices (`+0x50` per bone), camera; interpolate between
the last two snapshots at the host's refresh rate. Rendering stays tied to 60 ticks a second of logic.

## 4. 2D (front end, HUD, fonts)

All 2D is EE-built GIF data in the same frame packet (VIF1 DIRECT), or sent with `sceDmaSend` on channel 2; no VU1:

| What | Builder | Texture identity at the draw |
|---|---|---|
| Flash clips (menus, backgrounds, dialogs, loading animations) | `0x373DD0` -> `0x373BA8` -> `0x22F510` (frontend-labels note) | slot from the clip's CRC library entry; TEX0 = `rec+0x230`; key = the CRC |
| Font text (menus, HUD text, hints) | queue `0x37E878`, draw `0x37EA18` -> `0x37EC80`/`0x37EF68` -> `0x37E4B8` (sends with `sceDmaSend`, channel 2) | font record `inst+0x6EF8` (id `inst+0x6ED4`), three instances 0x6CC350, 0x6D4A40, 0x6DD130 |
| Sprite objects (pause panel, HUD pieces, loading screen) | `0x265F50` per object, lists `0x266B10` (VIF1 DIRECT) and layers `0x266FD0` (`sceDmaSend`) | `obj+0x128` -> slot; atlas UVs from `*(0x5D2064)` |
| Rectangles | `0x24BC60` (via `0x22DC98`), `0x2FA260` (via `0x22DF80`) | untextured |
| Full-screen post effects (ScreenCopy: blur, depth-based passes, `docs/MKSM.md` 2026-11-11) | `0x27D6D0` register writes, the `front` VU1 image (0x274690, 0x278E90-0x27D5CC) | render targets, not assets |

## Hook points for step 1 (textures by asset)

Goal: a replacement keyed by the game's own identity, found when the game uploads or binds a texture, so the
renderer (paraLLEl-GS today, a native one later) gets "this VRAM range now holds asset X" instead of having to hash
GS memory.

**Identity**: `(package id, sub-file index)` = `rec+0x240`, plus `rec+0x244` (group) for debugging; for Flash
bitmaps also the clip CRC. Size and format from the record (`+8`, `+0xA`, `+0xC`, `+0x160`). To name files for
modders independently of load order, a content hash of the record's own pixel and palette buffers
(`rec+0x00` with `+0x28` bytes, `rec+0x38` with `+0x24` bytes) is cheap and exact: it is the asset as stored on the
disc, before any swizzle into GS memory, and it does not depend on VRAM placement. Proposed key:
`xxh64(pixels) ^ xxh64(palette)` with `w, h, bpp`, logged next to `rec+0x240`.

**Proposal A (recommended): hook the upload chain builder `0x268900(mgr, chain, rec, last)`.** It is the single
place where every texture's upload is described (BindTexture 0x26B800, the character streaming chains 0x2556F0,
the rebuilds 0x26BB20, 0x26D350, 0x26D418, 0x26DDA0). In an `After` hook, record
`{TBP = rec+0x20, CBP = rec+0x12, PSM = rec+0xC, w, h, id = rec+0x240, key}` and register it with the backend as
"the next IMAGE transfer to `BITBLTBUF.DBP == TBP` is asset `key`". Better still, register by the **EE source
address**: the chain's `REF` tags point at `rec+0x00` and `rec+0x38`, so the runtime's GIF DMA (channel 2) handling
can tag the IMAGE transfer whose data comes from that address with the asset key. The backend then marks the GS
pages it writes as "holding asset `key`" (an asset map beside the page tracker) and, when a draw's TEX0 covers
exactly that TBP0/PSM/TW/TH with the matching CBP, binds the replacement. This replaces the CPU shadow-VRAM and
XXH3-of-GS-blocks work (options A/B of the hd-textures note) for every texture that goes through the manager. Note
the character banks: the same record is re-uploaded every frame with TBP/CBP moved by `*(0x66B920)`, so the map
must be updated per upload, not per load (cheap: one map entry per `0x268900` call).

**Proposal B: hook the binds.** `0x26D5A0(mgr, slot)` (TEX0 for 3D materials, 9 call sites) and `0x26D550`; the
Flash `0x22F510` (reads `rec+0x230`); the sprite path `0x265F50`; the font record. At each, the slot is known, so
the TEX0 about to be written into the packet can be associated with `rec+0x240`. Useful as a cross-check and for a
native renderer later (it is exactly "this draw uses asset X"), but on its own it does not reach the GS draw in
paraLLEl-GS without a side channel, because the TEX0 travels inside the VIF1 list.

**Proposal C (for the native renderer, later): replace `BindTexture`/`0x268900` entirely.** When the native
renderer owns textures, the game's upload can be skipped (keep the record bookkeeping, `+0x14 = 1`) and the texture
created on the host from `rec+0x00`/`rec+0x38` at bind time, keyed by `rec+0x240`/content hash; draws then refer to
the slot. This needs the draw path native too (sections 2.3 and 4), so it is step 2 or later.

**First experiment (diagnostic, small):** `MKSM_TRACE_TEXTURES=1` with an `After` hook on `0x269BB8`
(`{0x00269BB8, 0x00269E90, 0x27BDFF70}`; returns the slot in `$v0`; log id `$a1`, fmt `$a3`, w, h, bpp, the content
key) and on `0x268900` (`{0x00268900, 0x00268D98, 0x27BDFF40}`; log slot `rec+0x18`, TBP, CBP, the caller `$ra`),
one line per new key. Run the front end and one level, then compare the TBP/CBP/size of each logged upload with the
PCSX2 names the current pack matches (`PS2X_HD_TRACE=1`, patch 0087) to build a `PCSX2 name -> asset key` table: that
table lets the existing pack be re-keyed by asset and checks the "every replaced texture goes through the manager"
assumption (exceptions would be textures drawn from render targets or uploaded by `sceGsExecLoadImage`, which the
game uses for some CLUTs per `docs/MKSM.md`).

**Risks**: textures not created by the manager (Flash per-draw uploads in modes 1/2 do go through it; the
`sceGsExecLoadImage` CLUT uploads do not); P2N "upload as CT32" textures change the GS-side format (the asset key
avoids that problem entirely); the PAL/NTSC duplicates of a texture share content, so content keys stay valid for a
future US/JP build if the assets are equal.
