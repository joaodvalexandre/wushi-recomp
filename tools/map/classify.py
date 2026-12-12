#!/usr/bin/env python3
"""Classifies every function of the MKSM ELF (PAL SLES-53524) and groups the game's code into modules.

Input : inventory/functions.tsv  (Ghidra export: entry, name, size, callers, callees, strings)
        the recompiler configuration config/recomp.toml of the recomp repository (names of SDK/libc functions)
Output: inventory/classified.tsv  (entry, ghidra name, proposed name, category, module, size, evidence)
        docs/inventory.md         (method, ranges, totals; regenerated)

Usage : python tools/classify.py [--toml <recomp.toml>] [--no-doc]

How it works (see docs/inventory.md for the reasoning):
  1. REGIONS: address ranges of the linked libraries (Sony SDK, CRI, libc/libm/libgcc, Havok, qhull) found from the
     names in recomp.toml, the version/assert strings the libraries leave behind and the call graph. The linker keeps
     every object file contiguous, so a library is a range.
  2. GAMECODE: the game's own code is the rest. Source-file strings (assert tags such as
     "c:/Projects/Paradox/Ai/ActorManager.cpp") anchor the object files. Between two anchors of the same directory the
     functions are that directory's "other files"; between anchors of different directories they are a "[gap]".
     The first half of the game's code (0x100000-0x201380, Mka/Gamecode) has few anchors: it is split by the role of
     the strings (script command names, menu texts) in GC_TABLE, boundaries approximate.
  3. Names: recomp.toml, Ghidra's own syscall names, CURATED (read in the docs or the pseudo-C), assert tags
     (function-name string next to a source-file string) and the CRI error strings ("E0208.. adxt_Create: ...").
"""
import argparse
import bisect
import collections
import os
import re
import sys

# The repository (docs/map, config/recomp.toml) and the mapping work folder outside it (MKSM_MAP_DIR, by default
# ../mksm-map beside the repository): Ghidra's project and its exports, inventory/functions.tsv and pseudo/, which
# hold the game's code and data and are never committed.
REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ROOT = os.environ.get('MKSM_MAP_DIR') or os.path.join(os.path.dirname(REPO), 'mksm-map')
DEFAULT_TOML = os.path.join(REPO, 'config', 'recomp.toml')

# --------------------------------------------------------------------------------------------------------------------
# 1. library regions: (start, end exclusive, category, module, evidence)
# --------------------------------------------------------------------------------------------------------------------
REGIONS = [
    (0x11C038, 0x11C2C0, 'sony-sdk', 'crt0 (_start: clears bss, SetupThread/SetupHeap, calls main)', 'ELF entry 0x11c038; Ghidra name "entry"; syscalls 0x3c/0x3d'),
    (0x201380, 0x2062A8, 'libc', 'libgcc/libstdc++ runtime (EH, RTTI, soft double)', 'toml names __throw, dpadd, __dynamic_cast...'),
    (0x2062A8, 0x2064D0, 'sony-sdk', 'libgraph (sceGsSyncV, sceGsResetGraph)', 'toml names'),
    (0x2064D0, 0x2076C8, 'sony-sdk', 'libpad', 'toml names scePad*, "libpad:" strings'),
    (0x2076C8, 0x20A3D8, 'libc', 'libm (ceilf, cosf, sinf, atan2f, fmod, sqrtf...)', 'toml names ceilf, cosf, sinf, tanf, atan2f, fmodf, sqrtf, floorf'),
    (0x20A3D8, 0x20C128, 'middleware', 'havok/base (hkMemory.cpp, hkString, hkArray grow)', 'hkMemory.cpp assert tag at 0x20a678/0x20a6e8; 0x20a590 grows an array through the hkMemory vtable (DAT_005b2310), 143 callers; before util_ArrayManager.cpp at 0x20c128; medium confidence'),
    (0x382C70, 0x383140, 'sony-sdk', 'libsdr (sceSdRemote)', 'toml mksm_libsdr_*, "sceSdRemoteInit() RPC bind error"'),
    (0x383140, 0x384408, 'sony-sdk', 'libgraph (sceGs* display/draw env, load image)', 'toml names sceGs*'),
    (0x384408, 0x384A30, 'sony-sdk', 'libdma (sceDma*)', 'toml names, "libdma: sync timeout"'),
    (0x384A30, 0x384CC8, 'sony-sdk', 'libdev (sceDevVu0/Vu1/Vif)', 'toml names'),
    (0x384CC8, 0x385660, 'sony-sdk', 'libpkt (sceGifPk*, sceVif1Pk*)', 'toml names'),
    (0x385660, 0x385BD8, 'sony-sdk', 'libvu0 (sceVu0* matrices)', 'toml names'),
    (0x385BD8, 0x386B88, 'sony-sdk', 'libcdvd (sceCd*)', 'toml names, "Libcdvd bind err" strings'),
    (0x386B88, 0x387C60, 'sony-sdk', 'libmc (sceMc*)', 'toml names, "bind error libmc" strings'),
    # Havok (third-party physics), by the class-name strings of its registration code
    (0x387C60, 0x3931A0, 'middleware', 'havok/dynamics (constraints, entities, rigid bodies, phantoms)', 'hkConstraint/hkRigidBody class-name strings'),
    (0x3931A0, 0x39ACF0, 'middleware', 'havok/world (hkWorld, simulation islands, actions)', '"LtSimulate", "hkWorld", Havok key-code string'),
    (0x39ACF0, 0x3A2000, 'middleware', 'havok/collision-pipeline (broad/narrow phase, jacobians)', '"TtNarrowPhase", "LtBroadPhase", "MiNumJacobians"'),
    (0x3A2000, 0x3AA000, 'middleware', 'havok/shapes (hkShape, box, capsule, convex, mopp, list...)', '"HK_SHAPE_*", hkShape class-name strings'),
    (0x3AA000, 0x3D4000, 'middleware', 'havok/collision-agents (Tt*/Lt*/St* shape-pair agents, mopp, gsk, welder)', '"TtBoxBox", "TtCapsCaps", "LtGsk", "TtConvexWelder"...'),
    (0x3D4000, 0x3DC000, 'middleware', 'havok/character-proxy (hkCharacterProxy)', '"LtupdateCharacter", "hkCharacterProxy"'),
    (0x3DC000, 0x40AB10, 'middleware', 'qhull (convex hull, used by Havok)', '"qhull ..." error/option strings (0x3dc040-0x408f10)'),
    (0x40AB10, 0x40CA60, 'libc', 'libm (floor, sqrt, logf, powf, acosf, rint)', 'toml names'),
    (0x40CA60, 0x40CBB8, 'sony-sdk', 'libscf/romver (GetRomName, IsT10K, sceScfGetLanguage)', 'toml names, "rom0:ROMVER"'),
    (0x40CBB8, 0x412518, 'middleware', 'havok/base (hkPoolMemory, hkString, hkError, hkClass, hkSerializable)', 'hkPoolMemory.h / hkError.cpp / hkClass strings'),
    # CRI middleware (ADX, AHX, AIX, Sofdec), ranges from the version strings; boundaries within +-1 object
    (0x412518, 0x4142F8, 'cri', 'cri/adxf (ADX file partitions, adxf_*)', '"E90408xx ... (adxf_*)" error strings'),
    (0x4142F8, 0x41C000, 'cri', 'cri/adxt (ADX stream player: adxt, adxm, adxb, adxsjd, stmf)', '"ADXT/PS2EE Ver.9.52a" at 0x4142f8'),
    (0x41C000, 0x424000, 'cri', 'cri/cvfs+dvci+srd (file system devices, DVD streaming, ADXRT)', '"cvFsAddDev", "DVCI:", "SRD:", "ADXRT Ver.3020"'),
    (0x424000, 0x428000, 'cri', 'cri/ps2rna (ADX PS2 sound renderer)', '"PS2RNA_*" strings'),
    (0x428000, 0x430000, 'cri', 'cri/acs+ahx (sound handling, AHX/ADXF versions)', '"ACSSND_*", "ACSVHL_*", "ADXF/PS2EE Ver.7.33", "AHX/PS2EE Ver.1.46"'),
    (0x430000, 0x436000, 'cri', 'cri/aixp+htci+acssbaix (AIX streams, HTCI file access)', '"AIXP", "ACSSBAIX_*", "htCi*" strings'),
    (0x436000, 0x444000, 'cri', 'cri/mwply (Sofdec movie player MWPly, MWSFD)', '"CRI-MW", "mwPly*", "MWSFD/PS2EE Ver.3.50"'),
    (0x444000, 0x452000, 'cri', 'cri/sfd (Sofdec stream)', '"CRI SFD/PS2EE Ver.1.958" at 0x4441e8'),
    (0x452000, 0x458000, 'cri', 'cri/sfh+sfx+sud+cft (Sofdec helpers)', '"CRI SFH/SFX/SUD/CFT" version strings'),
    (0x458000, 0x461DB0, 'cri', 'cri/mps+mpv+m2v (MPEG demux/decode)', '"CRI MPS/MPV/M2V" version strings'),
    (0x461DB0, 0x466090, 'cri', 'cri/sndf (sound file)', '"SNDF Ver.2.24b" at 0x4629f0'),
    (0x467BF0, 0x467FF8, 'sony-sdk', 'libcdvd (sceCdRead, sceCdBreak, sceCdGetError)', 'toml names'),
    (0x467FF8, 0x46FA18, 'sony-sdk', 'libmpeg + libipu (sceMpeg*, sceIpu*)', 'toml names sceMpeg*, sceIpu*'),
    (0x46FA18, 0x470DE8, 'middleware', 'havok/misc-instances (hkArray users, COP2 geometry helpers)', 'calls hkArray grow 0x20a590, COP2 code; between libipu and libm log'),
    (0x470DE8, 0x4716A0, 'libc', 'libm (log, log10f)', 'toml names'),
    (0x4716A0, 0x474870, 'cri', 'cri/adxps2-ac3 (Dolby Digital attach)', '"ADXPS2_AttachDolbyDigital", "E0303240x" strings'),
    (0x474870, 0x47FD20, 'libc', 'newlib libc (string, stdio, printf, malloc, mprec)', 'toml names memcmp, strrchr, atoi, gmtime, fiprintf'),
    (0x47FD20, 0x4805B0, 'sony-sdk', 'libkernel syscall stubs', 'Ghidra syscall names (16-byte stubs)'),
    (0x4805B0, 0x487FE0, 'sony-sdk', 'libkernel/libsif/fileio/timer/tty/deci2', 'toml names VSync, sceSif*, sceOpen, sceTty*, InitTLB*'),
    (0x487FE0, 0x489D18, 'libc', 'libgcc (64-bit integer helpers) + libstdc++ new', 'toml names __divdi3.. __udivdi3, __builtin_vec_new'),
    (0x489D18, 0x49B000, 'middleware', 'havok/class-instances (constructors, destructors, agent tables)', 'HavokSDK hkMemory.h string, "TtCapsuleTri", "StGsk"...'),
    (0x564000, 0x566000, 'sony-sdk', 'kernel-mode patch code (IOP reboot / syscall patches)', 'code at 0x5645xx writes kernel addresses 0x8007xxxx'),
]

# Game-owned ranges that are named by hand (category game): (start, end, module, evidence)
MANUAL_GAME = [
    (0x211500, 0x213048, 'Ps2/FileIODrv/FileIODrv.cpp', '"\\GAMEDATA.WAD", "cdrom0:", Init_WAD_Table tag; boundaries approximate'),
    (0x213048, 0x213F08, 'Ps2/Main/PS2Main.cpp', 'PermanentRalphInitialisation/ReturnProgram/skipintro tags; boundaries approximate'),
    (0x213F08, 0x216250, 'Ps2/Math/vector-matrix (VU0 helpers)', 'COP2 code; toml names sceVu0InnerProduct/TransposeMatrix at 0x214098/0x214118 (a game copy, not libvu0 at 0x385660)'),
    (0x216250, 0x21B450, 'Ps2/MemoryCard/mc-save-checks (dialogs, icon.sys)', 'sceMc* callers, "icon.sys", SyncMemCard.cpp at 0x21a768; boundaries approximate'),
    (0x466090, 0x467BF0, 'Utility/util_zlib.cpp (inflate in scratchpad)', 'util_zlib.cpp assert tag at 0x467898; inflate code with fixed Huffman tables, scratchpad 0x70000000'),
]

# --------------------------------------------------------------------------------------------------------------------
# 2. Mka/Gamecode: role table by the strings of each area (start, module, evidence); each runs to the next start
# --------------------------------------------------------------------------------------------------------------------
GC_TABLE = [
    (0x100000, 'Gamecode/scripts-versus-powerups', 'script command names: setspawncolor, stonecolor, VS_player_fall, onvsroundstart'),
    (0x107258, 'Gamecode/fight-state-machine', '"Display Draw/Fight/Round/Winner", "Do Fatality", "Fighting", "Intro Cinematic"'),
    (0x109700, 'Gamecode/character-scripts (Baraka, Kitana, Scorpion, Snake...)', 'DoBarakaMonkStr, kitanafree, startscorp, SNAKE_SOUND'),
    (0x116240, 'Gamecode/object-scripts (bgobjectlink, breakables, containers, triggers)', 'bgobjectlink, break, onbreak, breakcontainer, containervase, deathphase'),
    (0x11FB70, 'Gamecode/newfx_char.cpp', 'c:/Projects/Mka/Source/Gamecode/newfx_char.cpp (end approximate)'),
    (0x120000, 'Gamecode/fatality-scripts', 'randomtrigger, bar1_fat..., fatality, brutalityoff, fatalitystream'),
    (0x12E000, 'Gamecode/FrontEnd/load-game-screen', '"%dh %dm", "%s-%s"; overrides: 0x12e760 footer, 0x12f728 input, 0x1306b0 dialog'),
    (0x130000, 'Gamecode/config-settings (ini dump)', '"%12s = %d", ReturnProgram, SLES_535.24, aspect, language, mastervolscale'),
    (0x131E78, 'Gamecode/FrontEnd/fe_Gallery.cpp', 'c:/Projects/Mka/Source/Gamecode/FrontEnd/fe_Gallery.cpp (0x131e78-0x134510, end approximate)'),
    (0x138000, 'Gamecode/FrontEnd/credits (Kredits)', 'END-OF-FILE, "CREDITS HEADING %d"'),
    (0x13AE98, 'Gamecode/FrontEnd/fe_MainOptionKotentMenu.cpp', 'c:/Projects/Mka/Source/Gamecode/FrontEnd/fe_MainOptionKotentMenu.cpp, DeinitKreditsData'),
    (0x13C000, 'Gamecode/FrontEnd/menus (player select, FE Menu)', '"Player 1 Select", "Player Select", "FE Menu"'),
    (0x148000, 'Gamecode/camera (camera boxes, cinematic camera)', 'camerabox%02d_%02d, CAM_*, PAN_*, SPECIALCAM, play_cincamera'),
    (0x162000, 'Gamecode/script-commands (anim streams, player, tutorial TYM)', 'animstreamplay, applyforce, isoneplayer, addexperience, TYMFail, TYMWin'),
    (0x170000, 'Gamecode/in-game-hud-and-stats', '"%s: +%d %s", "%d X ", experience text'),
    (0x17E000, 'Gamecode/messages-and-minimap-objects', 'messagetext, minimapobj'),
    (0x182158, 'Gamecode/GameDisplay/MiniMapDisplay.cpp', 'c:/Projects/Mka/Source/Gamecode/GameDisplay/MiniMapDisplay.cpp (0x182158-0x182200, extent approximate)'),
    (0x184000, 'Gamecode/GameDisplay (other files)', 'GameDisplay directory, between MiniMapDisplay.cpp and OnScreenDisplay.cpp'),
    (0x18D710, 'Gamecode/GameDisplay/OnScreenDisplay.cpp', 'c:/Projects/Mka/Source/Gamecode/GameDisplay/OnScreenDisplay.cpp (0x18d710-0x18dc08, extent approximate)'),
    (0x190000, 'Gamecode/GameDisplay/stats-and-content-messages', 'GameDisplay directory ("The kontent of this game...", stats "%02d:%02d:%02d")'),
    (0x19E000, 'Gamecode/GameDisplay/PauseMenu.cpp', 'c:/Projects/Mka/Source/Gamecode/GameDisplay/PauseMenu.cpp (0x19fd20-0x1a3df0), "Moves ListBox", "Map Display"'),
    (0x1A4000, 'Gamecode/GameDisplay/SaveGame.cpp', 'c:/Projects/Mka/Source/Gamecode/GameDisplay/SaveGame.cpp (0x1a5888-0x1a7f68), CreateTempSaveBuffer, BESLES-5352x'),
    (0x1A8000, 'Gamecode/debug-menu-and-game-events', '"Warp Player", "Debug List", VSMatchOverList, eventcomplete, gameevent'),
    (0x1B0000, 'Gamecode/pickups-and-spawns', 'spawnexperience, spawnpickup, pickupdoublejump, "Trying to create a pickup"'),
    (0x1B8000, 'Gamecode/weapons', 'broadsword, kama01, staff, sword, weapon_pickup, dropweapon'),
    (0x1C0000, 'Gamecode/unlockables', 'ArenaArtLocked, CharLocked, ConcptArtLocked, unlockendofgame'),
    (0x1C4000, 'Gamecode/weapon-pickup-and-hold', 'weapon_pickup, hooksword01, holdingweapon, weaponhide'),
    (0x1CA000, 'Gamecode/Backgrnd.cpp', 'c:/Projects/Mka/Source/Gamecode/Backgrnd.cpp (0x1cbd48), AllocateArenaSubsMemory (extent approximate)'),
    (0x1CE000, 'Gamecode/Gameload.cpp', 'c:/Projects/Mka/Source/Gamecode/Gameload.cpp (0x1ce3c8-0x1d1b28), ProcessLoaded* tags'),
    (0x1D2000, 'Gamecode/GameMain.cpp', 'c:/Projects/Mka/Source/Gamecode/GameMain.cpp (0x1d3e20), BareSystem_Main, VRAM names'),
    (0x1D8000, 'Gamecode/script-commands (audio streams, game flow)', 'audiostreamplay, disablecontrol, exitgame, Fatalityused'),
    (0x1DE000, 'Gamecode/GameMapSetup.cpp', 'c:/Projects/Mka/Source/Gamecode/GameMapSetup.cpp (0x1de6d0-0x1e50d0), InitLevelAmbientSounds, ProcessMiniMap*'),
    (0x1E8000, 'Gamecode/actor-and-ground-state (footsteps, reactions)', '"Blood ground 2", "Water ground 1", inair, reaction, model names'),
    (0x1F8000, 'Gamecode/misc (end of Gamecode, large function 0x1f8988)', 'after the last anchor of Gamecode'),
    (0x200000, 'Gamecode/misc (end of Gamecode)', 'between the last Gamecode strings and the libgcc block at 0x201380'),
]
GC_END = 0x201380

GAME_START2, GAME_END2 = 0x20C128, 0x382C70   # Utility, Ps2, Platform, Paradox

# Function names to prefer (address -> (name, evidence)). Read in the docs or in the pseudo-C.
CURATED = {
    # renderer map (docs/research/2026-12-12-native-renderer-map.md in wushi-recomp)
    0x11C038: ('_start', 'ELF entry point: crt0 (bss clear, SetupThread, SetupHeap, call main)'),
    0x2131E8: ('main', 'renderer map; PS2Main.cpp ReturnProgram/skipintro'),
    0x21FF08: ('CreateDetachableBoneData', 'BoneDetach.cpp tag'),
    0x230750: ('CreateWorkBuff', 'ps2BasicPrimitives.cpp tag'),
    0x2314E0: ('tgtInitGraphics', 'ps2render.cpp tag'),
    0x23E608: ('Build_Shadows', 'ps2render.cpp tag'),
    0x2453F8: ('Allocate_Spad_Addrs_For_Update', 'ps2render.cpp tag'),
    0x254EF0: ('tgtMakeShadowGeometry', 'ps2Setup.cpp tag'),
    0x255430: ('AssignModelInstance', 'ps2Setup.cpp tag'),
    0x255940: ('Process_Character_Data', 'ps2Setup.cpp tag'),
    0x25A080: ('Process_PME_Model', 'ps2Setup.cpp tag'),
    0x25A408: ('New_Process_Background', 'ps2Setup.cpp tag'),
    0x25B6B8: ('Associate_InstanceModel', 'ps2Setup.cpp tag'),
    0x25CD20: ('New_Process_Character', 'ps2Setup.cpp tag'),
    0x262EA0: ('New_ProcessMesh', 'meshdraw.cpp tag'),
    0x269BB8: ('CreateTexture', 'renderer map'),
    0x269FE0: ('ReadBMPFile', 'TextureManager.cpp tag'),
    0x26A290: ('New_ReadBMPFile', 'TextureManager.cpp tag'),
    0x26A568: ('ReadTGAFile', 'TextureManager.cpp tag'),
    0x26A818: ('ReadP2NFile', 'TextureManager.cpp tag'),
    0x26ABE0: ('New_ReadP2NFile', 'TextureManager.cpp tag'),
    0x26B030: ('ReadPNGFile', 'TextureManager.cpp tag'),
    0x26B800: ('BindTexture', 'TextureManager.cpp tag'),
    0x26C3F8: ('GetVRAMBlock', 'TextureManager.cpp tag'),
    0x26D0B0: ('TextureManager_Constructor', 'TextureManager.cpp tag "Constructor"'),
    0x26D1C8: ('FreeTextureMemory', 'TextureManager.cpp tag'),
    0x26BCA8: ('TexMgr_AllocSlot', 'renderer map section 1.2 (role)'),
    0x26D848: ('TexMgr_GetRecord', 'renderer map section 1.2 (role)'),
    0x26D878: ('TexMgr_FindById', 'renderer map section 1.2 (FindTextureById)'),
    0x26D5A0: ('TexMgr_GetTex0', 'renderer map section 1.2 (role)'),
    0x26D9B8: ('TexMgr_FreeSlot', 'renderer map section 1.2 (role)'),
    0x26DA78: ('TexMgr_FreeGroup', 'renderer map section 1.2 (role)'),
    0x268900: ('BuildGsUploadChain', 'renderer map section 1.3 (role)'),
    0x269E90: ('FillLoadImageRecords', 'renderer map section 1.3 (role)'),
    0x26B408: ('BuildTextureBindPacket', 'renderer map section 1.3 (role)'),
    0x236A48: ('RenderList_AddActor', 'renderer map section 2.2 (role)'),
    0x245A60: ('UpdateBoneWorldMatrices', 'renderer map section 2.2 (role)'),
    0x213F78: ('Vu0_MulMatrix', 'renderer map section 2.2 (role)'),
    0x2AE818: ('GetActorModelInstance', 'renderer map section 2.2 (role)'),
    0x2F44C8: ('InGameRender', 'renderer map section 2.2 (role)'),
    0x22F510: ('FlashDrawShape', 'frontend-labels note (per-shape draw)'),
    0x23E0A0: ('Vu1_UploadProgram', 'recomp docs (VU1 upload routine)'),
    # override module comments (src/mksm_overrides.cpp in wushi-recomp)
    0x26FEA8: ('Movie_Step', 'override comment: per-frame step of the movie player'),
    0x270038: ('Movie_FrameLoop', 'override comment: movie frame loop'),
    0x218EA0: ('MemCard_StartUp', 'override comment'),
    0x216EE0: ('MemCard_AutosaveNoticeBox', 'override comment'),
    0x217508: ('MemCard_CheckingSaveDataBox', 'override comment'),
    0x2171E0: ('MemCard_LoadingDataBox', 'override comment'),
    0x218220: ('MemCard_CreateSaveQuestionBox', 'override comment'),
    0x319CB8: ('FrontEnd_PresentFrame', 'override comment: the message box frame / front end frame'),
    0x2F9808: ('MessageBox_Build', 'override comment: builds system messages'),
    0x24D050: ('SyncV_Wrapper', 'override comment: sceGsSyncV(0) and return'),
    0x227378: ('PickLanguage', 'override comment'),
    0x1CFB98: ('Text_QueueLoad', 'override comment: queues the game text and system messages'),
    0x1CFDD8: ('Text_LoadGameText', 'override comment: loader of the game text'),
    0x1CFFA8: ('Text_LoadSystemMessages', 'override comment'),
    0x1E7158: ('Text_Get', 'override comment: returns one game string by id (strings "UNDEFINED TEXT")'),
    0x20CC20: ('Crc32', 'override comment: save file CRC-32'),
    0x1A6680: ('Save_BuildEmptySlot', 'override comment'),
    0x12F728: ('LoadGameScreen_Input', 'override comment'),
    0x1306B0: ('LoadGameDialog_Input', 'override comment'),
    0x12E760: ('LoadGameScreen_Footer', 'override comment'),
    0x23CB98: ('Bone_ParentWalk', 'override comment'),
    0x23CA20: ('Bone_ParentWalk2', 'override comment'),
    # pseudo-C read (leaf routines with very many callers)
    0x474AC4: ('memset', 'pseudo-C: byte splat fill, 157 callers'),
    0x47491C: ('memcpy', 'pseudo-C: 32-byte block copy, 43 callers'),
    0x474888: ('memcmp', 'toml name'),
    0x474F28: ('strcmp', 'pseudo-C: two-pointer compare with word tricks'),
    0x475074: ('strcpy', 'pseudo-C: two pointers, word copy with zero-byte test'),
    0x47518C: ('strlen', 'pseudo-C: one pointer, zero-byte search'),
    0x475650: ('strncpy', 'pseudo-C: (dst, src, n) used with 300 as size by the memory card code'),
    0x475BC8: ('sprintf', 'pseudo-C: builds a string FILE on the stack, calls the formatter'),
    0x476AC8: ('__assert', 'pseudo-C: used by the assert tags (file, line, expr); string "assertion failed"'),
    0x20F2D0: ('GameMem_Alloc', 'pseudo-C: (heap id & 0x7f, size, align, file tag, function tag, line) per-heap allocator; 158 callers'),
    0x20F9C8: ('GameMem_MemSet', 'pseudo-C: memset variant guarded by DAT_004ef704'),
    0x210058: ('GameMem_MemCpy', 'pseudo-C: memcpy variant guarded by DAT_004ef704'),
    0x211378: ('PxNewFunction', 'util_New.cpp tag; calls GameMem_Alloc'),
}

# toml names that are wrong or generic (the analyzer's labels): ignored
TOML_IGNORE = {'_InitSys', 'eh_context_free', 'std', 'mksm_resume_16e364'}
TOML_KEEP_INITSYS = {0x4864E8}

SRC_RE = re.compile(r'\.(cpp|c)"?$')
IDENT_RE = re.compile(r'^"([A-Za-z_][A-Za-z0-9_]*)"$')
CRI_ERR_RE = [re.compile(r'^"E[0-9A-Z]{6,12}[ :]+\(?([A-Za-z_][A-Za-z0-9_]+) ?:'),
              re.compile(r'^"E[0-9A-Z]{6,12}:.*\(([A-Za-z_][A-Za-z0-9_]+)\)"$')]


def load_rows():
    rows = []
    with open(os.path.join(ROOT, 'inventory', 'functions.tsv'), encoding='utf8') as f:
        next(f)
        for line in f:
            p = line.rstrip('\n').split('\t')
            while len(p) < 6:
                p.append('')
            rows.append({'addr': int(p[0], 16), 'ghidra': p[1], 'size': int(p[2]), 'callers': int(p[3]),
                         'callees': p[4], 'strings': [s for s in p[5].split('|') if s]})
    return rows


def load_toml(path):
    names = {}
    try:
        text = open(path, encoding='utf8').read()
    except OSError:
        print('warning: %s not found, no toml names' % path, file=sys.stderr)
        return names
    for n, a in re.findall(r'"([^"@\s]+)@0x([0-9A-Fa-f]+)"', text):
        if n.startswith('mksm_ptr') or n in TOML_IGNORE:
            continue
        names[int(a, 16)] = n
    return names


def region_of(a):
    for s, e, cat, mod, ev in REGIONS:
        if s <= a < e:
            return cat, mod, ev
    return None


def manual_of(a):
    for s, e, mod, ev in MANUAL_GAME:
        if s <= a < e:
            return mod, ev
    return None


def gc_of(a):
    if not (0x100000 <= a < GC_END):
        return None
    i = bisect.bisect_right([t[0] for t in GC_TABLE], a) - 1
    return GC_TABLE[i][1], GC_TABLE[i][2]


def source_strings(r):
    out = []
    for s in r['strings']:
        s2 = s.strip('"')
        if SRC_RE.search(s) and ('/Projects/' in s2 or s2.endswith('.cpp')):
            if 'HavokSDK' in s2 or s2 == 'hkGeometryUtil.cpp':
                continue
            out.append(s2.replace('c:/Projects/', '').replace('/Projects/', ''))
    return out


def classify(rows, toml):
    for r in rows:
        r['sources'] = source_strings(r)
    # anchors in the Utility/Ps2/Platform/Paradox range
    anchors = []
    for r in rows:
        a = r['addr']
        if GAME_START2 <= a < GAME_END2 and r['sources'] and not manual_of(a):
            anchors.append((a, r['sources'][0]))
    for ms, me, mmod, _ in MANUAL_GAME:
        if GAME_START2 <= ms < GAME_END2:
            anchors.append((ms, mmod))
            anchors.append((me - 1, mmod))
    anchors.sort()
    spans = []   # [first, last, file]
    for a, f in anchors:
        if spans and spans[-1][2] == f:
            spans[-1][1] = a
        else:
            spans.append([a, a, f])
    span_starts = [s[0] for s in spans]

    def dirof(f):
        return f.rsplit('/', 1)[0] if '/' in f else f

    def module2(a):
        # returns (module, evidence)
        i = bisect.bisect_right(span_starts, a) - 1
        if i >= 0 and spans[i][0] <= a <= spans[i][1]:
            return spans[i][2], 'inside the span of the assert-tag anchors of that file'
        prev = spans[i] if i >= 0 else None
        nxt = spans[i + 1] if i + 1 < len(spans) else None
        if prev and nxt:
            da, db = dirof(prev[2]), dirof(nxt[2])
            if da == db or da.startswith(db + '/') or db.startswith(da + '/'):
                top = da if len(da) <= len(db) else db
                return '%s (other files, after %s)' % (top, os.path.basename(prev[2]).split(' ')[0]), 'gap between %s and %s, same directory tree' % (
                    os.path.basename(prev[2]), os.path.basename(nxt[2]))
            return '[gap] %s .. %s' % (prev[2], nxt[2]), 'gap between anchors of different directories: files unknown'
        if prev:
            return '%s (other files, after %s)' % (dirof(prev[2]), os.path.basename(prev[2]).split(' ')[0]), 'after the last anchor %s' % os.path.basename(prev[2])
        return '[gap] .. %s' % nxt[2], 'before the first anchor %s' % os.path.basename(nxt[2])

    # name candidates from assert tags
    tag_names = collections.defaultdict(list)
    for r in rows:
        if r['sources']:
            ids = [IDENT_RE.match(s).group(1) for s in r['strings'] if IDENT_RE.match(s)]
            ids = [i for i in ids if i not in ('paradox',)]
            if len(set(ids)) == 1:
                tag_names[ids[0]].append(r['addr'])

    out = []
    for r in rows:
        a = r['addr']
        cat = mod = ev = None
        reg = region_of(a)
        man = manual_of(a)
        if reg:
            cat, mod, ev = reg
            ev = 'region: ' + ev
        elif man:
            cat, (mod, ev) = 'game', man
            ev = 'manual range: ' + ev
        elif 0x100000 <= a < GC_END:
            cat = 'game'
            mod, ev = gc_of(a)
            ev = 'role table (approximate boundaries): ' + ev
        elif GAME_START2 <= a < GAME_END2:
            cat = 'game'
            mod, ev = module2(a)
            # Havok glue inside the game's range
            if any('HavokSDK' in s for s in r['strings']):
                cat, mod, ev = 'middleware', 'havok/base (hkMemory.cpp)', 'HavokSDK/hkMemory.cpp assert tag in the Utility range'
        else:
            cat, mod, ev = 'unknown', 'unclassified', 'outside every known range'
        # names
        name, nev = '', ''
        if a in CURATED:
            name, nev = CURATED[a]
        elif not r['ghidra'].startswith(('FUN_', 'thunk_')):
            name, nev = r['ghidra'], 'Ghidra name (syscall stub or known signature)'
        elif a in toml and (toml[a] != '_InitSys' or a in TOML_KEEP_INITSYS):
            name, nev = toml[a], 'recomp.toml'
        else:
            cands = []
            for s in r['strings']:
                for rx in CRI_ERR_RE:
                    m = rx.match(s)
                    if m:
                        cands.append(m.group(1))
            if cat == 'cri' and len(set(cands)) == 1:
                name, nev = cands[0], 'CRI error string names the function'
            elif cat == 'game' and r['sources']:
                ids = [IDENT_RE.match(s).group(1) for s in r['strings'] if IDENT_RE.match(s)]
                ids = [i for i in ids if i != 'paradox']
                if len(set(ids)) == 1:
                    n = ids[0]
                    name = n if len(tag_names[n]) == 1 else '%s_%08x' % (n, a)
                    nev = 'assert tag string "%s" next to %s' % (n, os.path.basename(r['sources'][0]))
        if not name and not nev:
            pass
        e = ev
        if name:
            e = '%s | name: %s' % (e, nev)
        if r['strings']:
            e += ' | str: ' + ' '.join(r['strings'][:2])[:80]
        r.update(cat=cat, module=mod, evidence=e, name=name)
        out.append(r)
    return out


def write_tsv(rows):
    path = os.path.join(ROOT, 'inventory', 'classified.tsv')
    with open(path, 'w', encoding='utf8', newline='') as f:
        f.write('entry\tghidra_name\tproposed_name\tcategory\tmodule\tsize\tevidence\n')
        for r in rows:
            f.write('%08x\t%s\t%s\t%s\t%s\t%d\t%s\n' % (r['addr'], r['ghidra'], r['name'], r['cat'], r['module'],
                                                       r['size'], r['evidence'].replace('\t', ' ')))
    return path


def stats(rows):
    cat = collections.OrderedDict()
    mods = collections.OrderedDict()
    for r in rows:
        c = cat.setdefault(r['cat'], [0, 0])
        c[0] += 1
        c[1] += r['size']
        key = (r['cat'], r['module'])
        m = mods.setdefault(key, {'n': 0, 'size': 0, 'lo': r['addr'], 'hi': r['addr'] + r['size'], 'named': 0})
        m['n'] += 1
        m['size'] += r['size']
        m['lo'] = min(m['lo'], r['addr'])
        m['hi'] = max(m['hi'], r['addr'] + r['size'])
        if r['name']:
            m['named'] += 1
    return cat, mods


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--toml', default=DEFAULT_TOML)
    ap.add_argument('--no-doc', action='store_true')
    args = ap.parse_args()
    rows = load_rows()
    toml = load_toml(args.toml)
    rows = classify(rows, toml)
    print('wrote', write_tsv(rows))
    cat, mods = stats(rows)
    total_n = sum(c[0] for c in cat.values())
    total_s = sum(c[1] for c in cat.values())
    print('%-12s %6s %9s' % ('category', 'funcs', 'bytes'))
    for k, (n, s) in cat.items():
        print('%-12s %6d %9d' % (k, n, s))
    print('%-12s %6d %9d' % ('total', total_n, total_s))
    gm = [k for k in mods if k[0] == 'game']
    print('game modules:', len(gm))
    named = sum(1 for r in rows if r['name'])
    print('named functions:', named)
    if not args.no_doc:
        import inventory_doc  # noqa: F401  (tools/inventory_doc.py writes docs/inventory.md)
        inventory_doc.write(rows, cat, mods, REGIONS, MANUAL_GAME, GC_TABLE)


if __name__ == '__main__':
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    main()
