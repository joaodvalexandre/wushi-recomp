# Voices, voice languages, subtitles (2026-12-18)

Static research only (the disc and the code read, nothing run), for three items of `docs/QOL.md` section 5: the
language settings, voice mods and subtitles. Lists made on the way (every AFS file name, every sound name of the
banks, the decoded English text) are kept outside the repository: they come from the game's data.

## Starting facts (from docs/research/2026-12-11-sound-options-and-language.md, 2026-12-14-scorpion-voice.md)
- Disc: GAMEDATA.WAD..WAJ (PWF archive, 7141 assets, ~2.6 GB), FRONT\MOVIES\*.SFD (6 files; one file per movie, but 5 language audio tracks inside, see below), IOP\ (CRI_ADXI.IRX, SNDFI.IRX, SDRDRV.IRX, LIBSD.IRX, CDVDSTM.IRX).
- Language word 0x4E5C08 (0 EN,1 FR,2 IT,3 DE,4 ES); text assets 0x28-0x31 (EWDF, compressed).
- Per-map per-language 12-byte asset table 0x4E1678: callback 0x310388 is ProcessPanelTexture (PanelLoad.cpp): localized PANEL PICTURES (loading/map panels), not voices (corrects the 2026-12-11 guess).
- 3D sound call sub_0031B150 (a0 = 0x6FA978 sound system, a2 = 32-bit hashed sound id). Non-3D sub_00120D80.

## Sound system (Paradox/General/Sound.cpp, 0x3194C8-0x31C1D4) — read in pseudo-C (certain unless marked)
- Manager object 0x6FA978. +0x0C bank count, +0x14 array of 0x18-byte bank slots: +4 bank-info blob, +8 sound
  definitions (0x1C bytes each, count at info+0x18), +0xC random groups {id, n, counter, ids[n]}, +0x10 optional NAME
  table (pointers to C strings following the groups: built when the load flag piVar[1] != 0) -> the bank info carries
  the sound names (to check in data).
- Definition (0x1C): +0 hashed id, +4 sample/stream id, +8 float volume, +0x10 group id (volume category: music
  0x3BD32808, effects 0x85A21827, speech 0x654235B7; table 0x6FA9CC maps a def's +0x10 to {group, gain}), +0x14 u8,
  +0x15 u8 (!=0 = bank sample in SPU RAM via SNDF 0x757590; 0 = STREAMED via stream manager 0x757180), +0x16 stream
  kind (2 -> stream slot *0x519098, else *0x519094), +0x17 3D flag, +0x18 u8.
- Play by id: 0x31B150 (3D; a2 = id; if a3/param_6 < 0 searches every bank's defs for id, else 0x31AA00 = random
  group of that bank (shuffle-bag)). Common worker 0x31A108(def): SNDF play 0x37B9F0/0x37BA18 (id | slot<<24) or
  stream start 0x37AF18 (alloc) + 0x37AFB0/0x37B048(0x757180, h, ?, def+4 file id, def+0x14).
- Streamed-only play 0x319F38 (stream slot *0x51908C). Four stream slots 0x51908C/90/94/98.
- Bank loader 0x3198D0(name?, slot, infoAsset, dataAsset, sampleAsset, flags): asset queue 0x379350 with callbacks
  0x319660 / 0x3194C8 (info), 0x31B980 (data), and the SPU sample upload via 0x370DE8(0x7539D8,...).
- Bank slot names (strings 0x484CC0..): SOUND_BANK_SHARED, _SHARED_VS, _FRONTEND, _PLAYER_1, _PLAYER_2, _ARENA,
  _ARENA_MUSIC, _ARENA_VO, _SHARED_MUSIC, _SHARED_VO, _ENEMY_1.._4, _SCORPION; also SOUND_BANK_CHAR, SOUND_BANK_NULL.
  -> there are dedicated VO banks (ARENA_VO, SHARED_VO).
- Script command names in ELF: vosound, soundeffect, objectsound, audiostreambuffer, audiostreamplay,
  audiostreamdelete, ignoreaudiostreamdelete, fatalitystream, dialogBG, InitDialogAnim, musicoverride.

## Q1/Q2 disc survey (certain: scanned every 0x800 sector of GAMEDATA.WAD..WAJ for ADX headers "80 00 00 24 ... (c)CRI")
- 8,900 ADX streams at sector starts. Unique (md5 of first 8 KB + sample count):
  mono 24 kHz 5,394 clips / 303 min (median 2.35 s, p90 5.9 s, max 140 s) = voices (and some streamed SFX);
  mono 12 kHz 540 / 19 min (only in WAD; median 2.1 s); stereo 48 kHz 163 / 72 min = music; a few others.
  Duplicates are the per-area layout of the archives (same clip copied near each level's data).
- FIVE VOICE LANGUAGES: the same run of lines appears 5 times with slightly different durations, e.g. WAE 0x3849000,
  0x5599000, 0x727A800, 0x8FC6800, 0xAD01800 = (0.84 5.69 0.64 2.23 4.53 2.57 s) / (0.80 5.26 0.64 2.25 4.75 2.55) /
  (0.84 5.80 0.67 2.27 4.50 2.49) / (0.84 5.60 0.64 2.23 4.65 2.29) / (0.88 5.65 0.64 2.23 4.19 2.29): dubbed takes of
  one script (likely). Order of languages inside: to check (see below).

## The voices are named ADX files in CRI AFS partitions (certain: read from the disc)
- 161 AFS archives ("AFS\0" at sector starts) inside GAMEDATA.WA?, each with a name directory (0x30-byte entries):
  9,006 named files. Names: vo_* voices, fx_* streamed effects, mus_* music.
- Kinds by name:
  - player and enemy combat voices: vo_lk_* (Liu Kang), vo_kl_* (Kung Lao), vo_<enemy>_1_* (cor, bdm, dkc, oni, ...),
    vo_sc_* (Scorpion, e.g. vo_sc_come_here), vo_sz_, vo_gr_ (Goro), vo_kt_, vo_ml_, vo_jade_, vo_er_, vo_cg_, vo_jax_,
    vo_brka_ (Baraka), vo_rpt_ (Reptile), vo_sk_ (Shao Kahn?), ...: yells, throws, deaths, "fatality fluff", portal,
    traps (vo_lk_kitana_trap, vo_lk_raiden_shock, vo_lk_goro_struggle). Mono 12 kHz (some 24 kHz), in GAMEDATA.WAD,
    ONE copy each = not localized.
  - story dialogue per area: vo_liukang_<area>_<scene>_<line>.adx (vo_liukang_st_2_01, _wl_1_01, _found_all_01_2,
    _wu_shi_8_01, _nr_1_04, _lf_5_02_1), Raiden's lines vo_rdn_<area>_..., vo_rdn_help_gl_ps2_1 (hints),
    vo_rdn_shared_01.. : mono 24 kHz, FIVE copies each, durations differ per copy = the five dubbed languages.
  - Areas in names: st, wl (Wasteland), found (Foundry), gl, wu_shi, lf (Living Forest), nr, em (+ shared).
- Layout: each area has 5 x (fx AFS + vo AFS) pairs, one pair per language (the fx copies identical); combat voice
  AFS in WAD once. Music mus_* stereo 48 kHz AFS once per area.

## Q2 voice language selection in code (certain: read)
- Bank slots (index = order of the SOUND_BANK_* strings): 0 SHARED, 1 SHARED_VS, 2 FRONTEND, 3 PLAYER_1, 4 PLAYER_2,
  5 ARENA, 6 ARENA_MUSIC, 7 ARENA_VO, 8 SHARED_MUSIC, 9 SHARED_VO, 10-13 ENEMY_1..4, 14 SCORPION.
- Loader 0x3198D0(mgr 0x6FA978, slot, infoAsset, dataAsset, afsAsset, flags, ...): the third asset is the slot's
  AFS partition (0x370DE8 -> LoadPartitionHeader 0x26FA78 -> ADXF partition id = slot, max 200 files).
- Shared banks 0x1D1760: slot 0 (0x23, 0x24, AFS 0x1BA4), slot 9 SHARED_VO (0x25, 0x26, AFS = 0x1DF260(0x1BA5)),
  slot 8 (0x27, AFS 0x1BAA). Level banks 0x1E2038 from the map record: slot 5 (+0x90/+0x94, AFS 0x1DF260(+0x98)),
  slot 6 music (+0x9C..+0xA4, not localized), slot 7 ARENA_VO (+0xA8/+0xAC, AFS 0x1DF260(+0xB0)); also 0x1E51F8.
- **0x1DF260(assetId) = the voice-language switch**: looks the id up in the 18 x 5-word table 0x4E36A0..0x4E3807
  (columns EN, FR, IT, DE, ES by the language word from 0x1E7120) and returns that language's AFS asset; ids not in
  the table are returned unchanged. Rows: shared VO 0x1BA5/1BA6/1BA7/1BA9/1BA8, then per area pairs (arena fx AFS,
  arena VO AFS) e.g. 0x1B3B/3D/3F/43/41 and 0x1B3A/3C/3E/42/40 ..., and 0x1BDE..0x1BE2. Only the AFS (the audio)
  changes; the bank info/data assets (ids, definitions) are shared by all languages.
- Lip sync follows the language too: ProcessLoadedWuppetsWad 0x1CE3C8 (asset of map record +0xB4, loaded by
  0x1D0A10 from 0x1E2690): if the asset is a PWF of PWFs (>= 3 entries) it takes entry [language] (0x1CE518 reads
  0x1E7120). Entries go to 0x5E2D10[] (count 0x5E2EA0); 0x1D67C0 (GameMain) reads them per animation frame
  (u16 frame count + one byte per frame = mouth amount, inferred "wuppets" = puppet mouth data), state 0x5E2EA4+10*i.
- Movies: OPENING/END006/END011/FINAL.SFD carry TEN audio streams: 0xC0-0xC4 = five ADX stereo 48 kHz tracks, 0xC5-0xC9
  = five AC-3 tracks (sync word 0x0B77); MIDWAY/ESRB one ADX track. Picked by language at 0x32ED80: movie record
  +0x19 = localized flag, channel var 0x51DB44 = 0 EN, 1 FR, 2 DE, 3 IT, 4 ES (note DE/IT swapped vs the language
  word), file name per language at record +0/+4/+0xC/+8/+0x10; set by 0x26FE28 mwPlySetAudioCh 0x43E1C0 (ADX) or
  0x43EC30 with ch+5 (AC-3). The earlier note's "movies do not depend on the language" holds for the video only.

## Line ids -> names -> files (certain: decoded and cross-checked)
- Assets are zlib raw-deflate: EWDF header (magic, u32 unpacked size, u32 header length, name), payload inflates
  with zlib -15 (decoder Utility/util_zlib.cpp 0x466090..; EWDF magic checked at 0x4678D4/0x46792C). PWF table: entry
  of asset N at 0x20+(N-0x1E)*8; compressed small assets {sector | hi bits, flags}; big raw ones {virtual offset, size}
  where virtual offset = archive index * 0x19000000 + offset in GAMEDATA.WA[D+index] (checked on 0x1BA5..0x1BA9).
- Bank info asset (e.g. SHARED_VO info 0x25, WAD sector 0x14E): 0x1C header (count at +0x18), defs, random groups,
  then one NAME per def in def order: "VO_SHARED_AHX_VO_SK_LEVEL_19_ADX", "SND_SHARED_SF_FX_...", ....
- Sound id = the game's string hash 0x20CB98 (CRC-32 table 0x4EEA90, init 0, no final xor) of that NAME: 133/133.
- Def +4 = file index in the slot's AFS; the AFS entry is the lower-case name without the bank prefix and "_ADX":
  VO_SHARED_AHX_VO_SK_LEVEL_19_ADX -> file 126 vo_sk_level_19.adx (132/133 match in the EN shared VO AFS), the same
  index in all five language AFS (FR/IT/ES/DE durations differ). Shared VO = Shao Kahn announcer (combo counter,
  "Kitana wins", level numbers, laughs, Test Your Might), Raiden/Kung Lao shared and Ko-op lines (vo_rdn_koop_gen_04).
- So a line can be named stably by its sound name (or the hash id, or AFS file name); all three are recoverable from
  the disc alone, per language.
- Scorpion's four takes resolved (bank CHAR_SCORPION, WAD sectors 0x26602/0x28109, streamed, random group
  0x21D7E28E = {COME_HERE, GET_OVER_HERE, GET_OVER_HERE_1, GET_OVER_HERE_2}): 0x12F19BF6 VO_SC_GET_OVER_HERE (file 1),
  0x24E7FCEE VO_SC_COME_HERE (0), 0xB9A3E56F VO_SC_GET_OVER_HERE_1 (2), 0xFE039FBF VO_SC_GET_OVER_HERE_2 (3): the
  PS2 ids are OpenShao's (closes that open item of 2026-12-14-scorpion-voice.md).
- All bank infos (108 banks, 9,429 defs): names containing _VO_:
  1,175 streamed (AHX/ADX, "+0x15 = 0") and 553 in SPU banks (SF_, short efforts such as
  SND_MAP_SOULTOMBS_16_SF_VO_GHOSTLK_HIT_HRD_1). Localized (5-copy) VO: 732 lines, about 38 min in English:
  vo_sk 155 (Shao Kahn), rdn 105 (Raiden), liukang 90, kunglao 90, mlna 42 (Mileena), jc 29, kit 29, kano 26, brka 26,
  jax 22, yst 19 (young Shang Tsung, guess), scorp 19, rpt 18, erm 16, smoke 15, sz 15, jade 12. Non-localized: 563
  combat/enemy voice files (vo_lk_, vo_kl_, vo_cor_1_, vo_oni_, vo_sc_, ...: yells, deaths, "get over here").

## Q3 text already on the disc (certain for English; the other four languages have the same table layout)
- Decoded the English game text (asset 0x2B, 1,751 strings) and system text (0x2D, 89) with zlib . In-play speech that the game already shows as text: message boxes with a speaker ("Johnny Cage:" 7,
  "Sub-Zero:" 6, "Kitana:" 3, "Raiden:" 4, "Raiden's Voice:", Raiden's unprefixed lines 40-45 about Kitana), and the
  tutorial/hint texts that match Raiden's Goro's Lair help lines (VO_GOROS_LAIR_AHX_VO_RDN_HELP_GL_PS2_1..22: likely
  the spoken form of the hint band; not matched line by line).
- NOT in the text: the in-engine cutscene dialogue (vo_liukang_*, vo_kunglao_*, vo_rdn_<area>_*, Mileena, Kano, ...),
  Shao Kahn's announcer lines, the movies' dialogue. No subtitle table or caption string exists (searched the ELF
  strings: only "dialogBG" (a message-box background) and InitDialogAnim). So subtitles need transcripts (about 730
  localized lines + the movies), keyed by line name; the ~15 boxed lines can be left to the game's own boxes.

## Q4 how a line starts (certain unless marked)
- Every streamed sound (voice lines, streamed fx) goes through the worker 0x31A108(def, slot, ...) (callers 0x31AA00
  random group, 0x31B150 3D by id, 0x31C600/0x31C770 by id): it picks a stream handle (0x37AF18), sets volume/pan
  (0x37B1B0/0x37B1D8/0x37B2F0) and starts it with 0x37AFB0 (callers 0x31A0D4, 0x31A9AC) or 0x37B048 (0x31A56C,
  0x31A6C4, 0x31A82C, 0x31A984) -> 0x270E30 / 0x270F90 (Ps2/Cri glue, object 0x678970) -> 0x41C6B0 (ADXRT start
  from AFS: partition id = bank slot, file id = def+4). Only these two glue functions call 0x41C6B0. The exception is
  0x319F38 (stream slot 0x51908C, called from 0x31C5A8), which uses the same 0x37AFB0.
- Callers seen: script command "vosound" 0x3192C8 (args {sound id, bank hash, condition}; plays via 0x31AA00 or
  0x31C600; one line at a time: handle in 0x518C08; skipped while anim stream 0x6B3320 is pending), "soundeffect"
  0x319168 (3D), the actor event dispatcher 0x347DC0 (combat voices; Scorpion queue), 0x2B6990 (actor hit queue),
  fatality scripts (0x120D80), map triggers 0x371460/0x3724B0, objects. Cutscene dialogue: most likely "vosound"
  from the cinematic scripts (not traced to a cutscene; likely).
- The port already wraps 0x31B150 (src/mksm_overrides.cpp:175-252, `replaceFunction(kSound3dAddress, ...)` calling
  the original): the same pattern fits 0x270E30/0x270F90 (narrowest: slot+file of every stream) or 0x31A108 (has the
  def, hence the hashed id). Stop/end: 0x37B070/0x37B098/0x37B0C0 (glue 0x271048...; to map), or the ADX length.
- Movies: Sofdec decodes the ADX track itself on the EE (the port replaced only the video decode), so the track
  choice at 0x32ED80 works as on the PS2; the movie time for subtitles comes from the port's FFmpeg path or mwPly.

## Recommendations
(a) Subtitles. Key = the line's file stem (e.g. vo_liukang_found_all_01_2), which is stable across languages and is
    what a transcript pack names: Packs/subtitles/<lang>.txt "vo_rdn_shared_01 = Raiden: ...". Hook 0x270E30 and
    0x270F90 (after the original): map (slot, file id) to the stem from the slot's AFS directory (record which AFS
    asset 0x3198D0 loaded per slot; read the AFS name table from the disc on the host, or from guest memory: the
    partition info at *(0x67874C)[slot]), show the text from the start for the ADX length (header samples/rate) or
    until the handle stops; speaker from the stem prefix (rdn = Raiden, sk = Shao Kahn, ...). Movies: a timed
    list per movie (SRT-like) driven by the movie clock. Draw with the existing font/text path at the bottom.
    Main risk: the transcripts (~730 lines + four movies, five languages) do not exist on the disc; someone has to
    write them (English first, from listening); a secondary risk is timing lines split across several files.
(b) Voice pack. Packs/voices/<lang>/<stem>.(wav|ogg|flac), names = the AFS file names (the launcher can list them for modders). Replace at the stream level: either re-encode to ADX (FFmpeg has an
    adpcm_adx encoder; 24 kHz mono for story lines, 12 kHz for combat) and serve it in place of the file's sectors
    (patch that file's size/offset in the slot's partition info and serve a virtual sector range), or mute the
    original stream and mix the replacement on a host voice, following the game's volume/pan calls. The first keeps
    every game behaviour (3D pan, pause, stop, speech volume); the second is simpler. SPU-bank efforts (553 short
    SF_ VO) are out of scope at first. Main risk: the stream path runs through CRI's ADXF/cvFs and the IOP CD
    streaming (CDVDSTM); serving foreign data there needs care with sector counts, and a longer replacement must
    not overrun what the game expects (cutscene timing is driven by animation, not by the audio).
(c) Voice language. The disc already has five dubbed voice sets (EN FR IT DE ES) and five movie tracks; the game
    picks them with the language word. Separate it from the text language: replace 0x1DF260 (table 0x4E36A0, return
    column = voice language), and give the voice language to the two other readers, 0x32ED80 (movie channel; note
    its order EN FR DE IT ES) and 0x1CE518 (lip-sync "wuppets" sub-WAD) - e.g. by wrapping 0x1E7120 and answering
    by return address (jal sites 0x1DF2A4, 0x32ED80, 0x1CE518; $ra = site + 8), or by replacing those functions. Shared VO (slot 9) loads at
    boot (0x1D1760), area VO per level, so a change needs a restart (launcher setting). Classic mode: one choice
    sets text and voice together, which is simply the language word. Main risk: other readers of the word that mix
    audio and text (33 call sites, all classified in the 2026-12-11 note as text/layout/panels except these three):
    a run in each language should confirm the voices change and the text does not.

## Still unknown
- The exact cutscene trigger path (vosound vs anim-stream events) and whether one line = one file always.
- The other four text languages not decoded here (same asset layout; trivially done with the same zlib step).
- Stop/finish functions of the stream glue (0x271048.. 0x271160) not mapped; DE/ES column order verified only on
  the shared VO copies (disc order EN FR IT ES DE, table columns EN FR IT DE ES).

## Done (2026-12-18, later)
Subtitles went another way than (a): the key is the sound id, not the file stem. The sound worker 0x31A108 gets the
definition (a1: +0 the hashed id, +4 the file index, +0x15 zero when streamed), so a hook before it knows the line
without the slot's AFS directory. The pack keeps the stem as a comment; `tools/subtitle_pack.py` maps stems to ids
through the sound names (`<BANK>_AHX_<STEM>_ADX`, hash 0x20CB98 = CRC-32 reflected, init 0, no final xor) and takes
the length from the extracted ADX file of the language's copy. Drawn after the frame update 0x1D7738 with the photo
panel's text path; hidden while the message band 0x196AA0 is built. See docs/MKSM.md (2026-12-18).
