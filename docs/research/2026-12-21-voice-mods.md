# Voice mods: how a replacement voice file can reach the game (2026-12-21)

Static research only (the ELF, Ghidra's pseudo-C in the private map, the toolkit's sources and the disc's headers
read; nothing built or run), for the "Voice mods" item of `docs/QOL.md`. It starts from
`docs/research/2026-12-18-voices-and-subtitles.md` (bank loader 0x3198D0, LoadPartitionHeader 0x26FA78, partition id =
bank slot, the stream start through the glue 0x270E30/0x270F90 and 0x41C6B0) and does not repeat it.
"certain: read" = read in the code or the data; "likely" = inferred.

## 1. The ADXF partition info and how a file's sectors are found

- LoadPartitionHeader 0x26FA78(this 0x678710, slot, fname, topSector, maxFiles 200, allocFlags) allocates
  `((maxFiles + 0x8E) >> 1) * 4` bytes, stores the pointer in `*(0x67874C)[slot]` and calls 0x412570 (ADXF
  load-partition wrapper, ADXF lock 0x414228/0x414240) -> 0x4125F8 -> 0x412688 with that buffer as the partition info,
  ptid = slot, the file name and the top sector, and the 11th argument (the size format) = 0 (`sw $zero, 0x10($sp)`
  at 0x412664). certain: read.
- The callers (0x3198D0 at its two load sites, 0x31BBD8) get `fname` from 0x2121A8 (the archive's name from the table
  0x4D3D00 without its leading backslash: `GAMEDATA.WAD` .. `GAMEDATA.WAK`) and `topSector` from 0x2125C8 (the AFS
  asset's byte offset in that archive / 2048). They then poll 0x26FB70 until the load is done. certain: read.
- ADXF keeps its own table of partition info pointers at 0x550260[ptid] (256 entries, checked by 0x412518); for this
  game it holds the same pointer as 0x67874C[slot]. certain: read.
- Layout of the partition info (size format 0, the one this game uses), filled by 0x412688 and ADXF_GetPtStat
  0x4129B8 from the AFS header. certain: read.

  | offset | field |
  |---|---|
  | +0x00 | 0 (next) |
  | +0x04 | size of the structure in bytes (`n*2 + 0x11C`, rounded down to 4) |
  | +0x08 | file count n (u32), +0x0C the same as u16 |
  | +0x0E | 0, +0x0F size format: 0 = u16 sizes in sectors (this game), 1 = u32 sizes in bytes |
  | +0x10 | the file name the partition lives in, 256 bytes (`GAMEDATA.WAx`) |
  | +0x110 | "dir" handle, 0 here |
  | +0x114 | top sector of the AFS inside that file |
  | +0x118 | u16: the first entry's offset in sectors (AFS header word 2 >> 11) |
  | +0x11A | u16 sizes[n] in sectors (ceil(bytes / 2048), 0x412438); a size of 65536 sectors or more is an error |

- The lookup 0x413FD8(ptid, flid, fnameOut, dirOut, sectorOut, nsctOut, bytesOut) computes
  `sector = +0x114 + u16[+0x118] + sum(sizes[0..flid-1])`, `nsct = sizes[flid]`, `bytes = nsct << 11`, copies the
  256-byte name from +0x10 and the dir from +0x110. There is no per-file offset: every file's place depends on the
  sizes of all files before it. certain: read. The AFS archives on the disc are indeed packed that way (every entry's
  offset = the previous one's end rounded up to 2048; checked on a voice AFS), and the name directory pointer
  {offset, size} follows the entry table at `8 + count*8` (0x30-byte entries, 32-byte name). certain: read.
- Callers of 0x413FD8: ADXF_GetFnameRangeEx 0x413F48 (used by ADXT_StartAfs's body 0x41AEB8 and by the AIX player
  0x42F418), ADXF_OpenAfs's body 0x4131C0, and the nested-partition load in 0x412688. certain: read.
- Consequences for the plan "patch the file's entry in the partition info":
  - There is no entry to point elsewhere: changing sizes[k] moves every later file of the partition (k+1..n-1), and
    changing +0x114 or +0x118 moves all of them. certain: read.
  - Even the whole partition cannot be moved past the archive's end: the stream opens the archive file by its name
    and the DVCI device clamps every read to that file's length (see 2). certain: read.
  - So the redirection must change the file name the stream opens, not the sector numbers. CRI's DVCI has a form
    made for that (next section).

## 2. How the stream data reaches the guest

- Voice start chain (certain: read): glue 0x270E30 (loop flag 0) / 0x270F90 (loop flag 1) -> 0x41C6B0 ->
  0x41C700 -> ACSSND_StartAfs 0x4282E0 (handle +0x38 ptid, +0x3C flid, command type 1) -> ACSSND_Start 0x428ED0 ->
  0x4291C8 (virtual call, type 1) -> 0x433C80 -> ADXT_StartAfs 0x41AE68 (ADXT lock 0x42CA70) -> 0x41AEB8 ->
  0x413F48 -> 0x413FD8. 0x41AEB8 stores in the ADXT handle +0xB4 the name buffer pointer (+0xB0, 256 bytes),
  +0xB8 dir, +0xBC sector, +0xC0 sector count; the ADXT server later calls 0x419378 -> 0x417700/0x417770, which
  keeps in the ADXSTM handle +0x50 the name pointer, +0x54 dir, +0xC the sector offset, +0x14 the sector count,
  +0x10 its bytes. All synchronous from the game's call until 0x41AEB8 returns. AHX is linked (ACSSND_AttachAhx) but
  every stream on the disc is plain ADX (section 4).
- The file device is CRI's DVCI ("DVCI/PS2EE Ver.2.71"), on the EE: dvCiOpen (inside 0x41F6A0, from 0x41F6B8),
  dvCiReqRd 0x41F960, the request queue 0x41DCF8 and its server around 0x41E148/0x41E278, which calls libcdvd's
  sceCdRead 0x467BF0(lsn, nsec, buf, mode). The only other sceCdRead caller is DVCI's file list load (0x420xxx).
  Not the IOP's CDVDSTM (it is loaded but this path does not use it). certain: read.
- dvCiOpen resolves a name with 0x4206C0 into handle +0x20 LSN and +0x24 bytes, then +0x08 = sectors, +0x0C = 0
  (position); a name not found there goes through sceCdSearchFile 0x385F90 (wrapper 0x41F2F8). dvCiReqRd reads
  `min(request, +0x08 - +0x0C)` sectors at LSN `+0x20 + +0x0C`. certain: read.
- **Sector names**: 0x4206C0 treats a name of exactly 17 characters with a '.' at index 8 (0x4205C0) as
  `LLLLLLLL.SSSSSSSS`: two hexadecimal numbers (0x478C10 with base 16), the LSN and the length in sectors (stored as
  sectors << 11), and prints `DVCI: "%s" opened.`. Such a name needs no directory and no sceCdSearchFile. The name
  `DVD-ROM` opens the whole disc (LSN 0, size 0x7FFFFFFF). certain: read. A stream whose name buffer says
  `40000000.0000001A` with sector 0 and count 0x1A therefore reads LSNs 0x40000000..0x40000019 through sceCdRead.
- The runtime side (certain: read):
  - `config/recomp.toml` binds sceCdRead@0x467BF0 (and sceCdSearchFile@0x385F90, sceCdSync, ...) to the runtime's
    stubs; the generated `sub_00467BF0` calls `ps2_stubs::sceCdRead`
    (`ps2x-toolkit/ps2xRuntime/src/lib/Kernel/Stubs/CD.cpp`), which calls `readCdSectors(lbn, sectors, dst, bytes)`
    in `ps2x-toolkit/ps2xRuntime/src/lib/Kernel/Stubs/Helpers/Support.h` (with an argument-order fallback that asks
    `isResolvableCdLbn`). Every EE disc sector read goes through `readCdSectors`.
  - LSN resolution in `readCdSectors`: first the files registered by name (sceCdSearchFile -> `registerCdFile`: each
    file of the extracted disc gets a pseudo LBN range starting at `cdRealSectorsEnd()` = the disc's end rounded up
    to 0x10000, one spare sector between files; this is how `GAMEDATA.WAx` are read), then the disc image
    (`MKSM_ISO`) for LBNs inside it, then the disc map (`game/disc.map` + `disc.sectors`, `runtime/cd_disc_map.h`).
    Anything else fails (zeros and a log line).
  - So a check at the top of `readCdSectors` and `isResolvableCdLbn` for a registered virtual range (for example
    0x40000000 and up: far above the pseudo LBNs, below 0x80000000 so DVCI's signed arithmetic stays positive) can
    serve the sectors from a host buffer. The IOP's own CD reads (`ps2xIOP/src/emulator/imports/iop_cdvd.cpp`,
    `readSectors`) are not on this path.

## 3. Where the game side would hook

- Replace 0x413FD8 (runtime `lookupFunction` + `replaceFunction`, as `scorpionSound3d` does for 0x31B150): call the
  original; if the partition info at 0x550260[ptid] names an AFS whose file `flid` has a replacement, overwrite the
  outputs: the name buffer with `%08X.%08X` (virtual LSN, sectors), dir 0, sector 0, count and bytes of the
  replacement. Nothing in the guest's partition info changes, so the other files keep their places. likely (the
  design; every fact it relies on is read above).
- The file's name: from the partition info itself, +0x10 (archive) and +0x114 (top sector): read that AFS's entry
  table and name directory on the host once per (archive, top sector) and map flid -> stem (`vo_rdn_shared_01`).
  The slot's AFS is already the voice language's copy (0x1DF260), so the same stem is found in each language.
- A narrower alternative: wrap 0x41AEB8 (ADXT only) and rewrite the ADXT handle's +0xB0 name, +0xB8, +0xBC, +0xC0
  after the original returns (the stream opens later, in the ADXT server). likely.

## 4. The ADX format the voices use (certain: read, every ADX header at a sector start of GAMEDATA.WAD..WAK)

- All 8,999 streams: encoding 3 (standard ADX), block 18 bytes, 4 bits, highpass cutoff 500, version 4, flags 0,
  header offset 0x24 (data at 0x28, "(c)CRI" at 0x22), no loop information (a 0x24 header has no room for it).
  No AHX stream (encoding 0x10/0x11) on the disc, although the sound names say `_AHX_`.
- Voices: mono 24,000 Hz (story lines and most streams) and mono 12,000 Hz (combat voices); music stereo 48,000 Hz.
- Header to write (big-endian): `80 00`, `00 24`, `03`, `12`, `04`, channels, rate u32, total samples u32, `01 F4`,
  `04`, `00`, 4 zero bytes, then 2 x s16 per channel at 0x18 (the decoder's starting history; zero in about a third
  of the game's files, so zero with an encoder that starts from zero is valid), zeros up to 0x22, `(c)CRI`.
- Data: per channel 18-byte frames: u16 scale, then 32 signed 4-bit samples (high nibble first);
  `sample = nibble * scale + ((c1 * h1 + c2 * h2) >> 12)`, with `a = sqrt(2) - cos(2*pi*500/rate)`,
  `b = sqrt(2) - 1`, `c = (a - sqrt((a + b)(a - b))) / b`, `c1 = round(c * 8192)`, `c2 = round(-c*c * 4096)`
  (likely: the standard ADX coefficients, as FFmpeg and vgmstream compute them).
- End: every file checked ends with an 18-byte end frame `80 01 00 0E` + 14 zero bytes, then zeros to the next
  2048-byte boundary. certain: read (300 of 300 checked).
- FFmpeg: on Windows the toolkit downloads a full LGPL prebuilt FFmpeg 7.1 (`ps2xRuntime/CMakeLists.txt`,
  System233/ffmpeg-msvc-prebuilt); its avcodec DLL holds the `adpcm_adx` codec name and avformat the `adx` format
  (certain: read; that the encoder is registered too is likely). Its encoder writes a version 3 header with a 0x20
  copyright offset (likely, from FFmpeg's adxenc). The toolkit's other FFmpeg builds are made with only the video decoders the movies need: no ADX encoder there. certain: read.
- So a small own encoder (about 100 lines, writing the game's exact v4 header and end frame) is better: the same on
  every platform, testable in `ps2xTest`. Decoding the modder's file: raylib (already linked) `LoadWave` reads WAV,
  OGG, MP3 and QOA (FLAC is off in its `config.h`), `WaveFormat` resamples and mixes down. certain: read (config.h).

## 5. Longer or shorter than the original

- The stream's length comes from the ADX itself: ADXT stops at the header's sample count / the end frame (likely,
  CRI's ADXT behaviour); the partition size only bounds the bytes read, and with a sector name the bound is the
  replacement's own size. A different length is safe for the stream itself.
- The game knows a line ended through the stream manager (0x37B098 -> glue 0x271048/0x271078 -> ACSSND_GetStat):
  0x318D70 clears the vosound handle 0x518C08 when the stream stops. certain: read.
- **A longer line can make the next scripted line be skipped**: the script command `vosound` 0x3192C8 plays only
  while 0x518C08 is 0 and does not queue; a line started while the previous one still plays is dropped. certain:
  read. Shorter lines are safe here.
- Lip sync ("wuppets", per-frame mouth data of the original take, 0x1CE3C8) keeps the original timing: the mouth
  stops early or moves on in silence. likely.
- The port's subtitles are timed from the original files; a modded line needs its own subtitle text or none.
- Stereo replacements: mix down to mono; the voice ADXT handles were made for the bank's mono streams and a stereo
  file may not fit their work buffers (likely). Keep the original's rate (24 or 12 kHz, read from its header).
- Looping streams (0x270F90, loop flag 1: streamed ambience) restart the same name; a sector name restarts the same
  way. likely.

## Recommended design

- Toolkit (generic, a commit in ps2x-toolkit with a test):
  1. A virtual CD range registry (`runtime/cd_virtual.h`: register LSN range -> shared byte buffer, unregister),
     consulted first by `readCdSectors` and `isResolvableCdLbn` in `Stubs/Helpers/Support.h`; a test that a
     registered range reads back and neighbouring LSNs still go to the files and the disc map.
  2. An ADX encoder (`runtime/adx_encode.h`: PCM s16 mono/stereo, rate, cutoff -> bytes with the v4 0x24 header, end
     frame, padding to 2048), tested by decoding its output back (round trip within a small error).
- Game (`src/mksm_overrides.cpp`, a new `z_voice_mods.cpp` if large):
  1. At start, if `game.voice_mods` is on (not in Classic mode; a launcher row on the Mods page), index
     `Packs/voices/<voice language>/` and `Packs/voices/` (stems -> files).
  2. Replace 0x413FD8: original first; then map (archive +0x10, top +0x114, flid) to a stem through a host-read AFS
     directory cache; if the pack has that stem: decode (raylib), resample to the original's rate, mono, encode, give
     it a fixed virtual range (kept for the session, made once per file), write `LLLLLLLL.SSSSSSSS` into the name
     output and 0/0/S/S<<11 into the other outputs.
  3. `MKSM_TRACE_VOICE_MODS=1` logs each replaced (slot, flid, stem, seconds old/new).
  4. Tools: a launcher or `tools/` listing of the stems with their lengths for modders, and a warning for
     replacements longer than the original.

## Risks

- Longer replacements drop the next `vosound` line (read above); mitigation: tell modders the original length, or
  stop an overrunning replacement when the next `vosound` arrives (wrap 0x3192C8; the stop is 0x318D38).
- Lip sync and subtitle timing follow the original takes.
- The sector-name path in DVCI was read, not run: the first test should play one replaced line and log the
  `DVCI: "..." opened.` print or the runtime's reads of the virtual range.
- First-play cost: decoding and encoding on the game thread at the stream start (a few ms for a 5 s line); prepare
  the pack's files in the background at start if it shows.
- The 553 short voice efforts kept in SPU sound banks (`SF_..._VO_...`) do not stream and are not covered.
