// Game override module for MKSM (PAL, SLES-53524), compiled into ps2EntryRunner next to the
// generated code (scripts\build.ps1 copies src\*.cpp into ps2x-toolkit\ps2xRuntime\src\runner).
//
// The runtime applies it when the booted ELF is named SLES_535.24 and its entry point is 0x0011C038. Everything
// specific to this game (address bindings, replacements, diagnostics) goes here; the runtime itself stays generic.
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <cmath>
#include <random>
#include <map>
#include <set>
#include <atomic>
#include <mutex>
#include <windows.h>
#include <shlobj.h> // SHGetKnownFolderPath (Photo Mode's folder)
#undef small        // rpcndr.h's, a name of ours
#include <dbghelp.h>
#include <tlhelp32.h>
#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#endif
#include "game_overrides.h"
#include "ps2_runtime.h"
#include "runtime/ee_scheduler.h"
#include "ps2x/iop/iop_types.h"
#include "runtime/gs/gs_types.h"
#include "ps2_host_aspect.h"
#include "ps2_frame_counter.h"
#include "ps2_host_pacing.h"
#include "menu_mouse.h"
#include "button_map.h"
#include "text_pack.h"
#include "presence_state.h"
#include "settings_live.h"
#include "settings_file.h"
#include "runtime/gs/gs_texture_replacements.h"
#include "runtime/gs/gs_texture_overlay.h"
#include "runtime/gs/gs_native_backend.h"
#include "runtime/ps2_pad.h"
#include "runtime/ps2_pad_bindings.h"
#include "runtime/ps2_pad_script.h"
#include "ps2_picture_shots.h"
#include "ps2_picture_filter.h"
#include "runtime/ps2_bringup_trace.h"
#include "ps2_vu_translated.h"

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <cwchar>
#include <ctime>
#include <string>
#include <string_view>
#include <span>
#include <thread>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <filesystem>
#include <io.h>
#include <cctype>
#include <memory>

// the runtime's PNG reader (gs_png_decode.cpp): the prompt icons
bool ps2xDecodePngRgba8(const std::string &path, std::vector<uint8_t> &pixels, uint32_t &width, uint32_t &height);

namespace ps2_stubs
{
    // The runtime's pad override (Kernel/Stubs/Pad.cpp), used by holdGamePad.
    void setPadOverrideState(uint16_t buttons, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry);
    void clearPadOverrideState();
    // patches/0081: an override of one port only
    void setPadPortOverrideState(int port, uint16_t buttons, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry);
    void clearPadPortOverrideState(int port);
}

// The VU1 and VU0 programs translated ahead of time in place of the interpreter (MKSM_VU1, MKSM_VU0): the runtime
// component ps2xVuTranslator (patches/0125), glue/ps2_vu_translated.h.
// trace_gs_dump.cpp: records the GIF packets of a range of vertical blanks (MKSM_GS_DUMP).
void mksmInstallGsDump(PS2Runtime &runtime);
// raylib (linked into the runner): the audio device and its master volume, used by MKSM_VOLUME.
extern "C" bool IsAudioDeviceReady(void);
extern "C" void SetMasterVolume(float volume);

namespace
{
    uint32_t readU32(const uint8_t *rdram, uint32_t address)
    {
        uint32_t value = 0;
        std::memcpy(&value, rdram + (address & 0x1FFFFFFFu), sizeof(value));
        return value;
    }

    void writeU32(uint8_t *rdram, uint32_t address, uint32_t value)
    {
        std::memcpy(rdram + (address & 0x1FFFFFFFu), &value, sizeof(value));
    }

    // sbrk (0x4807F0) of the game's C library: one EndOfHeap syscall between DI and EI per call. At boot the game
    // looks for its largest allocatable block by calling malloc with a size that starts at 0x1FF0000 minus the
    // heap start and goes down 4 bytes at a time until a call succeeds. The runtime ends the heap at 0x1F00000
    // (its own guest pools sit above), so the search makes about a quarter of a million failing calls: 18 s of
    // boot through the syscall path. Served natively, with the same break pointer, errno and limit (the game's heap
    // end, EndOfHeap's), it is instant.
    constexpr uint32_t kSbrkAddress = 0x004807F0u;
    constexpr uint32_t kSbrkFirstWord = 0x27BDFFC0u;  // addiu sp, sp, -0x40
    constexpr uint32_t kSbrkStatusWord = 0x40116000u; // mfc0 s1, Status (at +0x14)
    constexpr uint32_t kHeapBreakAddress = 0x00564294u; // the C library's current break
    constexpr uint32_t kImpurePtrAddress = 0x00563A7Cu; // newlib _impure_ptr; errno is its first field
    constexpr uint32_t kErrnoNoMemory = 12u;

    void hostSbrk(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ctx->pc = getRegU32(ctx, 31);
        const uint32_t increment = getRegU32(ctx, 4);
        const uint32_t current = readU32(rdram, kHeapBreakAddress);
        const uint32_t next = current + increment; // 32-bit wrap, as the original
        if (runtime->gameHeapLimit() < next)
        {
            const uint32_t reent = readU32(rdram, kImpurePtrAddress);
            if (reent != 0u)
                writeU32(rdram, reent, kErrnoNoMemory);
            setReturnU32(ctx, 0xFFFFFFFFu);
            return;
        }
        writeU32(rdram, kHeapBreakAddress, next);
        setReturnU32(ctx, current);
    }

    // MKSM_SKIP_MOVIES=1 skips the CRI Sofdec movies (c:/Projects/Ps2/Cri/movie.cpp in the game), which play since
    // patches 0072 and 0073: for test runs whose pad scripts expect the boot without the Midway logo. The player's
    // frame loop (0x270038) leaves when the word at offset 0x1EC of the player object is 1, then tears the movie
    // down as on a normal stop; the per-frame step (0x26FEA8) is wrapped to set that word.
    constexpr uint32_t kMovieStepAddress = 0x0026FEA8u;
    constexpr uint32_t kMovieStepFirstWord = 0x27BDFF20u; // addiu sp, sp, -0xe0
    constexpr uint32_t kMovieStopFlagOffset = 0x1ECu;
    PS2Runtime::RecompiledFunction g_originalMovieStep = nullptr;
    uint32_t g_moviesSkipped = 0;
    std::atomic<bool> g_skipMovies{false}; // the PC settings change it while the game runs (mksm_live)

    int64_t menuClockMs();
    std::atomic<int64_t> g_movieStepAt{-1000000}; // the movie player's last step (menuClockMs): a movie plays
    void skippingMovieStep(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        g_movieStepAt = menuClockMs();
        if (!g_skipMovies.load(std::memory_order_relaxed))
        {
            g_originalMovieStep(rdram, ctx, runtime);
            return;
        }
        const uint32_t player = getRegU32(ctx, 4);
        if (ctx->pc == kMovieStepAddress && player != 0u && (player & 0x1FFFFFFFu) < 0x02000000u - 0x200u)
        {
            if (readU32(rdram, player + kMovieStopFlagOffset) != 1u && g_moviesSkipped < 64u)
                std::fprintf(stderr, "[mksm] movie skipped (player 0x%08X)\n", player);
            ++g_moviesSkipped;
            writeU32(rdram, player + kMovieStopFlagOffset, 1u);
        }
        g_originalMovieStep(rdram, ctx, runtime);
        if (player != 0u && (player & 0x1FFFFFFFu) < 0x02000000u - 0x200u)
            writeU32(rdram, player + kMovieStopFlagOffset, 1u);
    }

    // Scorpion Unfiltered (MKSM_SCORPION_UNFILTERED=1, game.scorpion_unfiltered; the idea from OpenShao, our own
    // code; docs/research/2026-12-14-scorpion-voice.md): Scorpion's combat voice has four takes, two common
    // (0x12F19BF6, 0x24E7FCEE) and two rare explicit ones (0xB9A3E56F, 0xFE039FBF). The animation event dispatcher
    // (0x347DC0) queues the takes on the actor (count byte +0x236B, ids from +0x2404) and plays one through the 3D sound
    // call 0x31B150 (id in $a2) at 0x34A59C; when the queue starts with Scorpion's first take, the option draws the
    // take instead, 5 / 5 / 50 / 40 % among the four that are queued. MKSM_TRACE_SCORPION=1 logs the queue at each such
    // call ([mksm-scorpion]).
    constexpr uint32_t kSound3dAddress = 0x0031B150u;
    constexpr uint32_t kVoiceQueueReturn = 0x0034A5A4u; // after the jal at 0x34A59C
    constexpr uint32_t kScorpionTakes[4] = {0x12F19BF6u, 0x24E7FCEEu, 0xB9A3E56Fu, 0xFE039FBFu};
    constexpr int kUnfilteredWeights[4] = {5, 5, 50, 40};
    PS2Runtime::RecompiledFunction g_originalSound3d = nullptr;
    std::atomic<bool> g_scorpionUnfiltered{false};
    bool g_traceScorpion = false;

    void scorpionSound3d(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (ctx->pc == kSound3dAddress && getRegU32(ctx, 31) == kVoiceQueueReturn &&
            (g_traceScorpion || g_scorpionUnfiltered.load(std::memory_order_relaxed)))
        {
            const uint32_t actor = getRegU32(ctx, 18); // $s2 in the dispatcher
            const uint32_t id = getRegU32(ctx, 6);
            if (actor >= 0x00100000u && actor < 0x02000000u - 0x2500u)
            {
                const uint32_t count = std::min<uint32_t>(rdram[actor + 0x236Bu], 16u);
                uint32_t queued[16] = {};
                for (uint32_t i = 0; i < count; ++i)
                    queued[i] = readU32(rdram, actor + 0x2404u + 4u * i);
                uint32_t chosen = id;
                if (g_scorpionUnfiltered.load(std::memory_order_relaxed) && count > 0 && queued[0] == kScorpionTakes[0])
                {
                    int total = 0;
                    bool present[4] = {};
                    for (int take = 0; take < 4; ++take)
                        for (uint32_t i = 0; i < count && !present[take]; ++i)
                            if (queued[i] == kScorpionTakes[take])
                            {
                                present[take] = true;
                                total += kUnfilteredWeights[take];
                            }
                    static std::mt19937 random{std::random_device{}()};
                    int roll = std::uniform_int_distribution<int>(0, std::max(total, 1) - 1)(random);
                    for (int take = 0; take < 4; ++take)
                        if (present[take] && (roll -= kUnfilteredWeights[take]) < 0)
                        {
                            chosen = kScorpionTakes[take];
                            break;
                        }
                    ctx->r[6] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(chosen)));
                }
                if (g_traceScorpion)
                {
                    std::string list;
                    for (uint32_t i = 0; i < count; ++i)
                    {
                        char word[12];
                        std::snprintf(word, sizeof word, " %08X", queued[i]);
                        list += word;
                    }
                    std::fprintf(stderr, "[mksm-scorpion] actor 0x%08X plays %08X%s%08X, queue%s\n", actor, id,
                                 chosen != id ? " -> " : "", chosen != id ? chosen : 0u, list.c_str());
                }
            }
        }
        g_originalSound3d(rdram, ctx, runtime);
    }

    void installScorpionUnfiltered(PS2Runtime &runtime)
    {
        const char *flag = std::getenv("MKSM_SCORPION_UNFILTERED");
        g_scorpionUnfiltered = flag && *flag == '1';
        const char *trace = std::getenv("MKSM_TRACE_SCORPION");
        g_traceScorpion = trace && *trace == '1';
        g_originalSound3d = runtime.lookupFunction(kSound3dAddress);
        if (!g_originalSound3d || !runtime.replaceFunction(kSound3dAddress, scorpionSound3d))
            std::fprintf(stderr, "[mksm] Scorpion's voice pick could not be installed\n");
        else if (g_scorpionUnfiltered)
            std::fprintf(stderr, "[mksm] Scorpion Unfiltered: his rare lines are frequent\n");
    }

    void installMovieSkip(PS2Runtime &runtime)
    {
        // installed in any case, so that the PC settings can turn the skip on and off while the game runs
        const char *flag = std::getenv("MKSM_SKIP_MOVIES");
        g_skipMovies = flag && *flag == '1';
        const uint8_t *rdram = runtime.memory().getRDRAM();
        if (readU32(rdram, kMovieStepAddress) != kMovieStepFirstWord)
        {
            std::fprintf(stderr, "[mksm] movie player step not found at 0x%08X, movies are not skipped\n", kMovieStepAddress);
            return;
        }
        g_originalMovieStep = runtime.lookupFunction(kMovieStepAddress);
        if (!g_originalMovieStep || !runtime.replaceFunction(kMovieStepAddress, skippingMovieStep))
        {
            std::fprintf(stderr, "[mksm] movie skip could not be installed\n");
            return;
        }
        if (g_skipMovies)
            std::fprintf(stderr, "[mksm] movies are skipped (MKSM_SKIP_MOVIES=1)\n");
    }

    // A wrapped game function with its resume entries: the runtime resumes a function suspended at a call through
    // the entry of the instruction after the call, which runs the same generated function. `after` work is done once
    // the call that entered at the start returns to its caller.
    struct GuestHook
    {
        uint32_t address;
        uint32_t end; // the next function
        uint32_t firstWord;
        const char *name;
        PS2Runtime::RecompiledFunction original;
        uint32_t pendingReturn;
        bool installed = false; // set by either installGuestHook
    };

    bool installGuestHook(PS2Runtime &runtime, GuestHook &hook, PS2Runtime::RecompiledFunction wrapper)
    {
        if (readU32(runtime.memory().getRDRAM(), hook.address) != hook.firstWord)
        {
            std::fprintf(stderr, "[mksm] %s not found at 0x%08X\n", hook.name, hook.address);
            return false;
        }
        // with its resume entries (patches/0075)
        if (runtime.replaceFunctionWithResumes(hook.address, hook.end, wrapper, &hook.original) == 0u)
        {
            std::fprintf(stderr, "[mksm] %s could not be wrapped\n", hook.name);
            return false;
        }
        hook.installed = true;
        return true;
    }

    // A hook of before/after callbacks: the runtime's hookFunction (patches/0115) wraps the function and runs them
    bool installGuestHook(PS2Runtime &runtime, GuestHook &hook, void (*before)(uint8_t *, R5900Context *),
                          void (*after)(uint8_t *, R5900Context *))
    {
        PS2Runtime::FunctionHook request;
        request.address = hook.address;
        request.end = hook.end;
        request.firstWord = hook.firstWord;
        request.name = hook.name;
        request.before = before;
        request.after = after;
        if (!runtime.hookFunction(request))
            return false;
        hook.installed = true;
        return true;
    }

    // The save data is checked without message boxes (the user's request): the checks run as before, only their
    // dialogs are not built. The memory card start-up 0x218EA0 calls 0x216EE0, which only builds the autosave notice ("... uses
    // an Autosave feature ... Press X to continue", system message 81; 0x2F9808) and returns, and the boot's checks
    // call 0x217508 ("Checking save data", message 48) and 0x2171E0 ("Loading data", message 20, its one caller
    // 0x219A88 and 0x219EA4's). No caller uses what they return. A box is built again every frame while it is up
    // (the boot: about 240 frames of checking, 180 of loading). None of the three is shown, at boot or on Load Game.
    // MKSM_BOOT_MESSAGES=1 keeps them (the older pad scripts press Cross on the notice).
    // On the first start there is no save: the game asks "No MKSM save data found. Do you wish to create save data
    // and save now?" (system message 69, built by 0x218220 every frame while it is up; it returns 0x3F4 once Yes is
    // chosen, and its five callers 0x21F37C .. 0x21FCB4 then go on to create the save). The question is answered Yes
    // at once without the box, so the game makes its save file itself on its first start (the user's request).
    // The checks are also paced for the console's card: before each card step they wait 10 vertical blanks
    // (`for 10: 0x24D050`, 20 before the second read) and they keep their box up for at least 60 frames, building it
    // and presenting a frame (0x319CB8, the front end's frame) in a loop. The card answers at once here and the boxes
    // are not shown, so those waits (by their call sites) and the frames of those loops are skipped: Load Game's
    // check took about 0.75 s with the main menu standing still.
    struct BootDialog
    {
        uint32_t address;
        uint32_t end; // the next function
        const char *name;
        PS2Runtime::RecompiledFunction original;
        uint32_t answer; // what the builder returns instead (0: nothing chosen; 0x3F4: Yes)
    };
    constexpr uint32_t kBootDialogFirstWords[2] = {0x27BDFDF0u, 0x3C02004Fu}; // addiu sp, sp, -0x210; lui v0, 0x4f
    BootDialog g_bootDialogs[4] = {
        {0x00216EE0u, 0x00217068u, "autosave notice", nullptr, 0u},
        {0x00217508u, 0x002176A8u, "checking save data", nullptr, 0u},
        {0x002171E0u, 0x00217380u, "loading data", nullptr, 0u},
        {0x00218220u, 0x002183A4u, "create save data question", nullptr, 0x3F4u},
    };
    GuestHook g_dialogFrameHook{0x00319CB8u, 0x00319F38u, 0x27BDFF70u, "the message box frame", nullptr, 0u};
    // the calls of 0x319CB8 in the checks' box loops, and of the vsync wait in their card waits
    constexpr uint32_t kBoxFrameCalls[] = {0x00218578u, 0x002185D0u, 0x00218654u, 0x002186A4u, 0x00218804u, 0x0021887Cu,
                                           0x002188CCu, 0x00218B54u, 0x00218E24u, 0x0021E874u, 0x0021EBA4u};
    constexpr uint32_t kCardWaitCalls[] = {0x00218AB8u, 0x00219B30u, 0x0021A028u, 0x0021A0B8u,
                                           0x0021A418u, 0x0021A4A4u, 0x0021A850u, 0x0021B2C8u};
    constexpr uint32_t kVsyncWait = 0x0024D050u;
    PS2Runtime::RecompiledFunction g_originalCardVsyncWait = nullptr;

    template <size_t N>
    bool calledFrom(const uint32_t (&calls)[N], uint32_t returnAddress)
    {
        for (uint32_t call : calls)
            if (returnAddress == call + 8u)
                return true;
        return false;
    }

    void dialogFrame(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (ctx->pc == g_dialogFrameHook.address && calledFrom(kBoxFrameCalls, getRegU32(ctx, 31)))
        {
            ctx->pc = getRegU32(ctx, 31);
            return;
        }
        g_dialogFrameHook.original(rdram, ctx, runtime);
    }

    void cardVsyncWait(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (ctx->pc == kVsyncWait && calledFrom(kCardWaitCalls, getRegU32(ctx, 31)))
        {
            ctx->pc = getRegU32(ctx, 31);
            return;
        }
        g_originalCardVsyncWait(rdram, ctx, runtime);
    }

    template <size_t Index>
    void bootDialog(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        BootDialog &dialog = g_bootDialogs[Index];
        if (ctx->pc != dialog.address) // a resume inside the builder
        {
            dialog.original(rdram, ctx, runtime);
            return;
        }
        ctx->pc = getRegU32(ctx, 31);
        setReturnU32(ctx, dialog.answer);
        if (dialog.answer != 0u)
            std::fprintf(stderr, "[mksm] no save data: the game creates it (the question is answered Yes)\n");

    }

    // MKSM_TEST_CLOCK=<hh>:<mm> (a test switch): the clock the game reads (sceCdReadClock, 0x386AC8) shows that hour
    // and minute; the boot seeds its random numbers from the time and the date (0x37B4F0), so a boot at another time
    // of day can be repeated ([mksm-clock] lines)
    PS2Runtime::RecompiledFunction g_originalReadClock = nullptr;
    int g_testHour = -1, g_testMinute = 0;
    void testReadClock(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t clock = getRegU32(ctx, 4);
        g_originalReadClock(rdram, ctx, runtime);
        const auto bcd = [](int v) { return static_cast<uint8_t>(((v / 10) << 4) | (v % 10)); };
        if (uint8_t *data = (clock & 0x1FFFFFFu) <= 0x1FFFFF8u ? rdram + (clock & 0x1FFFFFFu) : nullptr)
        {
            data[3] = bcd(g_testHour);
            data[2] = bcd(g_testMinute);
            std::fprintf(stderr, "[mksm-clock] the game reads %02X:%02X:%02X %02X/%02X/%02X\n", data[3], data[2], data[1], data[5],
                         data[6], data[7]);
        }
    }
    void installTestClock(PS2Runtime &runtime)
    {
        const char *value = std::getenv("MKSM_TEST_CLOCK");
        if (!value || std::sscanf(value, "%d:%d", &g_testHour, &g_testMinute) != 2 || g_testHour < 0 || g_testHour > 23 ||
            g_testMinute < 0 || g_testMinute > 59)
            return;
        g_originalReadClock = runtime.lookupFunction(0x00386AC8u);
        if (!g_originalReadClock || !runtime.replaceFunction(0x00386AC8u, testReadClock))
            std::fprintf(stderr, "[mksm-clock] the clock read could not be replaced\n");
    }

    void installBootMessageSkip(PS2Runtime &runtime)
    {
        const char *keep = std::getenv("MKSM_BOOT_MESSAGES");
        if (keep && *keep == '1')
            return;
        const PS2Runtime::RecompiledFunction wrappers[4] = {bootDialog<0>, bootDialog<1>, bootDialog<2>, bootDialog<3>};
        const uint8_t *rdram = runtime.memory().getRDRAM();
        for (size_t i = 0; i < std::size(g_bootDialogs); ++i)
        {
            BootDialog &dialog = g_bootDialogs[i];
            if (readU32(rdram, dialog.address) != kBootDialogFirstWords[0] ||
                readU32(rdram, dialog.address + 4u) != kBootDialogFirstWords[1] ||
                runtime.replaceFunctionWithResumes(dialog.address, dialog.end, wrappers[i], &dialog.original) == 0u)
                std::fprintf(stderr, "[mksm] %s dialog not found at 0x%08X, it is shown\n", dialog.name, dialog.address);
        }
        installGuestHook(runtime, g_dialogFrameHook, dialogFrame);
        g_originalCardVsyncWait = runtime.lookupFunction(kVsyncWait);
        if (!g_originalCardVsyncWait || !runtime.replaceFunction(kVsyncWait, cardVsyncWait))
            std::fprintf(stderr, "[mksm] the card checks' waits could not be skipped\n");
    }

    // The game's text. The disc holds five sets (0 English, 1 French, 2 Italian, 3 German, 4 Spanish), picked by
    // 0x227378 from the system language (sceScfGetLanguage) into 0x4E5C08; upstream's runtime always reports English.
    // A set is two assets loaded at boot, the game text first: the game text (loader 0x1CFDD8; pointer table at
    // *0x5E3A68, count 0x4D7D94; 1751 strings, 0x1E7158(id) returns one) and the system messages (0x1CFFA8; *0x513BFC,
    // 0x4D7D98; 89: the memory card and controller messages). An asset (its data pointer at object+8) is a count,
    // then for each string a key, a length (with the terminating zero) and the bytes; the loader copies each string
    // into an allocation of its own length, then frees the asset. The loaders are wrapped: on entry the data pointer
    // is pointed at a copy rebuilt here (in the runtime's private guest heap, freed when the loader returns) with
    //   - the strings of a text pack: MKSM_LANGUAGE=<code> reads Packs/lang/<code>.txt (docs/TRANSLATING.md);
    //     MKSM_LANGUAGE=en|fr|it|de|es only picks one of the disc's sets;
    //   - on the English set, for the strings the pack does not give, the PC wording below: the strings that name the
    //     PS2's hardware ("memory card (PS2) in MEMORY CARD slot %d", "reset/switch off the console", "DUALSHOCK(R)2
    //     analog controller"), applied when the string still begins with the expected words; MKSM_PC_TEXT=0 keeps the
    //     original;
    //   - the port's own strings (kPortStrings) appended to the game text, after the disc's strings.
    // So the game allocates every string itself, whatever its length. MKSM_TEXT_EXPORT=<file> writes the text as
    // loaded, in the text pack format: the template of a translation.
    struct TextReplacement
    {
        uint32_t index;
        const char *expected; // the first words of the original
        const char *text;
    };

    constexpr TextReplacement kSystemTextReplacements[] = {
        {1, "The DUALSHOCK", "Controller %d has been disconnected. Connect controller back, or assign a new one, and press = to continue."},
        {2, "The analog controller (DUALSHOCK", "Controller %d has been disconnected. Connect controller back, or assign a new one, and press = to continue."},
        {5, "The DUALSHOCK", "No controller detected. Please connect a controller and press = to continue."},
        {6, "The analog controller (DUALSHOCK", "No controller detected. Please connect a controller and press = to continue."},
        {7, "memory card (PS2) in MEMORY CARD slot %d is unformatted.", "Save data storage is not set up. Do you want to set it up?"},
        {11, "Are you sure you wish to format", "Are you sure you wish to set up the save data storage?"},
        {15, "Formatting memory card (PS2)", "Setting up save data storage. Do not close the game."},
        {16, "Load failed! Check memory card (PS2)", "Load failed! Check the save data and try again."},
        {20, "Loading data. Do not remove memory card (PS2)", "Loading data. Do not close the game."},
        {21, "A different memory card (PS2)", "Different save data has been found."},
        {23, "Use this card", "Load this save data"},
        {27, "No memory card (PS2) inserted", "Save data storage cannot be used. Saving needs at least %d KB of free disk space. Would you like to continue without saving?"},
        {31, "Insufficient space on memory card (PS2)", "Insufficient disk space for save slot %d. %s requires %d KB of free space to save data."},
        {39, "Saving data. Do not remove memory card (PS2)", "Saving data. Do not close the game."},
        {40, "Autosaving data. Do not remove memory card (PS2)", "Autosaving data. Do not close the game."},
        {41, "Select MEMORY CARD slot", "Select save slot"},
        {42, "MEMORY CARD slot 1", "Save slot 1"},
        {43, "MEMORY CARD slot 2", "Save slot 2"},
        {44, "Format failed!", "Save data setup failed! Please try again."},
        {48, "Checking memory card (PS2)", "Checking save data. Do not close the game."},
        {49, "The memory card (PS2) in MEMORY CARD slot %d has been disconnected.", "The save data storage is no longer available."},
        {51, "No memory card (PS2) in MEMORY CARD slot", "No save data storage found."},
        {55, "No %s save data present on memory card (PS2)", "No %s save data found."},
        {59, "Load game from memory card (PS2)", "Load the saved game? The current game will be lost!"},
        {63, "Insufficient free space on memory card (PS2)", "Insufficient disk space for save slot %d. At least %d KB of free space is needed. Do you want to continue?"},
        {67, "memory card (PS2) in MEMORY CARD slot %d is unformatted.", "Save data storage is not set up."},
        {69, "No %s save data present on memory card (PS2)", "No %s save data found. Do you wish to create save data and save now?"},
        {77, "Data on the memory card (PS2) may be corrupt.", "The save data may be corrupt. Would you like to create new %s save data?"},
        {81, "%s uses an Autosave feature. Insertion of a memory card (PS2)", "%s uses an Autosave feature. Your progress is saved automatically at certain points."},
        {83, "Format Successful", "Setup successful"},
    };

    constexpr TextReplacement kGameTextReplacements[] = {
        {234, "Need 2 analog controllers (DUALSHOCK", "Need 2 controllers"},
        {1464, "Need 2 DUALSHOCK", "Need 2 controllers"},
        {1472, "Save option setting\nto memory card (PS2)?", "Save option settings?"},
    };

    // The port's own strings, appended to the game text in this order (their ids follow the disc's strings). The
    // Load Game footer is game text 1480 ("{ } Select") followed by two spaces and delete_label. In the font, "=" is
    // the Cross glyph, "~" Triangle, "*" Square and "|" Circle.
    struct PortString
    {
        const char *key;
        const char *text;
    };
    constexpr PortString kPortStrings[] = {
        {"delete_title", "Delete saved game?"},
        {"delete_label", "* Delete"},
        // the PC rows of the pause menu's Game Options (installPcOptionRows)
        {"pc_aspect", "Aspect Ratio"},
        {"pc_scaling", "Scaling"},
        {"pc_deinterlace", "Deinterlace"},
        {"pc_supersampling", "Super-sampling"},
        {"pc_progressive", "Resolution"},
        {"pc_skip_movies", "Skip Movies"},
        {"pc_language", "Language"},
        {"pc_fill_window", "Fill Window"},
        {"pc_smooth", "Smooth"},
        {"pc_sharp", "Sharp"},
        {"pc_next_start", "%s (next start)"},
        {"pc_framerate", "Frame Rate Limit"},
        {"pc_monitor_rate", "Monitor"},
        {"pc_textures", "Textures"},
        {"pc_classic", "Classic"},
        // the front end's menu labels, drawn in the font in place of their pictures (installFontLabels)
        {"label_versus", "Versus Mode"},
        {"label_controller", "Controller"},
        {"label_audio", "Audio"},
        {"label_gameplay", "Gameplay"},
        {"label_mode", "Mode"},
        {"label_match_time", "Vs Match Time"},
        {"label_rounds", "Vs Rounds"},
        {"label_concept_art", "Concept Art"},
        {"label_character_select", "Character Select"},
        {"label_level_select", "Level Select"},
        {"label_pc_settings", "PC Settings"},
        {"label_quit_game", "Quit Game"},
        {"quit_title", "Quit the game?"},
        {"delete_screen_title", "Delete Game"},
        {"pc_volume", "Volume"},
        {"pc_screen_resolution", "Screen Resolution"},
        {"pc_cinematic_bars", "Cinematic Bars"},
        {"pc_camera_hold", "Camera Hold"},
        {"pc_camera_speed", "Camera Speed"},
        {"pc_camera_smoothing", "Camera Smoothing"},
        {"pc_smoother", "Smoother"},
        {"difficulty_immortal", "Immortal"},
        {"label_survival_mode", "Survival Mode"},
        {"survival_one_player", "One Player"},
        {"survival_koop", "Ko-op"},
        {"continue_title", "Continue last saved game?"},
        {"continue_experience", "Experience"},
        {"label_photo_mode", "Photo Mode"},
        {"photo_controls_move", "] Move    ` Look    @ $ Down / Up    # ^ Zoom"},
        {"photo_controls_take", "= Take Photo    {/} </> Options    * Hide    ~ Back"},
        {"photo_saved", "Photo saved"},
        {"photo_failed", "The photo could not be saved"},
        {"photo_saving", "Saving the photo..."},
        {"photo_options", "Photo Options"},
        {"photo_filter", "Filter"},
        {"photo_intensity", "Intensity"},
        {"photo_vignette", "Vignette"},
        {"photo_tilt", "Tilt"},
        {"photo_quality", "Quality"},
        {"photo_range", "Camera Range"},
        {"photo_speed", "Camera Speed"},
        {"photo_reset_camera", "Reset Camera"},
        {"photo_reset", "Reset Defaults"},
        {"photo_filter_none", "None"},
        {"photo_filter_bw", "Black and White"},
        {"photo_filter_sepia", "Sepia"},
        {"photo_filter_warm", "Warm"},
        {"photo_filter_cool", "Cool"},
        {"photo_filter_vivid", "Vivid"},
        {"photo_filter_faded", "Faded"},
        {"photo_quality_standard", "Standard"},
        {"photo_quality_high", "High"},
        {"photo_range_short", "Short"},
        {"photo_range_normal", "Normal"},
        {"photo_range_long", "Long"},
        {"photo_range_unlimited", "Unlimited"},
    };
    constexpr uint32_t kTextFooterSelectId = 1480u;
    constexpr uint32_t kPortKey = 0xFFFFFFFFu; // the key of the appended strings (the disc's keys are hashes)
    enum : uint32_t
    {
        kPortDeleteTitle,
        kPortDeleteFooter,
        kPortPcAspect,
        kPortPcScaling,
        kPortPcDeinterlace,
        kPortPcSupersampling,
        kPortPcProgressive,
        kPortPcSkipMovies,
        kPortPcLanguage,
        kPortPcFillWindow,
        kPortPcSmooth,
        kPortPcSharp,
        kPortPcNextStart,
        kPortPcFramerate,
        kPortPcMonitorRate,
        kPortPcTextures,
        kPortPcClassic,
        kPortLabelVersus,
        kPortLabelController,
        kPortLabelAudio,
        kPortLabelGameplay,
        kPortLabelMode,
        kPortLabelMatchTime,
        kPortLabelRounds,
        kPortLabelConceptArt,
        kPortLabelCharacterSelect,
        kPortLabelLevelSelect,
        kPortLabelPcSettings,
        kPortLabelQuitGame,
        kPortQuitTitle,
        kPortDeleteScreenTitle,
        kPortPcVolume,
        kPortPcScreenResolution,
        kPortPcCinematicBars,
        kPortPcCameraHold,
        kPortPcCameraSpeed,
        kPortPcCameraSmoothing,
        kPortPcSmoother,
        kPortDifficultyImmortal,
        kPortLabelSurvivalMode,
        kPortSurvivalOnePlayer,
        kPortSurvivalKoop,
        kPortContinueTitle,
        kPortContinueExperience,
        kPortLabelPhotoMode,
        kPortPhotoControlsMove,
        kPortPhotoControlsTake,
        kPortPhotoSaved,
        kPortPhotoFailed,
        kPortPhotoSaving,
        kPortPhotoOptions,
        kPortPhotoFilter,
        kPortPhotoIntensity,
        kPortPhotoVignette,
        kPortPhotoTilt,
        kPortPhotoQuality,
        kPortPhotoRange,
        kPortPhotoSpeed,
        kPortPhotoResetCamera,
        kPortPhotoReset,
        kPortPhotoFilterNone, // then the other filters, in ps2_picture_filter's order
        kPortPhotoFilterBlackAndWhite,
        kPortPhotoFilterSepia,
        kPortPhotoFilterWarm,
        kPortPhotoFilterCool,
        kPortPhotoFilterVivid,
        kPortPhotoFilterFaded,
        kPortPhotoQualityStandard,
        kPortPhotoQualityHigh,
        kPortPhotoRangeShort,
        kPortPhotoRangeNormal,
        kPortPhotoRangeLong,
        kPortPhotoRangeUnlimited,
        kPortTextCount
    };
    static_assert(kPortTextCount == std::size(kPortStrings), "one id per port string");
    void pcOptionRowsTextLoaded(uint8_t *rdram); // the Game Options rows take the port strings' ids
    void difficultyTextLoaded(uint8_t *rdram);   // the Immortal row takes its port string's id
    void difficultyBeforeSave(uint8_t *rdram);   // Immortal's marker in the state a save copies
    void setCinematicBars(bool shown);           // the PC row Cinematic Bars (installWide2d)
    void setCameraHold(bool on);                 // the PC rows of the Enhanced Camera (enhancedcam)
    void setCameraSpeed(const std::string &value);
    void setCameraSmoothing(const std::string &value);

    // The language: the game always runs its English set (the splash, the menu pictures, the voices and the layouts
    // stay English) and a chosen language changes only the words. The boot's text queue (0x1CFB98, single caller
    // 0x1D41F0) is the only reader of the language word for the text: it is wrapped to see the chosen set while it
    // runs, so the two text assets come from that set (docs/research/2026-12-11-sound-options-and-language.md, B).
    constexpr uint32_t kLanguageAddress = 0x004E5C08u;   // the disc set in use (0 English: everything but the text)
    constexpr uint32_t kPickLanguageAddress = 0x00227378u; // returns the disc set from the system language
    constexpr uint32_t kPickLanguageFirstWords[2] = {0x27BDFFF0u, 0xFFBF0000u};
    constexpr uint32_t kTextQueueAddress = 0x001CFB98u;   // queues the game text and system messages of the set
    constexpr uint32_t kTextQueueEnd = 0x001CFDD8u;
    constexpr uint32_t kTextQueueFirstWords[2] = {0x27BDFFE0u, 0x0000202Du};
    using mksm_text::decodePackValue;
    using mksm_text::discLanguageIndex;
    using mksm_text::encodePackValue;
    using mksm_text::kDiscLanguageNames;
    using mksm_text::kDiscLanguages;
    using mksm_text::TextPack;

    struct TextLoader
    {
        uint32_t address;
        uint32_t firstWords[2];
        uint32_t end; // the next function
        uint32_t tablePointer;
        uint32_t count;
        const TextReplacement *replacements;
        size_t replacementCount;
        const char *name;
        const char *section; // in a text pack
        PS2Runtime::RecompiledFunction original;
    };

    enum : size_t
    {
        kSystemLoader,
        kGameTextLoader
    };

    TextLoader g_textLoaders[] = {
        {0x001CFFA8u, {0x27BDFF50u, 0x3C02004Du}, 0x001D0120u, 0x00513BFCu, 0x004D7D98u, kSystemTextReplacements,
         std::size(kSystemTextReplacements), "system messages", "system", nullptr},
        {0x001CFDD8u, {0x27BDFF50u, 0x24060001u}, 0x001CFFA8u, 0x005E3A68u, 0x004D7D94u, kGameTextReplacements,
         std::size(kGameTextReplacements), "game text", "text", nullptr},
    };

    std::unique_ptr<TextPack> g_textPack;
    uint32_t g_textLanguage = 0; // the disc set the text comes from (MKSM_LANGUAGE, or a text pack's base)
    PS2Runtime::RecompiledFunction g_textQueueOriginal = nullptr;
    bool g_pcWording = true;
    std::filesystem::path g_textExportPath;
    std::string g_textExport[2];  // the exported sections, by loader
    std::string g_portValues[std::size(kPortStrings)];
    uint32_t g_portTextBase = 0;  // the id of the first port string, 0 until the game text is loaded
    PS2Runtime *g_displayRuntime = nullptr; // for the settings menu's live changes (mksm_live), guest calls and Quit Game
    uint32_t g_deleteTitle = 0;   // the strings the save deletion shows, 0 until the game text is loaded
    uint32_t g_quitTitle = 0;     // the title of Quit Game's dialog
    uint32_t g_survivalTitle = 0; // and of Survival Mode's (One Player or Ko-op)
    uint32_t g_continueTitle = 0; // and of Continue's (No or Yes, the saved game's details under the title)
    uint32_t g_mainDialogTitle = 0; // the one the main menu's dialog shows now
    uint32_t g_deleteFooter = 0;

    bool loadTextPack(const std::filesystem::path &path, const std::string &code)
    {
        FILE *file = _wfopen(path.wstring().c_str(), L"rb");
        if (!file)
            return false;
        std::string content;
        char buffer[4096];
        for (size_t n; (n = std::fread(buffer, 1, sizeof(buffer), file)) > 0;)
            content.append(buffer, n);
        std::fclose(file);

        auto pack = std::make_unique<TextPack>(mksm_text::parseTextPack(
            std::move(content), path.filename().string(), code,
            [](const std::string &message) { std::fprintf(stderr, "%s\n", message.c_str()); }));
        std::fprintf(stderr, "[mksm] text pack %s: %u strings over the %s text (%s)\n", code.c_str(), pack->count,
                     kDiscLanguageNames[pack->base], path.string().c_str());
        g_textPack = std::move(pack);
        return true;
    }

    std::filesystem::path textPackDirectory()
    {
        if (const char *dir = std::getenv("MKSM_LANG_DIR"); dir && *dir)
            return std::filesystem::path(dir);
        const std::filesystem::path game = PS2Runtime::getIoPaths().elfDirectory;
        std::error_code error;
        for (const std::filesystem::path &candidate : {game / "Packs" / "lang", game.parent_path() / "Packs" / "lang"})
            if (std::filesystem::is_directory(candidate, error))
                return candidate;
        return game.parent_path() / "Packs" / "lang";
    }

    void pickLanguage(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        ctx->pc = getRegU32(ctx, 31);
        setReturnU32(ctx, 0u); // English, whatever the language of the text
    }

    // The voices' language (game.voice_language, MKSM_VOICE_LANGUAGE; docs/research/2026-12-18-voices-and-subtitles.md).
    // The disc has the story lines dubbed five times (an AFS archive of ADX files per language and area), the movies five
    // ADX and five AC-3 tracks, and the lip movements ("wuppets") per language. Three readers of the language word pick
    // them, each through the getter 0x1E7120: the archive switch 0x1DF260 (its table 0x4E36A0, columns EN FR IT DE ES),
    // the movie player's track choice in 0x32ECE0 and the lip data's loader 0x1CE3C8. The getter is replaced: those three
    // calls (by their return address) read the voice language, every other the word (English: the menus' pictures and
    // the panels stay as the port shows them). The shared voices load at boot, so a change needs a restart.
    constexpr uint32_t kLanguageGetter = 0x001E7120u;
    constexpr uint32_t kLanguageGetterWords[2] = {0x3C03004Eu, 0x8C625C08u};
    constexpr uint32_t kVoiceLanguageCalls[] = {0x001DF2A4u, 0x0032ED80u, 0x001CE518u}; // jal 0x1E7120 at each
    uint32_t g_voiceLanguage = 0;

    void languageGetter(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const uint32_t ra = getRegU32(ctx, 31);
        uint32_t language = readU32(rdram, kLanguageAddress);
        static std::atomic<bool> logged[std::size(kVoiceLanguageCalls)] = {};
        static const char *const kReader[] = {"voice archive", "movie track", "lip movements"};
        for (size_t i = 0; i < std::size(kVoiceLanguageCalls); ++i)
            if (ra == kVoiceLanguageCalls[i] + 8u)
            {
                language = g_voiceLanguage;
                if (!logged[i].exchange(true))
                    std::fprintf(stderr, "[mksm-voice] the %s read in %s\n", kReader[i], kDiscLanguageNames[language]);
            }
        ctx->pc = ra;
        setReturnU32(ctx, language);
    }

    void installVoiceLanguage(PS2Runtime &runtime)
    {
        const char *code = std::getenv("MKSM_VOICE_LANGUAGE");
        if (!code || !*code)
            return;
        const int disc = discLanguageIndex(code);
        if (disc < 0)
        {
            std::fprintf(stderr, "[mksm] MKSM_VOICE_LANGUAGE=%s: not one of the disc's languages (en, fr, it, de, es); English voices\n", code);
            return;
        }
        g_voiceLanguage = static_cast<uint32_t>(disc);
        if (g_voiceLanguage == 0u)
            return;
        uint8_t *rdram = runtime.memory().getRDRAM();
        bool found = readU32(rdram, kLanguageGetter) == kLanguageGetterWords[0] &&
                     readU32(rdram, kLanguageGetter + 4u) == kLanguageGetterWords[1];
        for (const uint32_t call : kVoiceLanguageCalls)
            found = found && readU32(rdram, call) == (0x0C000000u | (kLanguageGetter >> 2));
        if (found && runtime.replaceFunction(kLanguageGetter, languageGetter))
            std::fprintf(stderr, "[mksm] the voices in %s\n", kDiscLanguageNames[g_voiceLanguage]);
        else
            std::fprintf(stderr, "[mksm] the language getter or its voice calls were not found; English voices\n");
    }

    // The text queue and its resume entries: the language word reads as the text's set while a piece of it runs.
    void wrappedTextQueue(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t word = readU32(rdram, kLanguageAddress);
        writeU32(rdram, kLanguageAddress, g_textLanguage);
        g_textQueueOriginal(rdram, ctx, runtime);
        writeU32(rdram, kLanguageAddress, word);
    }

    // Applies the pack, the PC wording and the port's strings to the strings of one loader's asset.
    void editTextStrings(size_t index, uint32_t language, std::vector<std::pair<uint32_t, std::string>> &entries)
    {
        const TextLoader &loader = g_textLoaders[index];
        const std::map<uint32_t, std::string> *pack = g_textPack ? &g_textPack->strings[index] : nullptr;
        unsigned fromPack = 0, reworded = 0;
        for (uint32_t id = 0; id < entries.size(); ++id)
        {
            if (pack)
            {
                if (auto it = pack->find(id); it != pack->end())
                {
                    entries[id].second = it->second;
                    ++fromPack;
                    continue;
                }
            }
            if (!g_pcWording || language != 0u)
                continue;
            for (size_t i = 0; i < loader.replacementCount; ++i)
            {
                const TextReplacement &entry = loader.replacements[i];
                if (entry.index != id)
                    continue;
                if (entries[id].second.compare(0, std::strlen(entry.expected), entry.expected) != 0)
                    std::fprintf(stderr, "[mksm] %s %u: unexpected text, left as it is\n", loader.name, id);
                else
                    entries[id].second = entry.text, ++reworded;
            }
        }
        if (pack)
            for (const auto &[id, text] : *pack)
                if (id >= entries.size())
                    std::fprintf(stderr, "[mksm-text] %s %u: no such string (the %s has %zu), skipped\n", loader.name, id,
                                 loader.name, entries.size());
        std::fprintf(stderr, "[mksm] %s: %u strings from the text pack, %u reworded for the PC\n", loader.name, fromPack,
                     reworded);

        if (index != kGameTextLoader)
            return;
        for (size_t i = 0; i < std::size(kPortStrings); ++i)
        {
            g_portValues[i] = kPortStrings[i].text;
            if (g_textPack)
                if (auto it = g_textPack->port.find(kPortStrings[i].key); it != g_textPack->port.end())
                    g_portValues[i] = it->second;
        }
        g_portTextBase = static_cast<uint32_t>(entries.size());
        const std::string select = kTextFooterSelectId < entries.size() ? entries[kTextFooterSelectId].second : "";
        entries.emplace_back(kPortKey, g_portValues[0]);                       // kPortDeleteTitle
        entries.emplace_back(kPortKey, select + "  " + g_portValues[1]);       // kPortDeleteFooter
        for (size_t i = kPortPcAspect; i < std::size(kPortStrings); ++i)          // the others as they are
            entries.emplace_back(kPortKey, g_portValues[i]);
    }

    struct RebuiltAsset
    {
        uint32_t copy;    // the rebuilt data in the private guest heap, 0 when the asset is the disc's
        uint32_t ret;     // the caller's return address while the loader runs, 0 otherwise
    };
    RebuiltAsset g_rebuiltAssets[2] = {};

    void rebuildTextAsset(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, size_t index)
    {
        const TextLoader &loader = g_textLoaders[index];
        const uint32_t object = getRegU32(ctx, 4) & 0x1FFFFFFFu;
        if (object == 0u || object + 0x14u > PS2_RAM_SIZE)
            return;
        const uint32_t data = readU32(rdram, object + 8u) & 0x1FFFFFFFu;
        const uint32_t count = data != 0u && data + 4u <= PS2_RAM_SIZE ? readU32(rdram, data) : 0u;
        if (count == 0u || count > 0x10000u)
        {
            std::fprintf(stderr, "[mksm] %s: unexpected asset, text left as it is\n", loader.name);
            return;
        }
        std::vector<std::pair<uint32_t, std::string>> entries;
        entries.reserve(count + kPortTextCount);
        uint32_t p = data + 4u;
        for (uint32_t i = 0; i < count; ++i)
        {
            if (p + 8u > PS2_RAM_SIZE)
                return;
            const uint32_t key = readU32(rdram, p), length = readU32(rdram, p + 4u);
            p += 8u;
            if (length == 0u || length > 0x10000u || p + length > PS2_RAM_SIZE)
            {
                std::fprintf(stderr, "[mksm] %s: unexpected string %u in the asset, text left as it is\n", loader.name, i);
                return;
            }
            const char *text = reinterpret_cast<const char *>(rdram + p);
            entries.emplace_back(key, std::string(text, strnlen(text, length)));
            p += length;
        }

        editTextStrings(index, g_textLanguage, entries);

        size_t size = 4u;
        for (const auto &entry : entries)
            size += 8u + entry.second.size() + 1u;
        const uint32_t copy = runtime->guestMalloc(static_cast<uint32_t>(size), 16u);
        if (copy == 0u || copy + size > PS2_RAM_SIZE)
        {
            std::fprintf(stderr, "[mksm] %s: no guest memory for the rebuilt text (%zu bytes), text left as it is\n",
                         loader.name, size);
            if (index == kGameTextLoader)
                g_portTextBase = 0u;
            return;
        }
        uint32_t q = copy;
        writeU32(rdram, q, static_cast<uint32_t>(entries.size()));
        q += 4u;
        for (const auto &[key, text] : entries)
        {
            writeU32(rdram, q, key);
            writeU32(rdram, q + 4u, static_cast<uint32_t>(text.size() + 1u));
            std::memcpy(rdram + q + 8u, text.c_str(), text.size() + 1u);
            q += 8u + static_cast<uint32_t>(text.size()) + 1u;
        }
        writeU32(rdram, object + 8u, copy); // the loader frees the asset through object+4 and +0x10, not this
        g_rebuiltAssets[index].copy = copy;
    }

    // The text pack format; the game text comes first, the port's strings at the end.
    void exportLoadedText(uint8_t *rdram, size_t index)
    {
        const TextLoader &loader = g_textLoaders[index];
        const uint32_t table = readU32(rdram, loader.tablePointer) & 0x1FFFFFFFu;
        uint32_t count = readU32(rdram, loader.count);
        if (index == kGameTextLoader && g_portTextBase != 0u)
            count = std::min(count, g_portTextBase);
        if (table == 0u || count > 0x10000u || table + count * 4u > PS2_RAM_SIZE)
            return;
        std::string section = std::string("[") + loader.section + "]\n";
        for (uint32_t id = 0; id < count; ++id)
        {
            const uint32_t address = readU32(rdram, table + id * 4u) & 0x1FFFFFFFu;
            const char *text = address != 0u && address < PS2_RAM_SIZE ? reinterpret_cast<const char *>(rdram + address) : "";
            section += std::to_string(id) + " = " + encodePackValue(std::string(text, strnlen(text, PS2_RAM_SIZE - address))) + "\n";
        }
        if (index == kGameTextLoader)
        {
            section += "\n[port]\n";
            for (size_t i = 0; i < std::size(kPortStrings); ++i)
                section += std::string(kPortStrings[i].key) + " = " + encodePackValue(g_portValues[i]) + "\n";
        }
        g_textExport[index] = section;

        const uint32_t language = std::min<uint32_t>(g_textLanguage, 4u);
        std::error_code error;
        if (g_textExportPath.has_parent_path())
            std::filesystem::create_directories(g_textExportPath.parent_path(), error);
        FILE *file = _wfopen(g_textExportPath.wstring().c_str(), L"wb");
        if (!file)
        {
            std::fprintf(stderr, "[mksm] text export: cannot write %s\n", g_textExportPath.string().c_str());
            return;
        }
        std::fprintf(file,
                     "# MKSM, PC port: text pack (UTF-8). See docs/TRANSLATING.md.\n"
                     "# Exported from the %s text%s. One string a line: <number> = <text>; \\n is a new line, \\s a space\n"
                     "# at either end. In the font \"=\" is the Cross button, \"~\" Triangle, \"*\" Square, \"|\" Circle.\n"
                     "language = %s\n"
                     "base = %s\n\n",
                     kDiscLanguageNames[language], g_textPack ? (" with the pack " + g_textPack->code).c_str() : "",
                     g_textPack ? g_textPack->code.c_str() : kDiscLanguages[language], kDiscLanguages[language]);
        for (size_t i : {kSystemLoader, kGameTextLoader})
            if (!g_textExport[i].empty())
                std::fprintf(file, "%s\n", g_textExport[i].c_str());
        std::fclose(file);
        std::fprintf(stderr, "[mksm] %s exported to %s\n", loader.name, g_textExportPath.string().c_str());
    }

    void textLoaded(uint8_t *rdram, PS2Runtime *runtime, size_t index)
    {
        RebuiltAsset &rebuilt = g_rebuiltAssets[index];
        if (rebuilt.copy != 0u)
        {
            runtime->guestFree(rebuilt.copy);
            rebuilt.copy = 0u;
        }
        const TextLoader &loader = g_textLoaders[index];
        const uint32_t table = readU32(rdram, loader.tablePointer) & 0x1FFFFFFFu;
        if (index == kGameTextLoader && g_portTextBase != 0u && table != 0u &&
            readU32(rdram, loader.count) == g_portTextBase + kPortTextCount)
        {
            g_deleteTitle = readU32(rdram, table + (g_portTextBase + kPortDeleteTitle) * 4u) & 0x1FFFFFFFu;
            g_deleteFooter = readU32(rdram, table + (g_portTextBase + kPortDeleteFooter) * 4u) & 0x1FFFFFFFu;
            g_quitTitle = readU32(rdram, table + (g_portTextBase + kPortQuitTitle) * 4u) & 0x1FFFFFFFu;
            g_survivalTitle = readU32(rdram, table + (g_portTextBase + kPortLabelSurvivalMode) * 4u) & 0x1FFFFFFFu;
            g_continueTitle = readU32(rdram, table + (g_portTextBase + kPortContinueTitle) * 4u) & 0x1FFFFFFFu;
            pcOptionRowsTextLoaded(rdram);
            difficultyTextLoaded(rdram);
        }
        if (!g_textExportPath.empty())
            exportLoadedText(rdram, index);
    }

    // A loader can be suspended at a call inside it (a scheduler checkpoint leaves ctx->pc at the callee) and resumed
    // later through its resume entries, which are wrapped too: the work after it is done once the loader returns to
    // the caller that started it.
    template <size_t Index>
    void wrappedTextLoader(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        TextLoader &loader = g_textLoaders[Index];
        RebuiltAsset &rebuilt = g_rebuiltAssets[Index];
        if (ctx->pc == loader.address)
        {
            rebuilt.ret = getRegU32(ctx, 31);
            rebuildTextAsset(rdram, ctx, runtime, Index);
        }
        loader.original(rdram, ctx, runtime);
        if (rebuilt.ret != 0u && ctx->pc == rebuilt.ret)
        {
            rebuilt.ret = 0u;
            textLoaded(rdram, runtime, Index);
        }
    }

    void installGameText(PS2Runtime &runtime)
    {
        if (const char *flag = std::getenv("MKSM_PC_TEXT"); flag && *flag == '0')
            g_pcWording = false;
        if (const char *path = std::getenv("MKSM_TEXT_EXPORT"); path && *path)
            g_textExportPath = std::filesystem::path(path);
        if (const char *code = std::getenv("MKSM_LANGUAGE"); code && *code)
        {
            const int disc = discLanguageIndex(code);
            if (disc >= 0)
                g_textLanguage = static_cast<uint32_t>(disc);
            else
            {
                const std::filesystem::path path = textPackDirectory() / (std::string(code) + ".txt");
                if (loadTextPack(path, code))
                    g_textLanguage = static_cast<uint32_t>(g_textPack->base);
                else
                    std::fprintf(stderr, "[mksm] MKSM_LANGUAGE=%s: no disc language and no text pack %s; the game's text is used\n",
                                 code, path.string().c_str());
            }
        }

        // the game runs in English (whatever the system language says); the text queue alone sees another set
        uint8_t *rdram = runtime.memory().getRDRAM();
        if (readU32(rdram, kPickLanguageAddress) == kPickLanguageFirstWords[0] &&
            readU32(rdram, kPickLanguageAddress + 4u) == kPickLanguageFirstWords[1] &&
            runtime.replaceFunction(kPickLanguageAddress, pickLanguage))
        {
            if (g_textLanguage != 0u)
            {
                if (readU32(rdram, kTextQueueAddress) == kTextQueueFirstWords[0] &&
                    readU32(rdram, kTextQueueAddress + 4u) == kTextQueueFirstWords[1] &&
                    runtime.replaceFunctionWithResumes(kTextQueueAddress, kTextQueueEnd, wrappedTextQueue, &g_textQueueOriginal) != 0u)
                    std::fprintf(stderr, "[mksm] the game runs in English with the %s text\n", kDiscLanguageNames[g_textLanguage]);
                else
                {
                    g_textQueueOriginal = nullptr;
                    std::fprintf(stderr, "[mksm] the text queue was not found at 0x%08X; the text stays English\n", kTextQueueAddress);
                }
            }
        }
        else
            std::fprintf(stderr, "[mksm] the language picker was not found at 0x%08X\n", kPickLanguageAddress);

        const PS2Runtime::RecompiledFunction wrappers[] = {wrappedTextLoader<0>, wrappedTextLoader<1>};
        for (size_t i = 0; i < std::size(g_textLoaders); ++i)
        {
            TextLoader &loader = g_textLoaders[i];
            if (readU32(rdram, loader.address) != loader.firstWords[0] ||
                readU32(rdram, loader.address + 4u) != loader.firstWords[1])
            {
                std::fprintf(stderr, "[mksm] %s loader not found at 0x%08X, text left as it is\n", loader.name, loader.address);
                continue;
            }
            // The resume entries inside the loader (the instruction after each call) run the same generated function
            // and are wrapped too (patches/0075, which does not log the addresses that have no function of their own).
            if (runtime.replaceFunctionWithResumes(loader.address, loader.end, wrappers[i], &loader.original) == 0u)
            {
                std::fprintf(stderr, "[mksm] %s loader could not be wrapped, text left as it is\n", loader.name);
                loader.original = nullptr;
                continue;
            }
        }
    }

    // Deleting a saved game. On a PS2 the console's browser deleted saves; the port has none. The game keeps one save
    // file, BESLES-53524 (198,876 bytes): the save buffer (*0x5D5750) as is, with a CRC-32 of bytes 4 to the end at
    // offset 0 (reflected table, initial value 0, no final xor: the game's 0x20CC20), and 9 saved games of 0x5430
    // bytes from offset 0x1328. An empty one is all zeros with -1 at +0xD8 (0x1A6680 builds them); +0x84 is 1 when used.
    constexpr uint32_t kSaveBufferPointer = 0x005D5750u;
    constexpr uint32_t kSaveFileSize = 0x308DCu;
    constexpr uint32_t kSaveSlotsOffset = 0x1328u;
    constexpr uint32_t kSaveSlotSize = 0x5430u;
    constexpr uint32_t kSaveSlotCount = 9u;
    constexpr uint32_t kSaveSlotUsedOffset = 0x84u;
    constexpr uint32_t kSaveSlotEmptyMarkOffset = 0xD8u;
    constexpr const char *kSaveDirectoryName = "BESLES-53524";

    uint32_t saveDataCrc(const uint8_t *data, size_t size)
    {
        static const auto table = []() {
            std::array<uint32_t, 256> entries{};
            for (uint32_t i = 0; i < 256u; ++i)
            {
                uint32_t value = i;
                for (int bit = 0; bit < 8; ++bit)
                    value = (value & 1u) ? (value >> 1) ^ 0xEDB88320u : value >> 1;
                entries[i] = value;
            }
            return entries;
        }();
        uint32_t crc = 0u;
        for (size_t i = 0; i < size; ++i)
            crc = (crc >> 8) ^ table[(crc ^ data[i]) & 0xFFu];
        return crc;
    }

    void clearSaveSlot(uint8_t *record)
    {
        std::memset(record, 0, kSaveSlotSize);
        const uint32_t emptyMark = 0xFFFFFFFFu;
        std::memcpy(record + kSaveSlotEmptyMarkOffset, &emptyMark, sizeof(emptyMark));
    }

    // Clears saved game `slot` (0-based) in the game's save buffer and in the file on disk (the file keeps everything
    // else as it is; its CRC is recomputed). Returns false and changes nothing if the slot is not in use.
    bool deleteSavedGame(uint8_t *rdram, uint32_t slot)
    {
        const uint32_t buffer = readU32(rdram, kSaveBufferPointer) & 0x1FFFFFFFu;
        if (slot >= kSaveSlotCount || buffer == 0u || buffer + kSaveFileSize > 0x02000000u)
            return false;
        uint8_t *record = rdram + buffer + kSaveSlotsOffset + slot * kSaveSlotSize;
        if (readU32(record, kSaveSlotUsedOffset) != 1u)
            return false;

        const std::filesystem::path path = PS2Runtime::getIoPaths().mcRoot / kSaveDirectoryName / kSaveDirectoryName;
        std::vector<uint8_t> file(kSaveFileSize);
        bool fileWritten = false;
        if (FILE *in = _wfopen(path.c_str(), L"rb"))
        {
            const size_t read = std::fread(file.data(), 1, file.size(), in);
            const bool exact = read == file.size() && std::fgetc(in) == EOF;
            std::fclose(in);
            uint32_t storedCrc = 0u;
            std::memcpy(&storedCrc, file.data(), sizeof(storedCrc));
            if (exact && storedCrc == saveDataCrc(file.data() + 4, file.size() - 4u))
            {
                clearSaveSlot(file.data() + kSaveSlotsOffset + slot * kSaveSlotSize);
                const uint32_t crc = saveDataCrc(file.data() + 4, file.size() - 4u);
                std::memcpy(file.data(), &crc, sizeof(crc));
                std::filesystem::path temporary = path;
                temporary += L".tmp";
                if (FILE *out = _wfopen(temporary.c_str(), L"wb"))
                {
                    bool complete = std::fwrite(file.data(), 1, file.size(), out) == file.size() &&
                                    std::fflush(out) == 0 && _commit(_fileno(out)) == 0;
                    complete = std::fclose(out) == 0 && complete;
                    std::error_code error;
                    if (complete)
                        std::filesystem::rename(temporary, path, error);
                    fileWritten = complete && !error;
                    if (!fileWritten)
                        std::filesystem::remove(temporary, error);
                }
            }
        }
        if (!fileWritten)
        {
            std::fprintf(stderr, "[mksm] saved game %u not deleted: %s could not be rewritten\n", slot + 1u,
                         path.string().c_str());
            return false;
        }
        clearSaveSlot(record);
        std::fprintf(stderr, "[mksm] saved game %u deleted\n", slot + 1u);
        return true;
    }

    // Square deletes the highlighted saved game on the Load Game screen, after the game's own No/Yes dialog. The front
    // end's screens are C++ objects (virtual table at +0x38; +0x14 next screen, +0x18 transition: 0 idle, 1 back,
    // 2 forward; +0x34 selected row; +0x3C entry delay, 0 when the input is live). Load Game is the object at
    // 0x5CA388 (input handler 0x12F728, called with the screen and the front end's repeat and pressed button words);
    // Cross on a used row opens the dialog 0x5CA3C8 (input 0x1306B0; +0x0C its option list, whose +0x0C is the choice:
    // 0 No, 1 Yes) titled with game text 1438 ("Load Game"). Square is turned into that Cross press (with the row's
    // +0x88 flag cleared, which picks another dialog), the title is swapped for "Delete saved game?" while the dialog
    // is open, and the dialog's Cross and Triangle are answered here: Yes deletes (deleteSavedGame), then both go back
    // to the list as the game's No does. The rows are rebuilt from the save buffer every frame. The footer (0x12E760)
    // shows "Delete" beside "Select" (game text 1480). The title and the footer are port strings appended to the game
    // text (kPortStrings), so a text pack translates them.
    constexpr uint32_t kTextTablePointer = 0x005E3A68u;
    constexpr uint32_t kTextCount = 0x004D7D94u;
    constexpr uint32_t kTextDialogTitle = 1438u;
    constexpr uint32_t kTextFooterSelect = 1480u;
    constexpr uint32_t kLoadGameScreen = 0x005CA388u;
    constexpr uint32_t kMainMenuScreen = 0x005CA578u;
    constexpr uint32_t kConfirmDialog = 0x005CA3C8u;
    constexpr uint32_t kScreenNext = 0x14u;
    constexpr uint32_t kScreenTransition = 0x18u;
    constexpr uint32_t kScreenRow = 0x34u;
    constexpr uint32_t kScreenEntryDelay = 0x3Cu;
    constexpr uint32_t kDialogOptions = 0x0Cu;
    constexpr uint32_t kOptionsChoice = 0x0Cu;
    constexpr uint32_t kSaveSlotDialogFlagOffset = 0x88u;
    constexpr uint32_t kButtonTriangle = 0x10u;
    constexpr uint32_t kButtonCross = 0x40u;
    constexpr uint32_t kButtonSquare = 0x80u;
    int32_t g_deleteRow = -1;     // the row whose deletion the dialog asks about
    // Quit Game's box: the same dialog with its own title, put in place of Load Game's text only while the dialog
    // draws (screenRenderBefore), so the menu's Load Game row and the dialog's close animation keep the right words
    bool g_quitDialog = false;    // the dialog is up for Quit Game (the main menu's rows are hidden behind it)
    bool g_quitAnswer = false;    // its Cross and Triangle are still answered here
    // Survival Mode asks One Player or Ko-op in the same box (g_quitDialog and g_quitAnswer set too): its two rows are
    // the No/Yes list's (0x131148, table 0x4AEED0) with other words (difficulty::listBefore); the answer is the row
    bool g_survivalDialog = false;
    // Continue asks first (the user): "Continue last saved game?" with the saved game's details drawn under the title
    // (the No/Yes list moved one row step down for them); Yes closes the box and Continue starts once the main menu
    // takes input again
    bool g_continueDialog = false;
    bool g_continueConfirmed = false; // Yes: the main menu's next update with input starts Continue
    bool g_mmBackOnContinue = false;  // the main menu comes back from Continue's box: on Continue again
    bool g_renderingContinueBox = false;
    constexpr int32_t kContinueBoxShift = 28; // the list's step down under the details (frame pixels)
    bool g_survivalLaunching = false; // the box's answer started the character select: the main menu's next update is
                                      // its leave, not a fresh menu
    bool survivalLaunch(uint8_t *rdram, R5900Context *ctx, uint32_t row, uint32_t pressedAddress);
    bool g_mmBackOnSurvival = false;
    uint64_t g_mmLastRender = 0;   // the frame of the last main menu render
    // Survival's character select shows the Versus roster (the user: all the Versus characters). The select 0x5CC8F0 is
    // one screen for Single Player, Ko-op and Versus, told apart by the main menu's row 0x5CA5AC (0, 1, 2): its set-up
    // 0x13B4C8 is run with 2 (the Versus roster: every slot whose unlock bit is set) and the row put back, and while
    // the select is up the front end's frame 0x1299E0 reads 2 too, for its portrait range 0x4AE934 (3: all eight
    // drawn, and the cursors move over them), until it draws the screens (0x378170), which read the real row: Accept
    // goes on to Select Difficulty and the start callbacks as Single Player's or Ko-op's, with the chosen fighter.
    bool g_survivalSelect = false;   // Survival's character select (or its Select Difficulty) is up
    bool g_survivalRowSwapped = false;
    uint32_t g_survivalRowSaved = 0;
    constexpr uint32_t kMainMenuRow = 0x005CA5ACu;
    void survivalRowVersus(uint8_t *rdram)
    {
        if (!g_survivalSelect || g_survivalRowSwapped)
            return;
        g_survivalRowSaved = readU32(rdram, kMainMenuRow);
        writeU32(rdram, kMainMenuRow, 2u);
        g_survivalRowSwapped = true;
    }
    void survivalRowBack(uint8_t *rdram, R5900Context * = nullptr)
    {
        if (!g_survivalRowSwapped)
            return;
        writeU32(rdram, kMainMenuRow, g_survivalRowSaved);
        g_survivalRowSwapped = false;
    }
    bool g_mmSurvivalBackDrawn = false; // the return from Survival was set up by the render: the next update keeps it
    bool g_mmReturnToSurvival = false; // Survival's character select was opened: back on the main menu (the select
                                       // cancelled, a session left or over), the cursor goes to Survival Mode
    bool g_quitDialogRendered = false;
    uint32_t g_quitTitleSaved = 0;
    uint32_t g_dialogTitleOriginal = 0;
    struct
    {
        uint32_t pressedAddress, pressed, record, dialogFlag;
        bool armed;
    } g_squarePress{};
    struct
    {
        uint32_t pressedAddress, pressed;
        bool active;
    } g_dialogPress{};
    uint32_t g_footerOriginal = 0;

    uint32_t textEntry(uint8_t *rdram, uint32_t id)
    {
        const uint32_t table = readU32(rdram, kTextTablePointer) & 0x1FFFFFFFu;
        if (table == 0u || id >= readU32(rdram, kTextCount))
            return 0u;
        return table + id * 4u;
    }

    void restoreDialogTitle(uint8_t *rdram)
    {
        if (g_dialogTitleOriginal != 0u)
        {
            if (const uint32_t entry = textEntry(rdram, kTextDialogTitle))
                writeU32(rdram, entry, g_dialogTitleOriginal);
            g_dialogTitleOriginal = 0u;
        }
        g_deleteRow = -1;
    }

    uint32_t saveSlotRecord(uint8_t *rdram, uint32_t row)
    {
        const uint32_t buffer = readU32(rdram, kSaveBufferPointer) & 0x1FFFFFFFu;
        if (row >= kSaveSlotCount || buffer == 0u || buffer + kSaveFileSize > 0x02000000u)
            return 0u;
        return buffer + kSaveSlotsOffset + row * kSaveSlotSize;
    }

    // After the last saved game is deleted the list is empty: the game is given a Triangle on it (the user's request),
    // so it goes back to the main menu its own way (sound, animation, the save buffer freed; Continue is then greyed).
    bool g_backToMainMenu = false;
    bool g_mainHighlightAgain = false; // the main menu highlights its cursor row again once it takes input
    bool g_survivalHighlightAgain = false; // Survival Mode's highlight (Load Game's, state 4) once it takes input
    struct
    {
        uint32_t pressedAddress, pressed;
        bool armed;
    } g_backPress{};

    bool anySavedGame(uint8_t *rdram)
    {
        for (uint32_t row = 0; row < kSaveSlotCount; ++row)
            if (const uint32_t record = saveSlotRecord(rdram, row))
                if (readU32(rdram, record + kSaveSlotUsedOffset) == 1u)
                    return true;
        return false;
    }

    // a Ko-op saved game being loaded: from "Player 2 Press START" to its No/Yes, the dialog's footer shows both
    // players' buttons as the two-player character select's ("X/A Accept"; coopDialogFooter)
    std::atomic<bool> g_coopDialog{false};
    void coopDialogFooter(bool drawing);
    // Continue on a Ko-op saved game, already confirmed in Continue's box: player 2's Start loads it at once (the
    // dialog's No/Yes that follows is answered Yes in afterConfirmDialogInput)
    bool g_coopContinue = false;
    bool g_coopConfirmed = false; // player 2 pressed Start: Continue leaves the main menu as for one player
    bool g_coopAsking = false;
    bool g_coopCancel = false;    // Triangle on Continue's Ko-op question: back to the main menu
    bool g_coopP2Start = false;   // player 2's Start taken from the dialog this input    // its "Player 2 Press START" is up over the main menu (the menu stays hidden)
    uint32_t g_dialogModeBefore = 0;
    uint32_t callGameFunctionF(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t address,
                               std::initializer_list<uint32_t> arguments, float f12, float f13);
    std::atomic<int64_t> g_player2ConfirmAt{-1000000};
    uint32_t g_loadGameDelayBefore = 0; // the list's +0x3C before its input (-1 after a Cross that opens the dialog)

    void beforeLoadGameInput(uint8_t *rdram, R5900Context *ctx)
    {
        g_coopDialog = false; // the list again
        g_coopContinue = false;
        g_loadGameDelayBefore = readU32(rdram, kLoadGameScreen + 0x3Cu);
        if (g_deleteRow >= 0)
            restoreDialogTitle(rdram); // the list is live again: the dialog closed some other way
        const uint32_t screen = getRegU32(ctx, 4);
        const uint32_t pressedAddress = getRegU32(ctx, 6) & 0x1FFFFFFFu;
        if (g_backToMainMenu && screen == kLoadGameScreen && pressedAddress != 0u && pressedAddress < 0x02000000u - 4u)
        {
            g_backPress = {pressedAddress, readU32(rdram, pressedAddress), true};
            writeU32(rdram, pressedAddress, kButtonTriangle);
            return;
        }
        if (screen != kLoadGameScreen || g_deleteTitle == 0u || pressedAddress == 0u || pressedAddress >= 0x02000000u - 4u)
            return;
        const uint32_t pressed = readU32(rdram, pressedAddress);
        if ((pressed & kButtonSquare) == 0u || (pressed & (kButtonCross | kButtonTriangle)) != 0u)
            return;
        const uint32_t row = readU32(rdram, screen + kScreenRow);
        const uint32_t record = saveSlotRecord(rdram, row);
        const uint32_t titleEntry = textEntry(rdram, kTextDialogTitle);
        if (record == 0u || titleEntry == 0u || readU32(rdram, record + kSaveSlotUsedOffset) != 1u)
            return;
        g_squarePress = {pressedAddress, pressed, record, readU32(rdram, record + kSaveSlotDialogFlagOffset), true};
        writeU32(rdram, pressedAddress, (pressed & ~kButtonSquare) | kButtonCross);
        writeU32(rdram, record + kSaveSlotDialogFlagOffset, 0u);
        g_dialogTitleOriginal = readU32(rdram, titleEntry);
        writeU32(rdram, titleEntry, g_deleteTitle);
        g_deleteRow = static_cast<int32_t>(row);
    }

    void afterLoadGameInput(uint8_t *rdram, R5900Context *ctx)
    {
        // a Ko-op saved game chosen by player 2's controller (the list reads both pads; the dialog keeps the port that
        // pressed at +0x2C and would ask the other one, player 1's, for "Player 2"'s Start, swapping the players): that
        // press confirms player 2, so player 1 stays on port 1, player 2 on port 2, and its Load Game No/Yes comes at
        // once (0x131148, what player 2's Start leads to) (the user, 2026-12-18)
        if (g_loadGameDelayBefore != 0xFFFFFFFFu && readU32(rdram, kLoadGameScreen + 0x3Cu) == 0xFFFFFFFFu &&
            readU32(rdram, kConfirmDialog + 0x3Cu) == 6u && readU32(rdram, kConfirmDialog + 0x2Cu) == 1u)
        {
            writeU32(rdram, kConfirmDialog + 0x2Cu, 0u);
            writeU32(rdram, kConfirmDialog + 0x30u, 1u);
            callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00131148u, {kConfirmDialog}, 0.0f, 0.0f);
            g_coopDialog = true;
            g_player2ConfirmAt = menuClockMs();
            std::fprintf(stderr, "[mksm] Load Game: a Ko-op saved game chosen by player 2, its No/Yes at once\n");
        }
        if (g_backPress.armed)
        {
            g_backPress.armed = false;
            writeU32(rdram, g_backPress.pressedAddress, g_backPress.pressed);
            if (readU32(rdram, kLoadGameScreen + kScreenNext) == kMainMenuScreen &&
                readU32(rdram, kLoadGameScreen + kScreenTransition) == 1u)
            {
                g_backToMainMenu = false;
                writeU32(rdram, kMainMenuScreen + 0x34u, 0u); // its cursor off Load Game, greyed now: Single Player
                g_mainHighlightAgain = true;
                std::fprintf(stderr, "[mksm] no saved game left: back to the main menu\n");
            }
        }
        if (!g_squarePress.armed)
            return;
        g_squarePress.armed = false;
        writeU32(rdram, g_squarePress.pressedAddress, g_squarePress.pressed);
        writeU32(rdram, g_squarePress.record + kSaveSlotDialogFlagOffset, g_squarePress.dialogFlag);
        if (readU32(rdram, kLoadGameScreen + kScreenNext) != kConfirmDialog ||
            readU32(rdram, kLoadGameScreen + kScreenTransition) != 2u)
            restoreDialogTitle(rdram); // the game did not open the dialog
    }

    // The dialog in mode 6 is "Player 2 Press START button to Confirm" (a Ko-op save loaded): two players while it
    // asks, so the second gamepad's Start reaches port 2 instead of taking player 1 (roomTraceLoop)
    std::atomic<uint64_t> g_dialogInputFrame{0}; // the last frame a front-end dialog took input (the main menu's lock)

    void beforeConfirmDialogInput(uint8_t *rdram, R5900Context *ctx)
    {
        g_dialogInputFrame = ps2_frame_counter::state().frames.load(std::memory_order_relaxed);
        if (getRegU32(ctx, 4) == kConfirmDialog && readU32(rdram, kConfirmDialog + 0x3Cu) == 6u)
        {
            g_player2ConfirmAt = menuClockMs();
            g_coopDialog = true;
        }
        if (g_coopDialog.load() && getRegU32(ctx, 4) == kConfirmDialog)
            coopDialogFooter(true); // its footer is drawn by its input function
        g_dialogModeBefore = getRegU32(ctx, 4) == kConfirmDialog ? readU32(rdram, kConfirmDialog + 0x3Cu) : 0u;
        if (g_coopContinue && g_dialogModeBefore == 6u)
        {
            // Continue's Ko-op question: player 2's Start (port 2's pressed word in the pad block, 0x6B4630 + 0x24 +
            // 0x98) is taken before the dialog sees it, so its Load Game No/Yes never opens; the port is kept at +0x30
            // as the dialog keeps it, for the load (0x130470)
            const uint32_t block = 0x006B4630u + 0x24u + 0x98u;
            const uint32_t pressed = readU32(rdram, block);
            if (pressed & 0x800u)
            {
                writeU32(rdram, block, pressed & ~0x800u);
                const uint32_t pressedAddress = getRegU32(ctx, 6) & 0x1FFFFFFFu;
                if (pressedAddress != 0u && pressedAddress < 0x02000000u - 4u)
                    writeU32(rdram, pressedAddress, readU32(rdram, pressedAddress) & ~0x800u);
                writeU32(rdram, kConfirmDialog + 0x30u, 1u);
                g_coopP2Start = true;
            }
            // Triangle (either pad): the game's mode 6 goes to the Load Game list (0x5CA388), which Continue did not
            // come from (the box closed, its text left over the main menu, the main menu half open; the user,
            // 2026-12-18): taken here, answered after the dialog as Continue's No
            const uint32_t pressedAddress = getRegU32(ctx, 6) & 0x1FFFFFFFu;
            if (!g_coopP2Start && pressedAddress != 0u && pressedAddress < 0x02000000u - 4u &&
                (readU32(rdram, pressedAddress) & kButtonTriangle) != 0u)
            {
                writeU32(rdram, pressedAddress, readU32(rdram, pressedAddress) & ~kButtonTriangle);
                g_coopCancel = true;
            }
        }
        g_dialogPress.active = false;
        const uint32_t pressedAddress = getRegU32(ctx, 6) & 0x1FFFFFFFu;
        if ((g_deleteRow < 0 && !g_quitAnswer) || getRegU32(ctx, 4) != kConfirmDialog || pressedAddress == 0u ||
            pressedAddress >= 0x02000000u - 4u)
            return;
        const uint32_t pressed = readU32(rdram, pressedAddress);
        g_dialogPress = {pressedAddress, pressed, true};
        // The dialog still moves between No and Yes and draws; its Cross and Triangle are answered after it.
        writeU32(rdram, pressedAddress, pressed & ~(kButtonCross | kButtonTriangle));
    }

    void afterConfirmDialogInput(uint8_t *rdram, R5900Context *ctx)
    {
        if (g_coopDialog.load())
            coopDialogFooter(false);
        if (g_coopContinue && std::exchange(g_coopCancel, false))
        {
            // Continue's Ko-op question cancelled: the box closes back to the main menu, on Continue
            g_coopContinue = false;
            writeU32(rdram, kConfirmDialog + kScreenNext, kMainMenuScreen);
            writeU32(rdram, kConfirmDialog + kScreenTransition, 1u);
            writeU32(rdram, kMainMenuScreen + kScreenTransition, 0u);
            writeU32(rdram, kMainMenuScreen + kScreenEntryDelay, 1u);
            std::fprintf(stderr, "[mksm] Continue: the Ko-op question cancelled\n");
            return;
        }
        if (g_coopContinue && (std::exchange(g_coopP2Start, false) ||
                               (g_dialogModeBefore == 6u && readU32(rdram, kConfirmDialog + 0x3Cu) == 1u)))
        {
            // player 2 pressed Start (its port kept at +0x30): no Load Game question, the box closes and the main
            // menu leaves with Continue's own select animation and load (continueLaunch), as for one player
            g_coopContinue = false;
            g_coopConfirmed = true;
            writeU32(rdram, kConfirmDialog + kScreenNext, kMainMenuScreen);
            writeU32(rdram, kConfirmDialog + kScreenTransition, 1u);
            writeU32(rdram, kMainMenuScreen + kScreenTransition, 0u);
            writeU32(rdram, kMainMenuScreen + kScreenEntryDelay, 1u);
            g_continueConfirmed = true;
            std::fprintf(stderr, "[mksm] Continue: player 2 confirmed\n");
            return;
        }
        if (!g_dialogPress.active)
            return;
        g_dialogPress.active = false;
        writeU32(rdram, g_dialogPress.pressedAddress, g_dialogPress.pressed);
        const uint32_t pressed = g_dialogPress.pressed;
        if ((pressed & (kButtonCross | kButtonTriangle)) == 0u)
            return;
        const uint32_t options = readU32(rdram, kConfirmDialog + kDialogOptions) & 0x1FFFFFFFu;
        const bool yes = (pressed & kButtonCross) != 0u && options != 0u && options < 0x02000000u - 0x10u &&
                         readU32(rdram, options + kOptionsChoice) == 1u;
        if (g_quitAnswer && g_continueDialog)
        {
            // Yes: the box closes and Continue starts from the main menu; No or Triangle: back on Continue
            writeU32(rdram, kConfirmDialog + kScreenNext, kMainMenuScreen);
            writeU32(rdram, kConfirmDialog + kScreenTransition, 1u);
            writeU32(rdram, kMainMenuScreen + kScreenTransition, 0u);
            writeU32(rdram, kMainMenuScreen + kScreenEntryDelay, 1u);
            g_continueConfirmed = yes;
            g_quitAnswer = false;
            g_continueDialog = false;
            if (yes)
                std::fprintf(stderr, "[mksm] Continue: confirmed\n");
            return;
        }
        if (g_quitAnswer && g_survivalDialog)
        {
            // One Player (row 0) or Ko-op (row 1) with Cross: straight into the game's character select, as the main
            // menu's Single Player and Ko-op do; Triangle: back to the main menu
            const uint32_t row = options != 0u && options < 0x02000000u - 0x10u ? readU32(rdram, options + kOptionsChoice) : 0u;
            const bool chosen = (pressed & kButtonCross) != 0u && row <= 1u;
            if (chosen && !survivalLaunch(rdram, ctx, row, g_dialogPress.pressedAddress))
                return; // Ko-op with one controller: the game's error sound, the box stays
            writeU32(rdram, kConfirmDialog + kScreenNext, kMainMenuScreen);
            writeU32(rdram, kConfirmDialog + kScreenTransition, 1u);
            if (!chosen)
            {
                writeU32(rdram, kMainMenuScreen + kScreenTransition, 0u);
                writeU32(rdram, kMainMenuScreen + kScreenEntryDelay, 1u);
            }
            g_quitAnswer = false;
            g_survivalDialog = false;
            if (chosen)
                std::fprintf(stderr, "[mksm-survival] %s chosen\n", row == 0u ? "One Player" : "Ko-op");
            return;
        }
        if (g_quitAnswer)
        {
            if (yes)
            {
                std::fprintf(stderr, "[mksm] Quit Game: the game closes\n");
                if (g_displayRuntime)
                    g_displayRuntime->requestStop();
                return;
            }
            // No or Triangle: back to the main menu, its cursor on Quit Game
            writeU32(rdram, kConfirmDialog + kScreenNext, kMainMenuScreen);
            writeU32(rdram, kConfirmDialog + kScreenTransition, 1u);
            writeU32(rdram, kMainMenuScreen + kScreenTransition, 0u);
            writeU32(rdram, kMainMenuScreen + kScreenEntryDelay, 1u);
            g_quitAnswer = false; // the box closes with its own animation, still titled for Quit Game
            return;
        }
        if ((pressed & kButtonCross) != 0u)
        {
            if (yes && deleteSavedGame(rdram, static_cast<uint32_t>(g_deleteRow)) && !anySavedGame(rdram))
                g_backToMainMenu = true;
        }
        // Back to the list, as the game's No: func_377FD8(dialog, list, 1) and the list's entry delay of 1.
        writeU32(rdram, kConfirmDialog + kScreenNext, kLoadGameScreen);
        writeU32(rdram, kConfirmDialog + kScreenTransition, 1u);
        writeU32(rdram, kLoadGameScreen + kScreenTransition, 0u);
        writeU32(rdram, kLoadGameScreen + kScreenEntryDelay, 1u);
        restoreDialogTitle(rdram);
    }

    void beforeLoadGameFooter(uint8_t *rdram, R5900Context *)
    {
        g_footerOriginal = 0u;
        const uint32_t entry = textEntry(rdram, kTextFooterSelect);
        if (entry == 0u || g_deleteFooter == 0u)
            return;
        g_footerOriginal = readU32(rdram, entry);
        writeU32(rdram, entry, g_deleteFooter);
    }

    void afterLoadGameFooter(uint8_t *rdram, R5900Context *)
    {
        if (g_footerOriginal == 0u)
            return;
        if (const uint32_t entry = textEntry(rdram, kTextFooterSelect))
            writeU32(rdram, entry, g_footerOriginal);
        g_footerOriginal = 0u;
    }

    GuestHook g_loadGameInputHook{0x0012F728u, 0x0012F9D0u, 0x27BDFFA0u, "Load Game input", nullptr, 0u};
    GuestHook g_confirmDialogInputHook{0x001306B0u, 0x00130F70u, 0x27BDFF30u, "Load Game dialog input", nullptr, 0u};
    GuestHook g_loadGameFooterHook{0x0012E760u, 0x0012E970u, 0x3C02004Eu, "Load Game footer", nullptr, 0u};

    void installSaveDeletion(PS2Runtime &runtime)
    {
        // the dialog's hook in Classic mode too (its Player 2 confirmation; the deletion and the boxes stay off there)
        installGuestHook(runtime, g_confirmDialogInputHook, beforeConfirmDialogInput, afterConfirmDialogInput);
        if (const char *classic = std::getenv("MKSM_CLASSIC"); classic && *classic == '1')
            return; // Classic mode: Load Game as the game made it
        installGuestHook(runtime, g_loadGameInputHook, beforeLoadGameInput, afterLoadGameInput);
        installGuestHook(runtime, g_loadGameFooterHook, beforeLoadGameFooter, afterLoadGameFooter);
    }

    void replaceSbrk(PS2Runtime &runtime)
    {
        const uint8_t *rdram = runtime.memory().getRDRAM();
        if (readU32(rdram, kSbrkAddress) != kSbrkFirstWord || readU32(rdram, kSbrkAddress + 0x14u) != kSbrkStatusWord)
        {
            std::fprintf(stderr, "[mksm] sbrk not found at 0x%08X, left to the recompiled code\n", kSbrkAddress);
            return;
        }
        if (!runtime.replaceFunction(kSbrkAddress, hostSbrk))
            std::fprintf(stderr, "[mksm] sbrk replacement refused by the runtime\n");
    }

    // MKSM_TRACE_SYNCV=1: logs the game's vsync wait wrapper (0x24D050: sceGsSyncV(0) and return) to tell a wait
    // that never completes from a game loop that waits every frame. "call" is a fresh entry, "resume" the return
    // from the wait (the runtime dispatches the function again at the instruction after the call).
    constexpr uint32_t kSyncVWrapperAddress = 0x0024D050u;
    PS2Runtime::RecompiledFunction g_originalSyncVWrapper = nullptr;

    void tracedSyncVWrapper(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        static uint32_t count = 0;
        ++count;
        if (count <= 40u || (count % 500u) == 0u)
        {
            std::fprintf(stderr, "[mksm-syncv] %s #%u pc=0x%08X ra=0x%08X vsyncTick=%llu\n",
                         ctx->pc == kSyncVWrapperAddress ? "call" : "resume", count, ctx->pc, getRegU32(ctx, 31),
                         static_cast<unsigned long long>(runtime->eeScheduler().currentVSyncTick()));
        }
        if (count <= 3u || (count % 300u) == 0u)
        {
            const EeKernelSnapshot snapshot = runtime->eeScheduler().snapshot();
            std::fprintf(stderr, "[mksm-syncv] threads at call #%u:", count);
            for (const EeThreadSnapshot &thread : snapshot.threads)
            {
                std::fprintf(stderr, " [id=%d st=%d wait=%d/%d pc=0x%08X entry=0x%08X prio=%d wake=%u]", thread.id,
                             static_cast<int>(thread.status), static_cast<int>(thread.waitReason), thread.waitId,
                             thread.pc, thread.entry, thread.currentPriority, thread.wakeupCount);
            }
            std::fprintf(stderr, " semaphores=%u\n", static_cast<unsigned>(snapshot.semaphores.size()));
        }
        g_originalSyncVWrapper(rdram, ctx, runtime);
    }

    void installSyncVTrace(PS2Runtime &runtime)
    {
        const char *flag = std::getenv("MKSM_TRACE_SYNCV");
        if (!flag || !*flag || *flag == '0')
            return;
        g_originalSyncVWrapper = runtime.lookupFunction(kSyncVWrapperAddress);
        if (!g_originalSyncVWrapper || !runtime.replaceFunction(kSyncVWrapperAddress, tracedSyncVWrapper))
        {
            std::fprintf(stderr, "[mksm-syncv] cannot install the trace at 0x%08X\n", kSyncVWrapperAddress);
            return;
        }
        std::fprintf(stderr, "[mksm-syncv] tracing the vsync wait wrapper at 0x%08X\n", kSyncVWrapperAddress);
    }

    // MKSM_STALL=<start>:<length>[:<every>] (seconds): a test for the sound when the game slows down. From <start>
    // for <length> seconds, repeated every <every> seconds if given, the game thread sleeps 40 ms at each vsync wait
    // (0x24D050), which drops the game to about 20 frames a second; outside the windows it runs normally.
    PS2Runtime::RecompiledFunction g_originalStallSyncV = nullptr;
    double g_stallStart = 0.0, g_stallLength = 0.0, g_stallEvery = 0.0;
    std::chrono::steady_clock::time_point g_stallEpoch;

    void stallingSyncVWrapper(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (ctx->pc == kSyncVWrapperAddress)
        {
            double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_stallEpoch).count() - g_stallStart;
            if (t >= 0.0 && g_stallEvery > 0.0)
                t = std::fmod(t, g_stallEvery);
            if (t >= 0.0 && t < g_stallLength)
                std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
        g_originalStallSyncV(rdram, ctx, runtime);
    }

    void installStall(PS2Runtime &runtime)
    {
        const char *setting = std::getenv("MKSM_STALL");
        if (!setting || !*setting)
            return;
        if (std::sscanf(setting, "%lf:%lf:%lf", &g_stallStart, &g_stallLength, &g_stallEvery) < 2 || g_stallLength <= 0.0)
        {
            std::fprintf(stderr, "[mksm-stall] MKSM_STALL=<start>:<length>[:<every>] (seconds), not '%s'\n", setting);
            return;
        }
        g_originalStallSyncV = runtime.lookupFunction(kSyncVWrapperAddress);
        if (!g_originalStallSyncV || !runtime.replaceFunction(kSyncVWrapperAddress, stallingSyncVWrapper))
        {
            std::fprintf(stderr, "[mksm-stall] cannot hook the vsync wait at 0x%08X\n", kSyncVWrapperAddress);
            return;
        }
        g_stallEpoch = std::chrono::steady_clock::now();
        std::fprintf(stderr, "[mksm-stall] the game slows to about 20 fps from %.1f s for %.1f s%s\n", g_stallStart,
                     g_stallLength, g_stallEvery > 0.0 ? ", repeated" : "");
    }

    // The music's right channel slipping a ring lap behind the left (the crackle, docs/MKSM.md 2026-12-10). The EE
    // decodes the ADX into two PCM rings and DMAs them to CRI_ADXI's two IOP rings; each frame CRI's server step
    // (EE 0x431DE8) and the driver's per-vblank thread (IOP +0x88) exchange a mailbox (IOP 0x125440) in which the
    // driver lists the played part of each ring and the EE answers with the transfers that refill them. The driver's
    // refill (IOP +0x5298, thread +0x5530 at priority 39) hands those parts back left then right without a lock, while
    // the mailbox is built under the driver's interrupt lock (+0x6558 / +0x65A4). When the vblank woke the mailbox
    // thread between the two handbacks, the EE saw the left one only and refilled the left ring alone; the right
    // ring's accounting then left the 0x200 grid until playback overtook its writes, and every refill clicked. The
    // refill's two call sites (+0x5474, +0x55BC) are pointed at a stub that runs it under the same lock, so the
    // mailbox sees both handbacks or neither. Installed at the first server step, once the driver is loaded.
    // MKSM_ADX_REFILL_LOCK=0 leaves the driver as it is.
    constexpr uint32_t kAdxServerAddress = 0x00431DE8u;
    constexpr uint32_t kAdxiDefaultBase = 0x00051E00u;
    constexpr uint32_t kAdxiRefill = 0x5298u, kAdxiLock = 0x6558u, kAdxiUnlock = 0x65A4u;
    constexpr uint32_t kAdxiRefillCalls[2] = {0x5474u, 0x55BCu};
    PS2Runtime::RecompiledFunction g_originalAdxServer = nullptr;
    std::atomic<bool> g_adxRefillLockDone{false};

    uint32_t mipsJal(uint32_t target) { return 0x0C000000u | ((target >> 2) & 0x03FFFFFFu); }

    bool adxiBaseMatches(PS2Runtime &runtime, uint32_t base)
    {
        auto word = [&](uint32_t offset, uint32_t &value) { return runtime.readIopMemory(base + offset, &value, 4); };
        uint32_t value = 0;
        if (!word(kAdxiRefill, value) || value != 0x27BDFFD0u) // addiu sp, sp, -0x30
            return false;
        if (!word(kAdxiLock + 8u, value) || value != 0x27BDFFE8u || !word(kAdxiUnlock + 0x20u, value) ||
            value != 0x27BDFFE8u) // the lock routines' addiu sp, sp, -0x18
            return false;
        for (uint32_t call : kAdxiRefillCalls)
            if (!word(call, value) || value != mipsJal(base + kAdxiRefill))
                return false;
        return true;
    }

    void installAdxRefillLock(PS2Runtime &runtime)
    {
        uint32_t base = kAdxiDefaultBase;
        if (!adxiBaseMatches(runtime, base))
        {
            base = 0;
            for (uint32_t candidate = 0x10000u; candidate < 0x1F0000u && !base; candidate += 0x100u)
                if (adxiBaseMatches(runtime, candidate))
                    base = candidate;
        }
        if (!base)
        {
            std::fprintf(stderr, "[mksm-adx] CRI_ADXI's refill not found: the music refill keeps no lock\n");
            return;
        }
        const uint32_t stub = runtime.allocateIopMemory(0x40u, 16u);
        if (!stub)
        {
            std::fprintf(stderr, "[mksm-adx] no IOP memory for the music refill lock\n");
            return;
        }
        const uint32_t code[] = {
            0x27BDFFE8u,                 // addiu sp, sp, -0x18
            0xAFBF0010u,                 // sw    ra, 0x10(sp)
            mipsJal(base + kAdxiLock),   // jal   lock
            0xAFA40014u,                 //  sw   a0, 0x14(sp)
            mipsJal(base + kAdxiRefill), // jal   refill
            0x8FA40014u,                 //  lw   a0, 0x14(sp)
            mipsJal(base + kAdxiUnlock), // jal   unlock
            0x00000000u,                 //  nop
            0x8FBF0010u,                 // lw    ra, 0x10(sp)
            0x00000000u,                 // nop
            0x03E00008u,                 // jr    ra
            0x27BD0018u,                 //  addiu sp, sp, 0x18
        };
        if (!runtime.writeIopMemory(stub, code, sizeof(code)))
            return;
        const uint32_t call = mipsJal(stub);
        for (uint32_t site : kAdxiRefillCalls)
            runtime.writeIopMemory(base + site, &call, 4);
        std::fprintf(stderr, "[mksm-adx] CRI_ADXI at IOP 0x%05X: its music refill runs under the driver's lock\n", base);
    }

    void adxServerWithRefillLock(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (ctx->pc == kAdxServerAddress && !g_adxRefillLockDone.exchange(true))
            installAdxRefillLock(*runtime);
        g_originalAdxServer(rdram, ctx, runtime);
    }

    void installAdxRefillLockHook(PS2Runtime &runtime)
    {
        const char *flag = std::getenv("MKSM_ADX_REFILL_LOCK");
        if (flag && *flag == '0')
            return;
        g_originalAdxServer = runtime.lookupFunction(kAdxServerAddress);
        if (!g_originalAdxServer || !runtime.replaceFunction(kAdxServerAddress, adxServerWithRefillLock))
            std::fprintf(stderr, "[mksm-adx] the ADX server step 0x%08X was not found\n", kAdxServerAddress);
    }

    // MKSM_TRACE_THREADS=1: logs the arguments and results of the game's CreateThread (0x47FF20) and StartThread
    // (0x47FF40) syscall wrappers, to see why the worker threads of the streaming system do not appear.
    constexpr uint32_t kCreateThreadWrapper = 0x0047FF20u;
    constexpr uint32_t kStartThreadWrapper = 0x0047FF40u;
    PS2Runtime::RecompiledFunction g_originalCreateThread = nullptr;
    PS2Runtime::RecompiledFunction g_originalStartThread = nullptr;

    void tracedCreateThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t param = getRegU32(ctx, 4);
        uint32_t fields[8] = {};
        for (uint32_t i = 0; i < 8; ++i)
            fields[i] = readU32(rdram, param + 4 * i);
        g_originalCreateThread(rdram, ctx, runtime);
        std::fprintf(stderr,
                     "[mksm-threads] CreateThread(param=0x%08X: status=%u func=0x%08X stack=0x%08X size=0x%X gp=0x%08X prio=%d cur=%d attr=0x%X) = %d\n",
                     param, fields[0], fields[1], fields[2], fields[3], fields[4], static_cast<int>(fields[5]),
                     static_cast<int>(fields[6]), fields[7], static_cast<int>(getRegU32(ctx, 2)));
    }

    void tracedStartThread(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t id = getRegU32(ctx, 4);
        const uint32_t arg = getRegU32(ctx, 5);
        g_originalStartThread(rdram, ctx, runtime);
        std::fprintf(stderr, "[mksm-threads] StartThread(id=%d, arg=0x%08X) = %d\n", static_cast<int>(id), arg,
                     static_cast<int>(getRegU32(ctx, 2)));
    }

    void installThreadTrace(PS2Runtime &runtime)
    {
        const char *flag = std::getenv("MKSM_TRACE_THREADS");
        if (!flag || !*flag || *flag == '0')
            return;
        g_originalCreateThread = runtime.lookupFunction(kCreateThreadWrapper);
        g_originalStartThread = runtime.lookupFunction(kStartThreadWrapper);
        if (!g_originalCreateThread || !g_originalStartThread ||
            !runtime.replaceFunction(kCreateThreadWrapper, tracedCreateThread) ||
            !runtime.replaceFunction(kStartThreadWrapper, tracedStartThread))
        {
            std::fprintf(stderr, "[mksm-threads] cannot install the trace\n");
            return;
        }
        std::fprintf(stderr, "[mksm-threads] tracing CreateThread and StartThread\n");
    }

    // The bone-parent walks' guard, always on (MKSM_NODE_LOOP_GUARD=0 removes it): sub_0023CB98 climbs a node's parent
    // links (+0x40) up to the root (object + 0x50), writing each node into the array at 0x6637F8, with no bound. When a
    // node is used before the load links it (its parent is itself: in a save load on 2026-12-08, while the new game's
    // opening cutscene loads on 2026-12-19 and 12-20, about one game in twenty), the walk wrote that address over all
    // memory, wrapping past 32 MB: the room's map word, the CRI file system's callback (the black screen) and the rest.
    // The guard walks the chain first (read only); when it loops it skips the call (that bone is not updated that
    // frame) and logs one [mksm-nodeloop] line, the first four times; MKSM_TRACE_NODE_LOOP=1 adds the nodes in hex.
    constexpr uint32_t kParentWalkAddress = 0x0023CB98u;
    constexpr uint32_t kParentWalk2Address = 0x0023CA20u; // the same walk, which also skips objects with +0x1000 == 1
    constexpr uint32_t kParentWalkFirstWord = 0x27BDFFA0u;
    constexpr uint32_t kSceneSlots = 0x00668A20u;
    PS2Runtime::RecompiledFunction g_originalParentWalk = nullptr;
    PS2Runtime::RecompiledFunction g_originalParentWalk2 = nullptr;
    uint32_t g_parentLoopReports = 0;
    uint32_t g_parentLoopSkips = 0;

    bool isRamAddress(uint32_t address)
    {
        return (address & 0x1FFFFFFFu) < 0x02000000u - 0x200u;
    }

    bool parentWalkLoops(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t function)
    {
        const uint32_t self = getRegU32(ctx, 4);
        const uint32_t index = getRegU32(ctx, 5);
        if (isRamAddress(self))
        {
            const uint32_t slot = readU32(rdram, self + 0x68u);
            const uint32_t object = readU32(rdram, kSceneSlots + slot * 0x18u + 8u);
            // the walks' own early returns: nothing drawn yet ([0x4F4EE0] = 0), or the object loading (+0x1000 = 1),
            // which sub_0023CB98 tests only while [0x4F531C] is set
            const bool walks = readU32(rdram, 0x004F4EE0u) != 0u &&
                               !(isRamAddress(object) && readU32(rdram, object + 0x1000u) == 1u &&
                                 (function != kParentWalkAddress || readU32(rdram, 0x004F531Cu) != 0u));
            if (walks && isRamAddress(object) && isRamAddress(readU32(rdram, object + 0x18u)))
            {
                const uint32_t first = readU32(rdram, object + 0x18u) + index * 0x1C0u;
                const uint32_t root = object + 0x50u;
                uint32_t node = first;
                uint32_t steps = 0;
                while (node != 0u && node != root && isRamAddress(node) && steps < 4096u)
                {
                    node = readU32(rdram, node + 0x40u);
                    ++steps;
                }
                if (steps == 4096u)
                {
                    ++g_parentLoopSkips;
                    if (g_parentLoopReports >= 4u && (g_parentLoopSkips % 600u) == 0u)
                        std::fprintf(stderr, "[mksm-nodeloop] %u walks skipped so far (object 0x%08X, loading=%u)\n",
                                     g_parentLoopSkips, object, readU32(rdram, object + 0x1000u));
                    if (g_parentLoopReports++ < 4u)
                    {
                        static const bool dumpNodes = [] {
                            const char *v = std::getenv("MKSM_TRACE_NODE_LOOP");
                            return v && *v && *v != '0';
                        }();
                        std::fprintf(stderr,
                                     "[mksm-nodeloop] parent links loop in 0x%08X: self=0x%08X slot=%u object=0x%08X nodes=0x%08X "
                                     "index=%u first=0x%08X loading=%u [0x4F4EE0]=%u [0x4F531C]=%u ra=0x%08X thread=%d\n",
                                     function, self, slot, object, readU32(rdram, object + 0x18u), index, first,
                                     readU32(rdram, object + 0x1000u), readU32(rdram, 0x004F4EE0u),
                                     readU32(rdram, 0x004F531Cu), getRegU32(ctx, 31),
                                     runtime->eeScheduler().currentThreadId());
                        node = first;
                        for (int i = 0; dumpNodes && i < 6; ++i)
                        {
                            std::fprintf(stderr, "[mksm-nodeloop]  node 0x%08X:", node);
                            for (uint32_t w = 0; w < 0x1C0u; w += 4u)
                                std::fprintf(stderr, "%s%08X", (w % 32u) == 0u ? "\n[mksm-nodeloop]   " : " ",
                                             readU32(rdram, node + w));
                            std::fprintf(stderr, "\n");
                            const uint32_t parent = readU32(rdram, node + 0x40u);
                            if (parent == node || !isRamAddress(parent))
                                break;
                            node = parent;
                        }
                    }
                    ctx->pc = getRegU32(ctx, 31);
                    return true;
                }
            }
        }
        return false;
    }

    void guardedParentWalk(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (!parentWalkLoops(rdram, ctx, runtime, kParentWalkAddress))
            g_originalParentWalk(rdram, ctx, runtime);
    }

    void guardedParentWalk2(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (!parentWalkLoops(rdram, ctx, runtime, kParentWalk2Address))
            g_originalParentWalk2(rdram, ctx, runtime);
    }

    // LinkBones (0x255260, model a0, parent table a1: per bone the parent's index, -1 for the root) links bone i under
    // bones[table[i]]; an entry naming the bone itself makes it its own parent (+0x40 = +0x44 = itself), and the parent
    // walks then wrote over all memory or the bone solver spun (2026-12-20: the new game's opening cutscene, about one
    // game in twenty, a model of scene slot 2). Such an entry is linked to the root for the call (the table is given back
    // as it was) and logged with the caller and the table ([mksm-bones]).
    constexpr uint32_t kLinkBonesAddress = 0x00255260u, kLinkBonesFirstWord = 0x27BDFF60u;
    PS2Runtime::RecompiledFunction g_originalLinkBones = nullptr;
    uint32_t g_linkBonesReports = 0;

    void guardedLinkBones(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t model = getRegU32(ctx, 4), table = getRegU32(ctx, 5);
        std::vector<uint32_t> selfEntries;
        if (isRamAddress(model) && table != 0u && isRamAddress(table))
        {
            const int32_t count = static_cast<int32_t>(readU32(rdram, model + 0x30u));
            for (int32_t i = 0; i < count && i < 4096; ++i)
            {
                if (static_cast<int32_t>(readU32(rdram, table + static_cast<uint32_t>(i) * 4u)) == i)
                    selfEntries.push_back(static_cast<uint32_t>(i));
            }
            if (!selfEntries.empty() && g_linkBonesReports++ < 16u)
            {
                std::string entries;
                for (int32_t i = 0; i < count && i < 12; ++i)
                {
                    char text[16];
                    std::snprintf(text, sizeof(text), " %d", static_cast<int32_t>(readU32(rdram, table + i * 4u)));
                    entries += text;
                }
                std::fprintf(stderr,
                             "[mksm-bones] LinkBones: %zu bone(s) their own parent (first %u), model=0x%08X bones=%d "
                             "table=0x%08X:%s ra=0x%08X; linked to the root\n",
                             selfEntries.size(), selfEntries.front(), model, count, table, entries.c_str(),
                             getRegU32(ctx, 31));
            }
            for (uint32_t i : selfEntries)
                writeU32(rdram, table + i * 4u, 0xFFFFFFFFu);
        }
        const uint64_t unwinds = runtime->checkpointUnwinds();
        g_originalLinkBones(rdram, ctx, runtime);
        // a checkpoint inside LinkBones' loop unwinds it: it goes on later from the dispatcher, the table must stay
        // as patched until then (the root is as good an end state as the bone's own index)
        if (runtime->checkpointUnwinds() != unwinds)
            return;
        for (uint32_t i : selfEntries)
            writeU32(rdram, table + i * 4u, i);
    }

    // Full Scenery (enhancements.full_scenery, MKSM_FULL_SCENERY, on unless 0; Classic mode sets 0; the user, 2026-12-20:
    // culling by the camera's view, at 4:3 and wide alike): the room's meshes reach the frustum test only through the list of the zone
    // the hero stands in (BuildViewLists 0x257820: a mesh's +0x130 holds a bit per zone 0..31; at 0x6665A8 + zone * 16
    // the opaque list, the other list and their counts, at 0x6667A8 every mesh in the game's order), so with a wide
    // picture or a turned camera the scenery of the zones it looks into is missing. The zones are boxes (0x307748): for
    // volume i (0..15) the id 0x515DA0[i] is both a mesh and a node of the room's model (actor 0x5E3A80): the mesh's
    // eight local corners at +0x90 + k * 0x10, moved by the node's world position (+0xA0; a non-zero signed byte at
    // +0x15C names the node to use instead). Each frame the zones whose box is inside the camera's planes (0x77FC20, six
    // {n, d}, inside where n.p + d > 0) are added to the hero's zone, and DrawModelMeshes' two calls of CullAndSortMeshes
    // 0x242D60 (returning to 0x249960 and 0x2499A8) get the meshes of those zones, in list 32's order, from a buffer of
    // ours; the game's own frustum test then culls them. A zone forced by a script (visoverride, 0x515E24) is kept.
    constexpr uint32_t kCullMeshesAddress = 0x00242D60u, kCullMeshesFirstWord = 0x27BDFE80u;
    constexpr uint32_t kCullOpaqueReturn = 0x00249960u, kCullOtherReturn = 0x002499A8u;
    constexpr uint32_t kViewListsAll = 0x006667A8u; // {opaque, other, opaque count, other count}
    constexpr uint32_t kCurrentZone = 0x00642B14u, kForcedZone = 0x00515E24u, kZoneVolumes = 0x00515DA0u;
    constexpr uint32_t kFrustumPlanes = 0x0077FC20u, kSceneryListCapacity = 4096u;
    PS2Runtime::RecompiledFunction g_originalCullMeshes = nullptr;
    bool g_sceneryView = false;
    bool g_sceneryTrace = false;
    uint32_t g_sceneryLists[2] = {0u, 0u};

    void setArgU32(R5900Context *ctx, int reg, uint32_t value)
    {
        ctx->r[reg] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(value)));
    }

    float readF32(const uint8_t *rdram, uint32_t address)
    {
        const uint32_t bits = readU32(rdram, address);
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    // The zones whose volume is inside the camera's view, the current one included; 0 while a zone is forced or the
    // room's data is not there.
    uint32_t zonesInView(const uint8_t *rdram, uint32_t current)
    {
        if (readU32(rdram, kForcedZone) != 0xFFFFFFFFu || current >= 32u)
            return 0u;
        const uint32_t slot = readU32(rdram, 0x005E3A80u + 0x68u);
        if (slot >= 64u)
            return 0u;
        const uint32_t model = readU32(rdram, 0x0067C890u + slot * 12u + 0x10u);
        const uint32_t instance = readU32(rdram, 0x00668A20u + slot * 0x18u + 8u);
        if (!isRamAddress(model) || !isRamAddress(instance))
            return 0u;
        const uint32_t meshes = readU32(rdram, model + 0x20u), nodes = readU32(rdram, instance + 0x18u);
        if (!isRamAddress(meshes) || !isRamAddress(nodes))
            return 0u;
        float planes[6][4];
        for (int p = 0; p < 6; ++p)
            for (int c = 0; c < 4; ++c)
                planes[p][c] = readF32(rdram, kFrustumPlanes + p * 16u + c * 4u);
        uint32_t mask = 1u << current;
        for (uint32_t i = 0; i < 16u; ++i)
        {
            const int32_t id = static_cast<int32_t>(readU32(rdram, kZoneVolumes + i * 4u));
            if (id < 0 || id > 4095)
                continue;
            uint32_t node = nodes + static_cast<uint32_t>(id) * 0x1C0u;
            const int8_t other = static_cast<int8_t>(rdram[(node + 0x15Cu) & 0x01FFFFFFu]);
            if (other != 0)
                node = nodes + static_cast<uint32_t>(static_cast<uint8_t>(other)) * 0x1C0u;
            const float px = readF32(rdram, node + 0xA0u), py = readF32(rdram, node + 0xA4u), pz = readF32(rdram, node + 0xA8u);
            const uint32_t mesh = meshes + static_cast<uint32_t>(id) * 0x1D0u;
            float corners[8][3];
            bool finite = std::isfinite(px) && std::isfinite(py) && std::isfinite(pz);
            for (uint32_t k = 0; k < 8u && finite; ++k)
            {
                corners[k][0] = px + readF32(rdram, mesh + 0x90u + k * 0x10u);
                corners[k][1] = py + readF32(rdram, mesh + 0x94u + k * 0x10u);
                corners[k][2] = pz + readF32(rdram, mesh + 0x98u + k * 0x10u);
                finite = std::isfinite(corners[k][0]) && std::isfinite(corners[k][1]) && std::isfinite(corners[k][2]);
            }
            if (!finite)
                continue;
            bool inside = true;
            for (int p = 0; p < 6 && inside; ++p)
            {
                bool anyIn = false;
                for (int k = 0; k < 8 && !anyIn; ++k)
                    anyIn = planes[p][0] * corners[k][0] + planes[p][1] * corners[k][1] + planes[p][2] * corners[k][2] +
                                planes[p][3] > 0.0f;
                inside = anyIn;
            }
            if (inside)
                mask |= 1u << i;
        }
        return mask;
    }

    void sceneryCullMeshes(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t ra = getRegU32(ctx, 31);
        if (!g_sceneryView || (ra != kCullOpaqueReturn && ra != kCullOtherReturn))
            return g_originalCullMeshes(rdram, ctx, runtime);
        const uint32_t other = ra == kCullOtherReturn ? 1u : 0u;
        const uint32_t current = readU32(rdram, kCurrentZone);
        // the zones once a frame, at the opaque call (the other call comes after it in the same draw)
        static uint32_t mask = 0u;
        if (!other)
            mask = zonesInView(rdram, current);
        if (current >= 32u || mask == 0u || mask == (1u << current))
            return g_originalCullMeshes(rdram, ctx, runtime);
        const uint32_t list = readU32(rdram, kViewListsAll + other * 4u);
        const uint32_t count = readU32(rdram, kViewListsAll + 8u + other * 4u);
        const uint32_t buffer = g_sceneryLists[other];
        if (!isRamAddress(list) || !buffer || count > kSceneryListCapacity)
            return g_originalCullMeshes(rdram, ctx, runtime);
        uint32_t kept = 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t mesh = readU32(rdram, list + i * 4u);
            if (isRamAddress(mesh) && (readU32(rdram, mesh + 0x130u) & mask) != 0u)
                writeU32(rdram, buffer + (kept++) * 4u, mesh);
        }
        if (g_sceneryTrace && !other)
        {
            static uint32_t lastMask = 0u;
            if (mask != lastMask)
            {
                lastMask = mask;
                std::fprintf(stderr, "[mksm-scenery] zone %u, zones in view 0x%08X: %u of %u opaque meshes (the zone lists %u)\n",
                             current, mask, kept, count, readU32(rdram, 0x006665A8u + current * 16u + 8u));
            }
        }
        setArgU32(ctx, 5, kept);
        setArgU32(ctx, 6, buffer);
        g_originalCullMeshes(rdram, ctx, runtime);
    }

    void installScenery(PS2Runtime &runtime)
    {
        const char *mode = std::getenv("MKSM_FULL_SCENERY");
        g_sceneryView = !(mode && *mode == '0');
        const char *trace = std::getenv("MKSM_TRACE_SCENERY");
        g_sceneryTrace = trace && *trace && *trace != '0';
        if (!g_sceneryView)
            return;
        const uint8_t *rdram = runtime.memory().getRDRAM();
        g_originalCullMeshes = runtime.lookupFunction(kCullMeshesAddress);
        g_sceneryLists[0] = runtime.guestMalloc(kSceneryListCapacity * 4u, 16u);
        g_sceneryLists[1] = runtime.guestMalloc(kSceneryListCapacity * 4u, 16u);
        if (readU32(rdram, kCullMeshesAddress) != kCullMeshesFirstWord || !g_originalCullMeshes || !g_sceneryLists[0] ||
            !g_sceneryLists[1] || !runtime.replaceFunction(kCullMeshesAddress, sceneryCullMeshes))
            std::fprintf(stderr, "[mksm-scenery] cannot hook 0x%08X\n", kCullMeshesAddress);
        else
            std::fprintf(stderr, "[mksm] Full Scenery: the zones in the camera's view are drawn\n");
    }

    void installNodeLoopGuard(PS2Runtime &runtime)
    {
        if (const char *flag = std::getenv("MKSM_NODE_LOOP_GUARD"); flag && *flag == '0')
            return;
        const uint8_t *rdram = runtime.memory().getRDRAM();
        g_originalParentWalk = runtime.lookupFunction(kParentWalkAddress);
        g_originalParentWalk2 = runtime.lookupFunction(kParentWalk2Address);
        if (readU32(rdram, kParentWalkAddress) != kParentWalkFirstWord ||
            readU32(rdram, kParentWalk2Address) != kParentWalkFirstWord || !g_originalParentWalk ||
            !g_originalParentWalk2 || !runtime.replaceFunction(kParentWalkAddress, guardedParentWalk) ||
            !runtime.replaceFunction(kParentWalk2Address, guardedParentWalk2))
        {
            std::fprintf(stderr, "[mksm-nodeloop] cannot install the guard\n");
            return;
        }
        std::fprintf(stderr, "[mksm-nodeloop] guarding the parent walks at 0x%08X and 0x%08X\n", kParentWalkAddress,
                     kParentWalk2Address);
        g_originalLinkBones = runtime.lookupFunction(kLinkBonesAddress);
        if (readU32(rdram, kLinkBonesAddress) != kLinkBonesFirstWord || !g_originalLinkBones ||
            !runtime.replaceFunction(kLinkBonesAddress, guardedLinkBones))
            std::fprintf(stderr, "[mksm-bones] cannot install the LinkBones guard\n");
    }

    // The call trace (MKSM_TRACE_CALLS, MKSM_TRACE_STRINGS, MKSM_TRACE_SUMMARY, MKSM_TRACE_WATCH), the thread and GS
    // summaries and the profilers (MKSM_PROFILE, MKSM_PROFILE_THREAD) are the runtime's PS2X_TRACE_CALLS ... PS2X_PROFILE
    // (runtime/ps2_bringup_trace.h, patches/0124); z_settings.cpp copies the old names, the tags are [ps2x-calls],
    // [ps2x-watch], [ps2x-threads], [ps2x-gs], [ps2x-prof] and [ps2x-hostprof].
    // The game's code, for the backtraces: the ELF's text segment.
    constexpr uint32_t kGameCodeStart = 0x00100000u;
    constexpr uint32_t kGameCodeEnd = 0x005B2294u;

    // The scripted pad (MKSM_PAD_SCRIPT) and the switch that ignores the real controller and keyboard
    // (MKSM_HOST_PAD=0) are the runtime's PS2X_PAD_SCRIPT and PS2X_HOST_PAD (patches/0116, runtime/ps2_pad_script.h);
    // z_settings.cpp copies the old names. Giving the pad back to the player respects the switch.
    void releasePad()
    {
        if (ps2PadHostDisabled(std::getenv("PS2X_HOST_PAD")))
            ps2_stubs::setPadOverrideState(0xFFFFu, 0x80, 0x80, 0x80, 0x80);
        else
            ps2_stubs::clearPadOverrideState();
    }

    // PS2X_DEINTERLACE=0 (MKSM_DEINTERLACE=0) shows the fields of the game's field rendering one by one instead of weaving them into the
    // full-height picture (patches/0017, 0019). MKSM_FILTER=nearest scales the picture to the window with nearest
    // sampling instead of bilinear filtering (patches/0019). MKSM_ASPECT=<w>:<h> or "window" sets the aspect the window
    // shows the picture at: 4:3, the TV's, by default (patches/0018); "window" follows the window's shape as it is
    // resized. Other than 4:3, the game's 3D view follows: 0x4F4E08 holds the horizontal scale of its projection,
    // (4/3) / aspect, read where the projection is set up (0x236D70, 0x24A178); 1.0 in the ELF, and the game's own
    // setter (0x2268B0) has no caller. A host thread keeps it in step with the aspect in use. The game's test for its
    // 16:9 camera tuning (0x36FB20: the scale, through the getter 0x2268A0, is 0.75 within 0.0005) is replaced so that
    // any picture wider than about 3:2 gets that tuning. The 2D screens are stretched to the aspect.
    constexpr uint32_t kAspectScaleAddress = 0x004F4E08u;

    float parseAspect(const char *setting)
    {
        float w = 0.0f;
        float h = 0.0f;
        char colon = 0;
        if (setting && std::sscanf(setting, "%f%c%f", &w, &colon, &h) == 3 && colon == ':' && w > 0.0f && h > 0.0f)
            return w / h;
        return -1.0f;
    }

    constexpr uint32_t kWidescreenTestAddress = 0x0036FB20u;
    constexpr uint32_t kWidescreenTestFirstWord = 0x27BDFFE0u; // addiu sp, sp, -0x20

    void widescreenTest(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        ctx->pc = getRegU32(ctx, 31);
        float scale = 1.0f;
        std::memcpy(&scale, rdram + kAspectScaleAddress, sizeof(scale));
        setReturnU32(ctx, scale <= 0.9f ? 1u : 0u); // 0.9: an aspect of (4/3) / 0.9, about 1.48
    }

    // The front end's Flash clips keep their 4:3 shape on a wider picture: each clip shape is drawn with the matrix at
    // 0x4F45D0 (x' = m0 x + m1 y + m2, in twips of the 640-wide screen; set per element by 0x230D90), and the shape hook
    // (shapeDrawBefore) squeezes its x by the 3D view's scale k = (4/3) / aspect for the game's draw of that shape. A
    // shape keeps its distance from the screen's edge on its side (the main menu's rows and logo on the left, as on a
    // 4:3 screen); one near the centre, or nearly as wide as the screen (a background), stays centred. Text the port
    // draws in a shape's place follows the same anchor. MKSM_WIDE_2D=stretch keeps the clips stretched to the picture.
    // The default for now (the user, 2026-12-11) is MKSM_WIDE_2D=center: every 2D piece, backgrounds too, is squeezed
    // into a 4:3 box in the middle of the picture, while the 3D view is as wide as the aspect; MKSM_WIDE_2D=anchor is
    // the anchored layout above (the HUD at the picture's edges, the Start screen's stretched frame), still in work.
    constexpr uint32_t kScreenWidthAddress = 0x004F500Cu; // 640
    bool g_wide2d = true;
    bool g_wideCenter = true; // MKSM_WIDE_2D=center
    float g_wideA = 1.0f, g_wideB = 0.0f; // the anchor of the shape being drawn (wideAnchor)

    // x' = a x + b (frame pixels) for a box from left to right: a background (nearly the screen's width) stays as it
    // is, stretched over the picture
    std::pair<float, float> wideAnchor(const uint8_t *rdram, float left, float right, float frameWidth = 0.0f)
    {
        float k = 1.0f;
        std::memcpy(&k, rdram + kAspectScaleAddress, sizeof(k));
        if (!g_wide2d || !(k > 0.05f && k < 0.999f))
            return {1.0f, 0.0f};
        const float width = frameWidth > 0.0f ? frameWidth
                                              : static_cast<float>(static_cast<int32_t>(readU32(rdram, kScreenWidthAddress)));
        const float centre = width * 0.5f, middle = (left + right) * 0.5f;
        if (g_wideCenter)
            return {k, centre * (1.0f - k)};
        if (right - left >= width * 0.95f)
            return {1.0f, 0.0f};
        if (std::fabs(middle - centre) <= width * 0.08f)
            return {k, centre * (1.0f - k)};
        return {k, middle < centre ? 0.0f : width * (1.0f - k)};
    }

    // A clip element (0x373BA8 draws its shapes with the element in s2) is anchored as a whole, by the box of all its
    // shapes in its last draw: a background made of tiles stays whole, a row keeps its picture and its text together.
    struct WideElement
    {
        float left = INFINITY, right = -INFINITY;         // this draw so far
        float lastLeft = INFINITY, lastRight = -INFINITY; // the last whole draw
        std::chrono::steady_clock::time_point at{};       // its last shape
    };
    std::unordered_map<uint32_t, WideElement> g_wideElements, g_wideClips;
    uint32_t g_wideLastElement = 0, g_wideLastClip = 0;
    std::set<uint32_t> g_wideFullClips; // clips with an element across the screen

    // The boxes of the dialogs and panels drawn lately, with their anchors: text and rectangles drawn inside one (its
    // rows, its button hints) take its anchor, so that they stay in it.
    struct WideRegion
    {
        float left, right, top, bottom;
        std::pair<float, float> anchor;
        std::chrono::steady_clock::time_point at;
        bool stretch = false; // Ko-op's top bar: what lies in it is placed by topStretchX, each piece at its own x
    };
    std::vector<WideRegion> g_wideRegions;

    // OpenShao's TopStretch for Ko-op's shared top bar: x' = c + k (x - c) + c (1 - k) clamp((x - c) / h), h the bar's
    // half width (225 of 640). Beyond h a piece keeps its 4:3 size at its edge (as a side's pieces do); within, the bar
    // stretches between them
    float topStretchX(float k, float width, float px)
    {
        const float c = width * 0.5f, h = width * (225.0f / 640.0f);
        return c + k * (px - c) + c * (1.0f - k) * std::clamp((px - c) / h, -1.0f, 1.0f);
    }
    // a piece inside the bar moved as a whole (text, a rectangle): its middle goes where the stretch puts it
    std::pair<float, float> topStretchAnchor(float k, float width, float left, float right)
    {
        const float middle = (left + right) * 0.5f;
        return {k, topStretchX(k, width, middle) - k * middle};
    }
    // the strings the port queued lately (their centre and top): they keep their own anchor, not a dialog's they lie in
    // (the main menu's rows behind the Quit box)
    struct WidePortText
    {
        float centre, top;
        std::chrono::steady_clock::time_point at;
    };
    std::vector<WidePortText> g_widePortTexts;

    void noteWidePortText(float centre, float top)
    {
        const auto now = std::chrono::steady_clock::now();
        g_widePortTexts.erase(std::remove_if(g_widePortTexts.begin(), g_widePortTexts.end(),
                                             [&](const WidePortText &t) { return now - t.at > std::chrono::milliseconds(100); }),
                              g_widePortTexts.end());
        if (g_widePortTexts.size() < 256u)
            g_widePortTexts.push_back({centre, top, now});
    }

    bool isWidePortText(float left, float right, float top, float bottom)
    {
        const float centre = (left + right) * 0.5f;
        for (const WidePortText &t : g_widePortTexts)
            if (std::fabs(t.centre - centre) < 4.0f && t.top >= top - 12.0f && t.top <= bottom)
                return true;
        return false;
    }

    void noteWideRegion(float left, float right, float top, float bottom, std::pair<float, float> anchor,
                        bool stretch = false)
    {
        const auto now = std::chrono::steady_clock::now();
        for (WideRegion &region : g_wideRegions)
            if (std::fabs(region.left - left) < 1.0f && std::fabs(region.right - right) < 1.0f &&
                std::fabs(region.top - top) < 1.0f && std::fabs(region.bottom - bottom) < 1.0f)
            {
                region.anchor = anchor, region.at = now, region.stretch = stretch;
                return;
            }
        g_wideRegions.erase(std::remove_if(g_wideRegions.begin(), g_wideRegions.end(),
                                           [&](const WideRegion &r) { return now - r.at > std::chrono::milliseconds(200); }),
                            g_wideRegions.end());
        if (g_wideRegions.size() < 64u)
            g_wideRegions.push_back({left, right, top, bottom, anchor, now, stretch});
    }

    const WideRegion *wideRegionOf(float left, float right, float top, float bottom)
    {
        const auto now = std::chrono::steady_clock::now();
        const WideRegion *best = nullptr;
        for (const WideRegion &region : g_wideRegions)
            if (now - region.at <= std::chrono::milliseconds(200) && left >= region.left - 4.0f &&
                right <= region.right + 4.0f && top >= region.top - 4.0f && bottom <= region.bottom + 4.0f &&
                (!best || region.right - region.left < best->right - best->left))
                best = &region;
        return best;
    }
    std::unordered_map<uint32_t, WideElement> g_wideDialogs; // their other shapes
    uint32_t g_wideLastDialog = 0;
    std::unordered_map<uint32_t, WideElement> g_wideDialogYs; // their tops and bottoms (as left and right)
    uint32_t g_wideLastDialogY = 0;

    // the box of a clip's or an element's shapes, this draw and the last
    std::pair<float, float> wideBox(std::unordered_map<uint32_t, WideElement> &boxes, uint32_t &lastKey, uint32_t key,
                                    float left, float right)
    {
        if (boxes.size() > 4096u)
            boxes.clear();
        WideElement &e = boxes[key];
        // a new draw: another key since, or a frame later (a clip draws its shapes within a millisecond or two)
        const auto now = std::chrono::steady_clock::now();
        const bool stale = now - e.at > std::chrono::milliseconds(4);
        e.at = now;
        if (key != lastKey || stale)
        {
            if (e.right >= e.left)
                e.lastLeft = e.left, e.lastRight = e.right;
            e.left = INFINITY, e.right = -INFINITY;
            lastKey = key;
        }
        e.left = std::min(e.left, left), e.right = std::max(e.right, right);
        const bool last = e.lastRight >= e.lastLeft;
        return {last ? std::min(e.lastLeft, e.left) : e.left, last ? std::max(e.lastRight, e.right) : e.right};
    }

    // MKSM_TRACE_WIDE=1: each new 2D piece of interest once ([mksm-wide]): shapes across the screen or at its edges
    // (clip player, bitmap, CRC, box) and sprites by their callback (+0x204), to give the pieces their anchors by role
    const bool g_traceWide = [] { const char *t = std::getenv("MKSM_TRACE_WIDE"); return t && std::atoi(t) != 0; }();
    void traceWide(const char *what, uint32_t a, uint32_t b, uint32_t c, float left, float right, float top, float bottom)
    {
        static std::set<std::tuple<const char *, uint32_t, uint32_t, uint32_t, int, int>> seen;
        if (!g_traceWide || seen.size() > 4096u ||
            !seen.insert({what, a, b, c, static_cast<int>(left) / 8, static_cast<int>(right) / 8}).second)
            return;
        std::fprintf(stderr, "[mksm-wide] %s %08X %08X %08X box %.1f,%.1f-%.1f,%.1f\n", what, a, b, c, left, top, right,
                     bottom);
    }

    // A clip that spans the screen from edge to edge is a layer of a background (the menus' scenery, made of tiles, in
    // several clips) or a full-screen fade: it stays as it is. Otherwise each element has its anchor.
    std::pair<float, float> wideElementAnchor(const uint8_t *rdram, uint32_t player, uint32_t clip, uint32_t element,
                                              float left, float right, float top, float bottom, bool solid = false)
    {
        const float width = static_cast<float>(static_cast<int32_t>(readU32(rdram, kScreenWidthAddress)));
        // a clip with one element across the screen (a dialog's dimming layer) is not a background of tiles
        if (right - left >= width * 0.95f)
            g_wideFullClips.insert(player);
        const std::pair<float, float> clipBox = wideBox(g_wideClips, g_wideLastClip, player, left, right);
        const std::pair<float, float> elementBox = wideBox(g_wideElements, g_wideLastElement, element, left, right);
        const std::pair<float, float> anchor = wideAnchor(rdram, 0.0f, 1.0f); // (k, centre (1 - k)), or none
        if (anchor.first != 1.0f && g_wideCenter && solid && right > left)
        {
            // an untextured shape (a clear, a fade, a dialog's dimming) covers the side bars too: across the screen it
            // stays as it is; a piece at an edge (the dimming around a dialog's opening) keeps the edge and reaches the
            // squeezed box. Pieces outside the frame (a wipe sliding in) keep the box.
            const bool atLeft = left <= width * 0.02f && left >= -width * 0.02f;
            const bool atRight = right >= width * 0.98f && right <= width * 1.02f;
            if (atLeft && atRight)
                return {1.0f, 0.0f};
            if (atLeft || atRight)
            {
                const float to = (atLeft ? right : left) * anchor.first + anchor.second; // the inner end, squeezed
                const float s = atLeft ? (to - left) / (right - left) : (right - to) / (right - left);
                return {s, atLeft ? left - s * left : to - s * left};
            }
        }
        if (anchor.first == 1.0f || g_wideCenter)
            return anchor;
        (void)clip;
        const bool dialog = g_wideFullClips.count(player) != 0u;
        if (clipBox.first <= width * 0.02f && clipBox.second >= width * 0.98f && !dialog)
            return {1.0f, 0.0f};
        if (dialog && right - left < width * 0.95f)
        {
            // a dialog over a dimming layer: its box and contents keep together. The dimming is drawn as pieces around
            // the box (strips across the screen above and below it, and at the left and right edges): a piece at an
            // edge keeps the edge and reaches the squeezed box.
            const bool atLeft = left <= width * 0.02f, atRight = right >= width * 0.98f;
            if (atLeft || atRight)
            {
                const WideElement &d = g_wideDialogs[player];
                if (!(d.lastRight > d.lastLeft) || right <= left)
                    return {1.0f, 0.0f};
                const std::pair<float, float> a = wideAnchor(rdram, d.lastLeft, d.lastRight);
                const float to = atLeft ? right * a.first + a.second : left * a.first + a.second; // the moved end
                const float s = atLeft ? (to - left) / (right - left) : (right - to) / (right - left);
                return {s, atLeft ? left - s * left : to - s * left};
            }
            const std::pair<float, float> box = wideBox(g_wideDialogs, g_wideLastDialog, player, left, right);
            const std::pair<float, float> y = wideBox(g_wideDialogYs, g_wideLastDialogY, player, top, bottom);
            const std::pair<float, float> anchor = wideAnchor(rdram, box.first, box.second);
            noteWideRegion(box.first, box.second, y.first, y.second, anchor);
            return anchor;
        }
        return wideAnchor(rdram, elementBox.first, elementBox.second);
    }

    void aspectLoop(PS2Runtime *runtime)
    {
        uint8_t *rdram = runtime->memory().getRDRAM();
        float reported = 0.0f;
        for (;;)
        {
            const float aspect = std::max(runtime->shownDisplayAspect(), 0.1f);
            const float scale = (4.0f / 3.0f) / aspect;
            float current = 0.0f;
            std::memcpy(&current, rdram + kAspectScaleAddress, sizeof(current));
            if (current != scale)
            {
                std::memcpy(rdram + kAspectScaleAddress, &scale, sizeof(scale));
                const float change = aspect > reported ? aspect - reported : reported - aspect;
                if (change > 0.001f)
                {
                    std::fprintf(stderr, "[mksm-aspect] picture %.3f:1, 3D view scaled by %.4f\n", aspect, scale);
                    reported = aspect;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    // MKSM_MONITOR=<n> opens the window on monitor n: 1 is the primary, 2 and up the others from left to right (unset
    // or 0 leaves it where Windows puts it). A host thread waits for the runtime's window (GLFW's window class, in this
    // process) and places it in that monitor's work area, keeping its size, with the console window beside it.
    BOOL CALLBACK collectMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM data)
    {
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(monitor, &info))
            reinterpret_cast<std::vector<MONITORINFO> *>(data)->push_back(info);
        return TRUE;
    }

    struct GameWindowSearch
    {
        DWORD process = 0;
        HWND found = nullptr;
    };

    BOOL CALLBACK findGameWindow(HWND window, LPARAM data)
    {
        auto *search = reinterpret_cast<GameWindowSearch *>(data);
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        wchar_t windowClass[16] = {};
        if (process == search->process && IsWindowVisible(window) && GetClassNameW(window, windowClass, 16) > 0 &&
            std::wcscmp(windowClass, L"GLFW30") == 0)
        {
            search->found = window;
            return FALSE;
        }
        return TRUE;
    }

    HWND consoleWindowToMove();

    void placeWindowLoop(unsigned monitor)
    {
        GameWindowSearch search;
        search.process = GetCurrentProcessId();
        for (int attempt = 0; attempt < 600 && !search.found; ++attempt)
        {
            EnumWindows(findGameWindow, reinterpret_cast<LPARAM>(&search));
            if (!search.found)
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (!search.found)
        {
            std::fprintf(stderr, "[mksm] MKSM_MONITOR: the game window did not appear\n");
            return;
        }
        std::vector<MONITORINFO> monitors;
        EnumDisplayMonitors(nullptr, nullptr, collectMonitor, reinterpret_cast<LPARAM>(&monitors));
        std::stable_sort(monitors.begin(), monitors.end(), [](const MONITORINFO &a, const MONITORINFO &b) {
            const bool aPrimary = (a.dwFlags & MONITORINFOF_PRIMARY) != 0;
            const bool bPrimary = (b.dwFlags & MONITORINFOF_PRIMARY) != 0;
            if (aPrimary != bPrimary)
                return aPrimary;
            return a.rcMonitor.left < b.rcMonitor.left;
        });
        if (monitor > monitors.size())
        {
            std::fprintf(stderr, "[mksm] MKSM_MONITOR=%u: there are %u monitor(s), the window stays\n", monitor,
                         static_cast<unsigned>(monitors.size()));
            return;
        }
        const RECT area = monitors[monitor - 1u].rcWork;
        RECT window{};
        GetWindowRect(search.found, &window);
        const LONG width = window.right - window.left;
        const LONG height = window.bottom - window.top;
        const HWND console = consoleWindowToMove();
        // With a console window beside it, the game goes to the right edge and the console fills the space on the
        // left; alone, it is centred.
        const LONG x = console ? (std::max)(area.left, area.right - width)
                               : area.left + (std::max)(0L, (area.right - area.left - width) / 2);
        const LONG y = area.top + (std::max)(0L, (area.bottom - area.top - height) / 2);
        SetWindowPos(search.found, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (console)
        {
            const LONG consoleWidth = (std::max)(480L, x - area.left);
            SetWindowPos(console, nullptr, area.left, area.top, consoleWidth, area.bottom - area.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        std::fprintf(stderr, "[mksm] the window is on monitor %u of %u%s\n", monitor,
                     static_cast<unsigned>(monitors.size()), console ? ", the console beside it" : "");
    }

    // The window of the console the game writes to, when it is one the user sees: a classic console window, or the
    // Windows Terminal window that owns the console's pseudo window. Any other host (an editor's terminal, a
    // redirected run) is left alone.
    HWND consoleWindowToMove()
    {
        const HWND console = GetConsoleWindow();
        if (!console)
            return nullptr;
        if (IsWindowVisible(console))
            return console;
        const HWND owner = GetWindow(console, GW_OWNER);
        if (!owner || !IsWindowVisible(owner))
            return nullptr;
        DWORD process = 0;
        GetWindowThreadProcessId(owner, &process);
        HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process);
        if (!handle)
            return nullptr;
        wchar_t path[MAX_PATH] = {};
        DWORD size = MAX_PATH;
        const bool named = QueryFullProcessImageNameW(handle, 0, path, &size) != 0;
        CloseHandle(handle);
        const wchar_t *name = std::wcsrchr(path, L'\\');
        return named && name && _wcsicmp(name + 1, L"WindowsTerminal.exe") == 0 ? owner : nullptr;
    }

    // MKSM_VOLUME=<percent> sets the volume of the game's sound output (raylib's master volume, applied to the SPU2's
    // stream), once the audio device is open.

    void startVolume()
    {
        const char *setting = std::getenv("MKSM_VOLUME");
        if (!setting || !*setting)
            return;
        const float volume = (std::min)(100.0f, (std::max)(0.0f, static_cast<float>(std::atof(setting)))) / 100.0f;
        std::thread([volume]() {
            for (int attempt = 0; attempt < 600 && !IsAudioDeviceReady(); ++attempt)
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            if (!IsAudioDeviceReady())
                return;
            SetMasterVolume(volume);
            std::fprintf(stderr, "[mksm] sound volume %.0f %%\n", volume * 100.0f);
        }).detach();
    }

    void startWindowPlacement()
    {
        const char *setting = std::getenv("MKSM_MONITOR");
        const int monitor = setting ? std::atoi(setting) : 0;
        if (monitor > 0)
            std::thread(placeWindowLoop, static_cast<unsigned>(monitor)).detach();
    }


    // The aspect a setting names: <w>:<h>, or 0 for "window" (the picture fills the window); -1 when it is neither.
    float aspectOfSetting(const char *setting)
    {
        if (!setting || !*setting)
            return 4.0f / 3.0f;
        if (std::strcmp(setting, "window") == 0)
            return 0.0f;
        return parseAspect(setting);
    }

    void configureDisplay(PS2Runtime &runtime)
    {
        g_displayRuntime = &runtime;
        // The 3D view follows the aspect in use from the start, 4:3 included (a scale of 1.0, the ELF's own, and the
        // replaced test then answers as the game's), so that the settings menu can change the aspect while the game
        // runs.
        if (readU32(runtime.memory().getRDRAM(), kWidescreenTestAddress) == kWidescreenTestFirstWord &&
            runtime.replaceFunction(kWidescreenTestAddress, widescreenTest))
            std::fprintf(stderr, "[mksm-aspect] the 16:9 camera tuning applies to pictures wider than about 3:2\n");
        std::thread(aspectLoop, &runtime).detach();
        {
            const char *wide2d = std::getenv("MKSM_WIDE_2D");
            g_wide2d = !(wide2d && std::string(wide2d) == "stretch");
            g_wideCenter = g_wide2d && !(wide2d && std::string(wide2d) == "anchor");
        }

        const char *filter = std::getenv("MKSM_FILTER");
        if (filter && std::strcmp(filter, "nearest") == 0)
        {
            ps2SetHostSmoothScaling(false);
            std::fprintf(stderr, "[mksm] nearest scaling (MKSM_FILTER=nearest)\n");
        }
        const char *deinterlace = std::getenv("PS2X_DEINTERLACE");
        if (deinterlace && deinterlace[0] == '0')
        {
            runtime.gs().setFieldBlending(false);
            std::fprintf(stderr, "[mksm] field blending off (PS2X_DEINTERLACE=0, MKSM_DEINTERLACE=0)\n");
        }
        const char *setting = std::getenv("MKSM_ASPECT");
        if (!setting || !*setting)
            return;
        const float aspect = aspectOfSetting(setting);
        if (aspect < 0.0f)
        {
            std::fprintf(stderr, "[mksm] MKSM_ASPECT=%s is not <w>:<h> or window; the picture stays 4:3\n", setting);
            return;
        }
        runtime.setDisplayAspect(aspect);
        std::fprintf(stderr, "[mksm] display aspect %s\n", setting);
    }

    // PC settings in the pause menu (Select in a level): a row "PC Settings" after Options opens the Game Options
    // container with the PC rows in place of the game's (docs/QOL.md section 1, docs/research/2026-12-10-options-menu.md
    // section 6). The container's list is the game's generic text menu: its descriptor (0x4C7F28) points at a row table
    // of {text id, 0} ended by 0xFFFFFFFF (+0x54), a draw callback (+0x58) and an event callback (+0x60), and keeps the
    // cursor at +0x6C. On the PC page the row table is one of the PC rows (labels are port strings, so a text pack
    // translates them), the event callback is wrapped to change a PC row's value on Left/Right (events 2 and 3), keep it
    // on Accept (4: written to settings.ini) and restore it on Back (6), and the draw callback to draw the selected PC
    // row's value as the game draws the camera row's. While the game's own callbacks run there, the cursor they read is
    // moved past their six rows, where they do nothing (they would change the music volume or the camera), except for
    // Up and Down (events 0 and 1), which move the cursor over the rows of the table given, and for the list drawing
    // nested in the draw callback, which takes the move off again. The description box shows game text 0x593 + cursor (the row's own label for the first five): while it is drawn for a
    // PC row, that entry of the text table points at the row's label. Every row applies at once (the language is the
    // launcher's only). The game's Options row shows its own six rows.
    // The pause list (descriptor 0x4C7368, rows at +0x54, cursor at +0x6C: Continue, Options, Exit Game in the table
    // 0x4C72C8) is refilled at each opening into the buffer 0x4C72E8 and its rows counted into +0x64 (the box's size);
    // the PC row is put in after Options, and the count raised, whenever the list is drawn without it. The PC row's
    // handler is the Options row's (0x1AA900: the saved settings copied to the working copy, the container shown); a
    // hook on it reads the pause list's cursor to tell which row was taken.
    // The engine's list drawing (0x1981A8: manager, descriptor) measures the rows (0x198EE0) and draws them (0x1988D8)
    // from the descriptor's table, every row from the first: the game's lists never had more than fit. While it draws
    // this list, the descriptor points at a table of the six rows of a window that follows the cursor, and the cursor
    // is the one within the window.
    constexpr uint32_t kOptionListDescriptor = 0x004C7F28u;
    constexpr uint32_t kOptionListRows = kOptionListDescriptor + 0x54u;
    constexpr uint32_t kOptionListCursor = kOptionListDescriptor + 0x6Cu;
    constexpr uint32_t kOptionGameRowTable = 0x004C7EF0u;
    constexpr uint32_t kOptionGameRows = 6u;
    constexpr uint32_t kOptionDescriptionText = 0x593u;
    constexpr uint32_t kDrawCenteredText = 0x002F53A0u; // (x, y, alpha, 1, text), as the camera row's value
    constexpr uint32_t kTextOn = 1481u;
    constexpr uint32_t kTextOff = 1482u;
    enum : uint32_t
    {
        kOptionEventDown = 1u,
        kOptionEventLeft = 2u,
        kOptionEventRight = 3u,
        kOptionEventAccept = 4u,
        kOptionEventBack = 6u
    };

    struct PcChoice
    {
        const char *value; // as settings.ini holds it
        const char *text;  // shown as it is (Latin-1), when no id below
        uint32_t port;     // a port string, or kTextOn / kTextOff + 0x80000000 for the game's On and Off
    };
    constexpr uint32_t kGameText = 0x80000000u;
    constexpr uint32_t kNoText = 0xFFFFFFFFu;

    struct PcRow
    {
        const char *key;
        uint32_t label; // port string
        bool live;      // applies at once; otherwise at the next start
        std::vector<PcChoice> choices;
        size_t current = 0;
        size_t kept = 0;  // the value of the last Accept (or of the start)
        size_t start = 0; // the value in force since the start
    };

    std::vector<PcRow> g_pcRows;
    uint32_t g_pcRowTable = 0;   // the PC page's row table in guest memory
    constexpr uint32_t kPauseListDescriptor = 0x004C7368u;
    constexpr uint32_t kPauseListRows = kPauseListDescriptor + 0x54u;
    constexpr uint32_t kPauseListCursor = kPauseListDescriptor + 0x6Cu;
    constexpr uint32_t kOptionsRowHandler = 0x001AA900u;
    constexpr uint32_t kPauseListPlaced = kPauseListDescriptor + 0x64u; // the rows the box holds (0x19AAD8's count)
    constexpr uint32_t kPauseRowBuffer = 0x004C72E8u; // the list's rows, filled from the master table 0x4C72C8
    constexpr uint32_t kPauseRowsMax = 15u;           // its room up to the descriptor, end mark included: 16
    bool g_pauseRows = false;      // the PC Settings row is put in
    uint32_t g_pausePcRow = ~0u;   // its index there
    bool g_pcPage = false;         // the Game Options container shows the PC rows
    int g_cursorShiftDepth = 0;    // inside the game's Game Options callbacks
    bool g_cursorShifted = false;  // the cursor they read is past their six rows
    bool g_eventShifted = false;   // the event callback runs shifted (not for Up and Down)
    GuestHook g_optionsRowHook{kOptionsRowHandler, 0x001AA948u, 0x27BDFFF0u, "the pause menu's Options row", nullptr, 0u};
    uint32_t g_pcValueText = 0;  // a guest buffer for the value drawn
    GuestHook g_optionEventHook{0x001A91F0u, 0x001A9748u, 0x27BDFF60u, "the Game Options events", nullptr, 0u};
    GuestHook g_optionDrawHook{0x001A8D20u, 0x001A9048u, 0x27BDFFA0u, "the Game Options drawing", nullptr, 0u};
    GuestHook g_optionDescriptionHook{0x001A9048u, 0x001A91F0u, 0x27BDFF70u, "the Game Options description", nullptr,
                                      0u};
    GuestHook g_listDrawHook{0x001981A8u, 0x001985C0u, 0x27BDFF40u, "the menu list drawing", nullptr, 0u};
    bool g_inPlayListDraw = false; // inside it (the mouse's rows of play)
    bool g_listDrawSettings = false; // the list drawn is Game Options (or its PC page): a click steps a value
    constexpr uint32_t kOptionVisibleRows = 6u; // as many as the game's list, which its box fits
    uint32_t g_windowTable = 0;   // the rows of the window, in guest memory
    uint32_t g_windowStart = 0;   // the first row of the window
    bool g_windowDrawn = false;   // the descriptor points at the window
    uint32_t g_windowSavedCursor = 0;
    uint32_t g_windowSavedVisible = 0;
    bool g_cursorUnshifted = false; // the list drawing sees the cursor without the move (all the rows fit)
    constexpr uint32_t kOptionListVisible = kOptionListDescriptor + 0x64u; // the rows the drawing places
    uint32_t g_descriptionSwap = 0;     // the text table entry pointed at a PC row's label, 0 when none
    uint32_t g_descriptionOriginal = 0; // its value before

    void buildPcRows()
    {
        g_pcRows = {
            {"display.aspect", kPortPcAspect, true,
             {{"4:3", "4:3", kNoText}, {"16:10", "16:10", kNoText}, {"16:9", "16:9", kNoText}, {"21:9", "21:9", kNoText},
              {"window", nullptr, kPortPcFillWindow}}},
            {"display.filter", kPortPcScaling, true, {{"bilinear", nullptr, kPortPcSmooth}, {"nearest", nullptr, kPortPcSharp}}},
            {"display.framerate", kPortPcFramerate, true,
             {{"60", "60", kNoText}, {"120", "120", kNoText}, {"240", "240", kNoText}, {"monitor", nullptr, kPortPcMonitorRate},
              {"uncapped", "Uncapped", kNoText}}},
            {"display.supersampling", kPortPcSupersampling, true,
             {{"1", nullptr, kGameText | kTextOff}, {"2", "2x", kNoText}, {"4", "4x", kNoText}, {"8", "8x", kNoText}, {"16", "16x", kNoText}}},
            {"display.resolution", kPortPcProgressive, true, {{"1", "1x", kNoText}, {"2", "2x", kNoText}}},
            // the native renderer's 1x: the screen's native resolution or a chosen one (patches/0102)
            {"display.screen_resolution", kPortPcScreenResolution, true,
             {{"native", "Native", kNoText}, {"1280x720", "1280x720", kNoText}, {"1600x900", "1600x900", kNoText},
              {"1920x1080", "1920x1080", kNoText}, {"2560x1440", "2560x1440", kNoText},
              {"3840x2160", "3840x2160", kNoText}}},
            // the Enhancements (the launcher's group of that name): the cutscenes' black bars, drawn or not
            {"enhancements.cinematic_bars", kPortPcCinematicBars, true,
             {{"0", nullptr, kGameText | kTextOff}, {"1", nullptr, kGameText | kTextOn}}},
            // the Enhanced Camera (enhancedcam)
            {"enhancements.camera_hold", kPortPcCameraHold, true,
             {{"0", nullptr, kGameText | kTextOff}, {"1", nullptr, kGameText | kTextOn}}},
            {"enhancements.camera_speed", kPortPcCameraSpeed, true,
             {{"0.5", "0.5x", kNoText}, {"0.75", "0.75x", kNoText}, {"1", "1x", kNoText}, {"1.5", "1.5x", kNoText},
              {"2", "2x", kNoText}, {"3", "3x", kNoText}}},
            {"enhancements.camera_smoothing", kPortPcCameraSmoothing, true,
             {{"0", nullptr, kGameText | kTextOff}, {"1", nullptr, kPortPcSmooth}, {"2", nullptr, kPortPcSmoother}}},
            // display.textures (HD or Classic) and game.language are the launcher's only (the user, 2026-12-14)
        };
        for (PcRow &row : g_pcRows)
        {
            const std::string value = mksm_settings::value(row.key);
            bool found = false;
            for (size_t i = 0; i < row.choices.size() && !found; ++i)
                if (value == row.choices[i].value)
                    row.current = i, found = true;
            if (!found && !value.empty())
            {
                // a value set by hand (another aspect, a text pack) keeps its place; its text must outlive the rows
                static std::vector<std::unique_ptr<std::string>> kept;
                kept.push_back(std::make_unique<std::string>(value));
                row.choices.push_back({kept.back()->c_str(), kept.back()->c_str(), kNoText});
                row.current = row.choices.size() - 1u;
            }
            row.kept = row.start = row.current;
        }
    }

    // The text of a game or port string id, as loaded (Latin-1)
    std::string gameText(uint8_t *rdram, uint32_t id)
    {
        const uint32_t table = readU32(rdram, kTextTablePointer) & 0x1FFFFFFFu;
        if (table == 0u || id >= readU32(rdram, kTextCount))
            return {};
        const uint32_t text = readU32(rdram, table + id * 4u) & 0x1FFFFFFFu;
        if (text == 0u || text >= PS2_RAM_SIZE)
            return {};
        const char *start = reinterpret_cast<const char *>(rdram + text);
        return std::string(start, strnlen(start, PS2_RAM_SIZE - text));
    }

    std::string pcValueText(uint8_t *rdram, const PcRow &row)
    {
        const PcChoice &choice = row.choices[row.current];
        std::string text;
        if (choice.port == kNoText)
            text = choice.text;
        else if (choice.port & kGameText)
            text = gameText(rdram, choice.port & ~kGameText);
        else if (g_portTextBase != 0u)
            text = gameText(rdram, g_portTextBase + choice.port);
        if (!row.live && row.current != row.start && g_portTextBase != 0u)
        {
            const std::string format = gameText(rdram, g_portTextBase + kPortPcNextStart);
            const size_t at = format.find("%s");
            if (at != std::string::npos)
                text = format.substr(0, at) + text + format.substr(at + 2u);
        }
        return text;
    }

    void applyPcRow(const PcRow &row)
    {
        const std::string value = row.choices[row.current].value;
        mksm_settings::setValue(row.key, value);
        if (!row.live)
            return;
        const std::string key = row.key;
        if (key == "display.aspect")
            mksm_live::applyAspect(value);
        else if (key == "display.filter")
            mksm_live::applyFilter(value);
        else if (key == "display.framerate")
            mksm_live::applyFramerate(value);
        else if (key == "display.supersampling" || key == "display.resolution" || key == "display.screen_resolution")
            mksm_live::applyPicture();
        else if (key == "enhancements.cinematic_bars")
            setCinematicBars(value == "1");
        else if (key == "enhancements.camera_hold")
            setCameraHold(value == "1");
        else if (key == "enhancements.camera_speed")
            setCameraSpeed(value);
        else if (key == "enhancements.camera_smoothing")
            setCameraSmoothing(value);
    }

    void pcOptionRowsTextLoaded(uint8_t *rdram)
    {
        if (g_pcRowTable == 0u)
            return;
        for (size_t i = 0; i < g_pcRows.size(); ++i)
            writeU32(rdram, g_pcRowTable + i * 8u, g_portTextBase + g_pcRows[i].label);
    }

    PcRow *selectedPcRow(uint8_t *rdram)
    {
        if (!g_pcPage)
            return nullptr;
        uint32_t cursor = readU32(rdram, kOptionListCursor);
        if (g_cursorShifted)
        {
            if (cursor < kOptionGameRows)
                return nullptr;
            cursor -= kOptionGameRows;
        }
        return cursor < g_pcRows.size() ? &g_pcRows[cursor] : nullptr;
    }

    // Around the game's own Game Options callbacks on the PC page: the cursor they read is past their six rows
    void enterGameOptionCallback(uint8_t *rdram)
    {
        if (g_cursorShiftDepth++ == 0 && g_pcPage)
        {
            writeU32(rdram, kOptionListCursor, readU32(rdram, kOptionListCursor) + kOptionGameRows);
            g_cursorShifted = true;
        }
    }

    void leaveGameOptionCallback(uint8_t *rdram)
    {
        if (g_cursorShiftDepth > 0 && --g_cursorShiftDepth == 0 && g_cursorShifted)
        {
            const uint32_t cursor = readU32(rdram, kOptionListCursor);
            if (cursor >= kOptionGameRows)
                writeU32(rdram, kOptionListCursor, cursor - kOptionGameRows);
            g_cursorShifted = false;
        }
    }

    namespace photomode
    {
        bool rowWanted(const uint8_t *rdram); // Photo Mode's row in the pause list (on, not in Versus)
    }
    constexpr uint32_t kPauseContinueHandler = 0x001AA9C0u; // Continue's handler, also Photo Mode's (its hook)
    uint32_t g_pausePhotoRow = ~0u; // Photo Mode's index in the pause list, ~0 when it is not there

    // "PC Settings" after Options in the pause list's rows, and "Photo Mode" after it: the game fills its row buffer
    // from the master table at each opening (0x1AB340, also 0x1A9958) and counts the rows into +0x64 (0x19AAD8), which
    // sizes the box; the rows are put in (and the count raised) whenever the list is drawn without them. PC Settings has
    // the Options handler (a second row with it), Photo Mode Continue's (a row with it after Options), both hooked.
    void addPausePcRow(uint8_t *rdram)
    {
        if (!g_pauseRows || g_portTextBase == 0u || (readU32(rdram, kPauseListRows) & 0x1FFFFFFFu) != kPauseRowBuffer)
            return;
        const uint32_t label = g_portTextBase + kPortLabelPcSettings;
        const uint32_t photoLabel = g_portTextBase + kPortLabelPhotoMode;
        uint32_t rows[kPauseRowsMax + 1u][2];
        uint32_t count = 0, options = ~0u, pc = ~0u, photo = ~0u;
        for (; count < kPauseRowsMax; ++count)
        {
            rows[count][0] = readU32(rdram, kPauseRowBuffer + count * 8u);
            rows[count][1] = readU32(rdram, kPauseRowBuffer + count * 8u + 4u);
            if (rows[count][0] == 0xFFFFFFFFu)
                break;
            if (rows[count][1] == kOptionsRowHandler)
                (options == ~0u ? options : pc) = count; // the second is ours already
            else if (rows[count][1] == kPauseContinueHandler && options != ~0u)
                photo = count;
        }
        if (count >= kPauseRowsMax || options == ~0u)
            return; // no Options row, or no end mark: as it is
        const uint32_t before = count;
        const auto insert = [&](uint32_t at, uint32_t text, uint32_t handler) {
            for (uint32_t i = count + 1u; i-- > at;) // the rows from there and the end mark, one down
            {
                rows[i + 1u][0] = rows[i][0];
                rows[i + 1u][1] = rows[i][1];
            }
            rows[at][0] = text;
            rows[at][1] = handler;
            ++count;
        };
        if (pc == ~0u && count < kPauseRowsMax - 1u)
            insert(pc = options + 1u, label, kOptionsRowHandler);
        else if (pc != ~0u)
            rows[pc][0] = label; // a text reload moves the port strings' ids: the labels follow
        if (photo != ~0u)
            rows[photo][0] = photoLabel;
        else if (pc != ~0u && count < kPauseRowsMax - 1u && photomode::rowWanted(rdram))
            insert(photo = pc + 1u, photoLabel, kPauseContinueHandler);
        g_pausePcRow = pc;
        g_pausePhotoRow = photo;
        for (uint32_t i = 0; i <= count; ++i)
        {
            writeU32(rdram, kPauseRowBuffer + i * 8u, rows[i][0]);
            writeU32(rdram, kPauseRowBuffer + i * 8u + 4u, rows[i][1]);
        }
        if (count != before && readU32(rdram, kPauseListPlaced) == before)
            writeU32(rdram, kPauseListPlaced, count);
    }

    // The Options row's handler, for Options and PC Settings: which page the container shows
    void optionsRowBefore(uint8_t *rdram, R5900Context *)
    {
        g_pcPage = g_pauseRows && (readU32(rdram, kPauseListRows) & 0x1FFFFFFFu) == kPauseRowBuffer &&
                   readU32(rdram, kPauseListCursor) == g_pausePcRow &&
                   readU32(rdram, kPauseRowBuffer + g_pausePcRow * 8u) == g_portTextBase + kPortLabelPcSettings;
        writeU32(rdram, kOptionListRows, g_pcPage ? g_pcRowTable : kOptionGameRowTable);
        writeU32(rdram, kOptionListCursor, 0u);
        g_windowStart = 0u;
        if (g_pcPage)
            for (PcRow &row : g_pcRows)
                row.kept = row.current;
    }

    void optionsRowAfter(uint8_t *, R5900Context *) {}

    void stepPcRow(PcRow &row, bool forward)
    {
        const size_t count = row.choices.size();
        row.current = forward ? (row.current + 1u) % count : (row.current + count - 1u) % count;
        applyPcRow(row);
    }

    void acceptPcRows()
    {
        bool changed = false;
        for (PcRow &row : g_pcRows)
        {
            changed = changed || row.current != row.kept;
            row.kept = row.current;
        }
        if (changed)
            std::fprintf(stderr, "[mksm] PC settings %s %s\n", mksm_settings::save() ? "saved to" : "could not be saved to",
                         mksm_settings::path().string().c_str());
    }

    void revertPcRows()
    {
        for (PcRow &row : g_pcRows)
            if (row.current != row.kept)
            {
                row.current = row.kept;
                applyPcRow(row);
            }
    }

    // Square on the front end's PC page, as on the game's Audio and Gameplay pages: every row to its default
    bool defaultPcRows()
    {
        bool changed = false;
        for (PcRow &row : g_pcRows)
        {
            const std::string value = mksm_settings::defaultValue(row.key);
            for (size_t i = 0; i < row.choices.size(); ++i)
                if (row.choices[i].value == value && i != row.current)
                {
                    row.current = i;
                    applyPcRow(row);
                    changed = true;
                    break;
                }
        }
        return changed;
    }

    void optionEventBefore(uint8_t *rdram, R5900Context *ctx)
    {
        const uint32_t event = getRegU32(ctx, 5);
        if (event == kOptionEventLeft || event == kOptionEventRight)
        {
            if (PcRow *row = selectedPcRow(rdram))
                stepPcRow(*row, event == kOptionEventRight);
        }
        else if (event == kOptionEventAccept)
            acceptPcRows();
        else if (event == kOptionEventBack)
            revertPcRows();
        // Up and Down (0, 1) move the cursor over the rows of the table it is given, the PC page's: not shifted
        g_eventShifted = event > kOptionEventDown;
        if (g_eventShifted)
            enterGameOptionCallback(rdram);
    }

    void optionEventAfter(uint8_t *rdram, R5900Context *)
    {
        if (g_eventShifted)
            leaveGameOptionCallback(rdram);
        g_eventShifted = false;
    }

    // Calls a game function from host code at a point where the game's state is that of a call (after a wrapped
    // function returned): arguments in a0-a3 and t0, the return address a word no code is at; the registers are restored
    // afterwards. For short leaf-like work (drawing a string), which does not reach a scheduler checkpoint.
    void callGameFunction(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t address,
                          std::initializer_list<uint32_t> arguments)
    {
        const PS2Runtime::RecompiledFunction function = runtime->lookupFunction(address);
        if (!function)
            return;
        const R5900Context saved = *ctx;
        static const int kArgumentRegisters[] = {4, 5, 6, 7, 8, 9, 10};
        size_t i = 0;
        for (uint32_t argument : arguments)
            if (i < std::size(kArgumentRegisters))
                ctx->r[kArgumentRegisters[i++]] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(argument)));
        constexpr uint32_t kReturnMark = 0x00000008u; // inside the kernel's first words: no game code returns there
        ctx->r[31] = _mm_set_epi64x(0, kReturnMark);
        ctx->pc = address;
        function(rdram, ctx, runtime);
        if (ctx->pc != kReturnMark)
            std::fprintf(stderr, "[mksm] a call to 0x%08X from host code stopped at 0x%08X\n", address, ctx->pc);
        *ctx = saved;
    }

    uint32_t callGameFunctionF(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t address,
                               std::initializer_list<uint32_t> arguments, float f12 = 0.0f, float f13 = 0.0f)
    {
        const PS2Runtime::RecompiledFunction function = runtime ? runtime->lookupFunction(address) : nullptr;
        if (!function)
            return 0u;
        const R5900Context saved = *ctx;
        static const int kArgumentRegisters[] = {4, 5, 6, 7, 8, 9, 10};
        size_t i = 0;
        for (uint32_t argument : arguments)
            if (i < std::size(kArgumentRegisters))
                ctx->r[kArgumentRegisters[i++]] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(argument)));
        ctx->f[12] = f12;
        ctx->f[13] = f13;
        constexpr uint32_t kReturnMark = 0x00000008u;
        ctx->r[31] = _mm_set_epi64x(0, kReturnMark);
        ctx->pc = address;
        function(rdram, ctx, runtime);
        // the generated code can return to the dispatcher before the function is done (at a call it does not make
        // directly, or at a loop's branch back: the save file's checksum, a pass per byte): resume it where it stopped,
        // as the runtime's own loop does
        for (int resumes = 0; ctx->pc != kReturnMark && resumes < (1 << 24); ++resumes)
        {
            const PS2Runtime::RecompiledFunction next = runtime->lookupFunction(ctx->pc);
            if (!next)
                break;
            next(rdram, ctx, runtime);
        }
        if (ctx->pc != kReturnMark)
            std::fprintf(stderr, "[mksm] a call to 0x%08X from host code stopped at 0x%08X\n", address, ctx->pc);
        const uint32_t result = getRegU32(ctx, 2);
        *ctx = saved;
        return result;
    }

    void optionDrawBefore(uint8_t *rdram, R5900Context *) { enterGameOptionCallback(rdram); }

    void markMenuOpen(const char *by);

    void listDrawBefore(uint8_t *rdram, R5900Context *ctx)
    {
        markMenuOpen("list");
        g_inPlayListDraw = true;
        const uint32_t descriptor = getRegU32(ctx, 5) & 0x1FFFFFFFu;
        g_listDrawSettings = descriptor == kOptionListDescriptor;
        if (descriptor == kPauseListDescriptor)
        {
            addPausePcRow(rdram);
            return;
        }
        const uint32_t rows = static_cast<uint32_t>(g_pcRows.size());
        if (descriptor != kOptionListDescriptor || g_pcRowTable == 0u || g_windowTable == 0u ||
            readU32(rdram, kOptionListRows) != g_pcRowTable || rows == 0u)
            return;
        // drawn from inside the game's draw callback, while the cursor it sees is moved past its six rows
        const uint32_t raw = readU32(rdram, kOptionListCursor);
        const uint32_t shift = g_cursorShifted ? kOptionGameRows : 0u;
        const uint32_t cursor = std::min(raw >= shift ? raw - shift : 0u, rows - 1u);
        g_windowSavedCursor = raw;
        if (rows <= kOptionVisibleRows)
        {
            writeU32(rdram, kOptionListCursor, cursor); // all the rows fit: only the cursor taken back
            g_cursorUnshifted = true;
            return;
        }
        if (cursor < g_windowStart)
            g_windowStart = cursor;
        else if (cursor >= g_windowStart + kOptionVisibleRows)
            g_windowStart = cursor + 1u - kOptionVisibleRows;
        g_windowStart = std::min(g_windowStart, rows - kOptionVisibleRows);
        std::memcpy(rdram + g_windowTable, rdram + g_pcRowTable + g_windowStart * 8u, kOptionVisibleRows * 8u);
        writeU32(rdram, g_windowTable + kOptionVisibleRows * 8u, 0xFFFFFFFFu);
        writeU32(rdram, g_windowTable + kOptionVisibleRows * 8u + 4u, 0u);
        writeU32(rdram, kOptionListRows, g_windowTable);
        writeU32(rdram, kOptionListCursor, cursor - g_windowStart);
        g_windowSavedVisible = readU32(rdram, kOptionListVisible);
        writeU32(rdram, kOptionListVisible, kOptionVisibleRows); // the window's rows, from its first
        g_windowDrawn = true;
    }

    void listDrawAfter(uint8_t *rdram, R5900Context *)
    {
        g_inPlayListDraw = false;
        if (g_windowDrawn)
        {
            writeU32(rdram, kOptionListRows, g_pcRowTable);
            writeU32(rdram, kOptionListCursor, g_windowSavedCursor);
            writeU32(rdram, kOptionListVisible, g_windowSavedVisible);
            g_windowDrawn = false;
        }
        if (g_cursorUnshifted)
        {
            writeU32(rdram, kOptionListCursor, g_windowSavedCursor);
            g_cursorUnshifted = false;
        }
    }

    void optionDrawAfter(uint8_t *rdram, R5900Context *ctx)
    {
        leaveGameOptionCallback(rdram);
        const PcRow *row = selectedPcRow(rdram);
        if (!row || g_pcValueText == 0u)
            return;
        std::string text = pcValueText(rdram, *row);
        text.resize(std::min<size_t>(text.size(), 63u));
        std::memcpy(rdram + g_pcValueText, text.c_str(), text.size() + 1u);
        callGameFunction(rdram, ctx, g_displayRuntime, kDrawCenteredText, {0x140u, 0x12Cu, 0x7Fu, 1u, g_pcValueText});
    }

    void optionDescriptionBefore(uint8_t *rdram, R5900Context *)
    {
        const PcRow *row = selectedPcRow(rdram);
        enterGameOptionCallback(rdram); // the description below is read with the cursor the game sees
        const uint32_t table = readU32(rdram, kTextTablePointer) & 0x1FFFFFFFu;
        if (!row || table == 0u || g_portTextBase == 0u)
            return;
        const uint32_t cursor = readU32(rdram, kOptionListCursor);
        const uint32_t id = kOptionDescriptionText + cursor;
        if (id >= readU32(rdram, kTextCount))
            return;
        g_descriptionSwap = table + id * 4u;
        g_descriptionOriginal = readU32(rdram, g_descriptionSwap);
        writeU32(rdram, g_descriptionSwap, readU32(rdram, table + (g_portTextBase + row->label) * 4u));
    }

    void optionDescriptionAfter(uint8_t *rdram, R5900Context *)
    {
        if (g_descriptionSwap != 0u)
        {
            writeU32(rdram, g_descriptionSwap, g_descriptionOriginal);
            g_descriptionSwap = 0u;
        }
        leaveGameOptionCallback(rdram);
    }

    void installPcOptionRows(PS2Runtime &runtime)
    {
        if (const char *setting = std::getenv("MKSM_PC_OPTIONS"); setting && std::strcmp(setting, "0") == 0)
            return;
        uint8_t *rdram = runtime.memory().getRDRAM();
        if (readU32(rdram, kOptionListRows) != kOptionGameRowTable || readU32(rdram, kOptionGameRowTable) != 0x593u ||
            readU32(rdram, kOptionGameRowTable + kOptionGameRows * 8u) != 0xFFFFFFFFu)
        {
            std::fprintf(stderr, "[mksm] the Game Options list is not as expected; no PC rows\n");
            return;
        }
        buildPcRows();
        const uint32_t rows = static_cast<uint32_t>(g_pcRows.size());
        g_pcRowTable = runtime.guestMalloc(rows * 8u + 8u, 16u);
        g_pcValueText = runtime.guestMalloc(64u, 16u);
        g_windowTable = runtime.guestMalloc(kOptionVisibleRows * 8u + 8u, 16u);
        if (g_pcRowTable == 0u || g_pcValueText == 0u || g_windowTable == 0u)
        {
            std::fprintf(stderr, "[mksm] no guest memory for the PC Settings of the pause menu\n");
            return;
        }
        for (uint32_t i = 0; i < rows; ++i)
        {
            writeU32(rdram, g_pcRowTable + i * 8u, 0x593u); // until the port strings have ids
            writeU32(rdram, g_pcRowTable + i * 8u + 4u, 0u);
        }
        writeU32(rdram, g_pcRowTable + rows * 8u, 0xFFFFFFFFu);
        writeU32(rdram, g_pcRowTable + rows * 8u + 4u, 0u);
        if (!installGuestHook(runtime, g_optionEventHook, optionEventBefore, optionEventAfter) ||
            !installGuestHook(runtime, g_optionDrawHook, optionDrawBefore, optionDrawAfter) ||
            !installGuestHook(runtime, g_optionDescriptionHook, optionDescriptionBefore, optionDescriptionAfter) ||
            !installGuestHook(runtime, g_listDrawHook, listDrawBefore, listDrawAfter) ||
            !installGuestHook(runtime, g_optionsRowHook, optionsRowBefore, optionsRowAfter))
            return;
        g_pauseRows = true;
        std::fprintf(stderr, "[mksm] pause menu: PC Settings after Options, %zu rows\n", g_pcRows.size());
    }

    // MKSM_TRACE_LABELS=1: the front end's Flash clips draw every shape through 0x22F510 (one bitmap, n triangles,
    // straight into the GIF packet; see docs/research/2026-12-10-frontend-labels.md). Logs each bitmap the first time
    // it is drawn, and again the first time it is drawn fully opaque: the clip id, the bitmap id, the bitmap's CRC
    // (the game's texture-cache key, from the clip's CRC section), the box in frame pixels and the colour.
    constexpr uint32_t kShapeDraw = 0x0022F510u;
    constexpr uint32_t kShapeMatrix = 0x004F45D0u;     // 6 floats: element matrix x stage fit
    constexpr uint32_t kShapeColourMul = 0x004F45E8u;  // {mulR, addR, mulG, addG, mulB, addB, mulA, addA}
    float g_labelScale = 1.17f, g_labelTitleScale = 1.8f, g_labelNudgeY = -6.5f, g_labelTitleNudgeY = -12.0f; // MKSM_LABEL_TUNE
    GuestHook g_shapeDrawHook{kShapeDraw, 0x0022FF50u, 0x27BDFF00u, "the clip shape drawing", nullptr, 0u};

    // The 2D in a 4:3 box: the clip player's draw (0x373DD0 .. 0x374190) sets the scissor to the clip's box with
    // 0x230510 (x0, y0, x1, y1, frame pixels) and draws the clip's shapes. In the box mode the scissor's x is squeezed
    // into the box with them, so pieces the game places outside the 4:3 frame (backdrop tiles beyond the edge, a logo
    // flying out) stay hidden as on the console instead of showing in the side bars. An untextured shape that covers
    // the side bars (wideElementAnchor) is drawn under the clip's own scissor, set again around it.
    constexpr uint32_t kSetScissor = 0x00230510u;
    constexpr uint32_t kClipRender = 0x00373DD0u, kClipRenderEnd = 0x00374190u;
    GuestHook g_scissorHook{kSetScissor, 0x00230718u, 0x27BDFFA0u, "the scissor setting", nullptr, 0u};
    struct ClipScissor
    {
        bool squeezed = false;
        uint32_t args[4]{};     // as the game set it
        uint32_t squeezedX[2]{}; // x0, x1 in the box
    } g_clipScissor;
    bool g_inScissorCall = false, g_scissorWidened = false;

    // The front end's backdrops cover the picture (step 7 of docs/research/2026-12-13-openshao-aspect-map.md, OpenShao's
    // "cover"): 0x1299E0 draws the background layers of the front end (the clips "main bg", "option bg", "kontent bg",
    // "castle", loaded by 0x1287D0) with its first ten clip draws, fixed players of the array at 0x5BE6C8 (0x348 bytes
    // each; isBackdropPlayer), then the screen's own clips (the logo, the rows: players on the heap), which stay in the
    // box. In the box mode the backdrop's shapes keep the frame's x (the whole picture's width) and
    // their y is stretched by 1/k about the middle (240): the picture keeps its proportions, cropped top and bottom,
    // drawn under the clip's own (wide) scissor; so are the screen changes' pictures (isTransitionBitmap).
    // MKSM_WIDE_COVER=0 keeps them in the box.
    // The rows of a front-end screen are gathered into the side bar as it closes and spread from it as it opens (a
    // screen change): the game's label pictures pile up there, translucent. Drawn as text the pile is a jumble of
    // words, so a label text fades as another label at the same left edge comes over it, by the distance of their
    // capitals in the last frame (whole from 1.1 capital heights apart, the rows' own spacing being 1.15, gone at
    // 0.85), unless it is the more opaque of the two: the highlighted row, or of equals the row highlighted last
    // (g_labelLeads, the latest first: back on a screen, its row), else the first drawn. One frame is the front end's
    // render (0x1299E0).
    struct LabelMark
    {
        std::string text;
        float left, centre, height;
        unsigned alpha;
        float right; // the text's right edge (for the mouse's rows)
    };
    std::vector<LabelMark> g_labelMarks, g_labelMarksLast;
    std::vector<std::string> g_labelLeads; // the texts of the labels more opaque than the others of their frame, latest first
    std::chrono::steady_clock::time_point g_labelFrameAt{};
    void labelFrame()
    {
        const LabelMark *lead = nullptr;
        bool unique = false;
        for (const LabelMark &m : g_labelMarks)
            if (!lead || m.alpha > lead->alpha)
                lead = &m, unique = true;
            else if (m.alpha == lead->alpha)
                unique = false;
        if (lead && unique && (g_labelLeads.empty() || g_labelLeads.front() != lead->text))
        {
            g_labelLeads.erase(std::remove(g_labelLeads.begin(), g_labelLeads.end(), lead->text), g_labelLeads.end());
            g_labelLeads.insert(g_labelLeads.begin(), lead->text);
            if (g_labelLeads.size() > 8u)
                g_labelLeads.pop_back();
        }
        g_labelMarksLast.swap(g_labelMarks);
        g_labelMarks.clear();
        g_labelFrameAt = std::chrono::steady_clock::now();
    }
    float labelVisibility(const LabelMark &label)
    {
        const auto rank = [](const std::string &t) {
            return static_cast<size_t>(std::find(g_labelLeads.begin(), g_labelLeads.end(), t) - g_labelLeads.begin());
        };
        // o over m: more opaque, or of equals the row highlighted more lately, else the first drawn
        const auto over = [&](const LabelMark &o, const LabelMark &m, bool earlier) {
            const size_t ro = rank(o.text), rm = rank(m.text);
            return o.alpha != m.alpha ? o.alpha > m.alpha : ro != rm ? ro < rm : earlier;
        };
        const auto fade = [](const LabelMark &o, const LabelMark &m) {
            if (std::fabs(o.left - m.left) >= 2.0f)
                return 1.0f;
            const float h = std::min(o.height, m.height);
            return std::clamp((std::fabs(o.centre - m.centre) - 0.85f * h) / (0.25f * h), 0.0f, 1.0f);
        };
        float visible = 1.0f;
        // the labels drawn before it in this frame, where they are now (a new screen's first frame, the fast rows)
        for (const LabelMark &o : g_labelMarks)
            if (o.text != label.text && over(o, label, true))
                visible = std::min(visible, fade(o, label));
        // all the labels of the last frame (the rows the game draws after it)
        if (std::chrono::steady_clock::now() - g_labelFrameAt > std::chrono::milliseconds(100))
            return visible;
        size_t self = g_labelMarksLast.size();
        for (size_t i = 0; i < g_labelMarksLast.size() && self == g_labelMarksLast.size(); ++i)
            if (g_labelMarksLast[i].text == label.text) // the rows slide sideways too: by its text (one per screen)
                self = i;
        if (self == g_labelMarksLast.size())
            return visible;
        const LabelMark &m = g_labelMarksLast[self];
        for (size_t i = 0; i < g_labelMarksLast.size(); ++i)
            if (i != self && over(g_labelMarksLast[i], m, i < self))
                visible = std::min(visible, fade(g_labelMarksLast[i], m));
        return visible;
    }

    GuestHook g_backdropHook{0x001299E0u, 0x0012A338u, 0x3C020053u, "the front end's backdrop layers", nullptr, 0u};
    bool g_inBackdrop = false;
    const bool g_wideCover = [] { const char *t = std::getenv("MKSM_WIDE_COVER"); return !(t && std::atoi(t) == 0); }();
    bool isBackdropPlayer(uint32_t player)
    {
        static constexpr uint32_t kPlayers[] = {0x005BE6C8u, 0x005BEA10u, 0x005BED58u, 0x005BF0A0u, 0x005BF3E8u,
                                                0x005BF730u, 0x005C0108u, 0x005C0450u, 0x005C21D8u, 0x005C2868u};
        for (uint32_t p : kPlayers)
            if (player == p)
                return true;
        return false;
    }
    // the scenery of the screen changes (the blurred pictures of the move from one screen to the next), drawn by the
    // screen's own clips: by bitmap CRC, OpenShao's keys (docs/research/2026-12-14-openshao-presentation.md), the same
    // on the PS2 (seen: 0x6280E35F, 0xC46465E6, 0xAB8EFAE9, 0xFEE6AC1F, 0xB3940E03, 0x137124EA, 0x2BD63191)
    bool isTransitionBitmap(uint32_t crc)
    {
        static constexpr uint32_t kCrcs[] = {0x6280E35Fu, 0xC46465E6u, 0x9587CD64u, 0x14BA29FAu, // scenery
                                             0xAB8EFAE9u, 0xFEE6AC1Fu, 0x5E21FDB6u,              // the menu to Options
                                             0xB3940E03u, 0x137124EAu, 0x2BD63191u,              // the menu to Kontent
                                             0x25055CA7u, 0xA3DF797Du};                          // Kontent's categories
        for (uint32_t c : kCrcs)
            if (crc == c)
                return true;
        return false;
    }
    // The mouse in the front end's menus (menu_mouse.h; docs/research/2026-12-16-mouse-menus.md): the label rows of
    // the last frame are the rows, the most opaque one the highlighted row. The pointer presses pad buttons for the
    // game; on screens without label rows its right click (Triangle, Back) and wheel (Up, Down) still work.
    // MKSM_TRACE_MOUSE=1 logs each event with the pointer in the canvas and the rows ([mksm-mouse]).
    bool menuOpen();
    const bool g_traceMouse = [] { const char *t = std::getenv("MKSM_TRACE_MOUSE"); return t && std::atoi(t) != 0; }();
    // The front end's lists drawn in the font: the rows of Load Game (its render 0x12EC00 queues each slot's first column
    // at x 105, y 155 + 26 row; the text from 3 to 17 lines below y) with the highlighted row at 0x5CA3BC, and the
    // options of the No/Yes dialog (its render 0x375D58(dialog) queues them from 0x3764DC, centred on 320, from y 205)
    // with the choice at *(dialog + 0x0C) + 0x0C (the render's argument is that option list). Recorded by the font queue's hook (fontQueueBefore), a frame at a time.
    GuestHook g_loadGameDrawHook{0x0012EC00u, 0x0012F728u, 0x27BDFE80u, "Load Game's render", nullptr, 0u};
    GuestHook g_dialogDrawHook{0x00375D58u, 0x00376AE0u, 0x27BDFF50u, "the No/Yes dialog's render", nullptr, 0u};
    constexpr uint32_t kDialogOptionCall = 0x003764DCu; // the return address of the dialog's option strings
    bool g_inLoadGameDraw = false;
    uint32_t g_dialogDrawing = 0u; // the dialog being drawn
    struct FontLines
    {
        std::vector<float> loadGame, dialog; // the lines' y
        uint32_t dialogObject = 0u;
    };
    FontLines g_fontLines, g_fontLinesLast;

    // The lists of play: the menu list drawing 0x1981A8 (the pause menu, Game Options and its PC page, any descriptor)
    // queues each row from 0x198590, centred on 320, 26 lines apart; the statue's Save Game draws each slot with
    // 0x1A4730, its first column at x 145, 30 lines apart. Their highlighted row is drawn in a colour of its own (the
    // font command's +0x30: the pause menu's yellow, the statue's white among grey), so it is the odd colour out.
    // Recorded a frame at a time between the menu updates of play (playMenuBefore).
    GuestHook g_saveSlotDrawHook{0x001A4730u, 0x001A4A58u, 0x27BDFF00u, "the statue's save slot drawing", nullptr, 0u};
    constexpr uint32_t kListRowCall = 0x00198590u; // the return address of the list drawing's row strings
    bool g_inSaveSlotDraw = false;
    struct PlayLine
    {
        float x, y;
        uint32_t colour;
        float right; // the left-aligned rows' right edge; 0: a list centred on 320
        bool setting = false; // a row of Game Options or its PC page
    };
    std::vector<PlayLine> g_playLines, g_playLinesLast;

    // The Yes/No questions of play (Overwrite Save, Load Game, Exit Game?, Upgrade) run one modal loop, 0x1A2D40
    // (docs/research/2026-12-13-ingame-messages-and-prompts.md, C2). While it runs the strings queued are kept, and the
    // options are found among them (menu_mouse::optionPair): Yes and No side by side, stepped with Left and Right.
    GuestHook g_questionLoopHook{0x001A2D40u, 0x001A2EF0u, 0x27BDFF70u, "the Yes/No question loop of play", nullptr, 0u};
    // The Start menu (its loop 0x19F2B0): the tabs at the top, Main and Moves at y 46 (L1 and R1 switch them, the
    // chosen one yellow), and the Moves tab's lists, drawn by 0x1A0240 (the rows by 0x1A0518, at x 102 and 23 lines
    // apart, the highlighted one lighter; Cross opens a list, Triangle goes back)
    GuestHook g_startMenuHook{0x0019F2B0u, 0x0019F650u, 0x27BDFF40u, "the Start menu's loop", nullptr, 0u};
    GuestHook g_movesListHook{0x001A0240u, 0x001A0518u, 0x27BDFF50u, "the Start menu's list of moves", nullptr, 0u};
    bool g_inQuestionLoop = false, g_inStartMenu = false, g_inMovesList = false;
    std::vector<menu_mouse::Text> g_questionTexts, g_questionTextsLast, g_playTabs, g_playTabsLast;

    void questionLoopBefore(uint8_t *, R5900Context *) { g_inQuestionLoop = true; }
    void questionLoopAfter(uint8_t *, R5900Context *)
    {
        g_inQuestionLoop = false;
        g_questionTexts.clear();
        g_questionTextsLast.clear();
    }
    std::atomic<int> g_startMenuOwner{-1}; // the player who opened the Start menu (0x19EC40 keeps it at 0x5D20E0 + 0x6B8)
    void startMenuBefore(uint8_t *rdram, R5900Context *)
    {
        g_inStartMenu = true;
        const uint32_t player = readU32(rdram, 0x005D20E0u + 0x6B8u);
        g_startMenuOwner = player < 2u ? static_cast<int>(player) : -1;
    }
    void startMenuAfter(uint8_t *, R5900Context *)
    {
        g_inStartMenu = false;
        g_playTabs.clear();
        g_playTabsLast.clear();
    }
    void movesListBefore(uint8_t *, R5900Context *) { g_inMovesList = true; }
    void movesListAfter(uint8_t *, R5900Context *) { g_inMovesList = false; }

    void saveSlotDrawBefore(uint8_t *, R5900Context *) { g_inSaveSlotDraw = true; }
    void saveSlotDrawAfter(uint8_t *, R5900Context *) { g_inSaveSlotDraw = false; }

    bool stackHolds(const uint8_t *rdram, const R5900Context *ctx, uint32_t word)
    {
        const uint32_t sp = getRegU32(ctx, 29);
        for (uint32_t at = sp; at < sp + 0x800u && at + 4u <= PS2_RAM_SIZE; at += 4u) // four callers deep and more
            if (readU32(rdram, at) == word)
                return true;
        return false;
    }

    void notePlayLine(const uint8_t *rdram, const R5900Context *ctx, uint32_t cmd, float x, float y)
    {
        const uint32_t colour = readU32(rdram, cmd + 0x30u);
        if (g_inQuestionLoop || g_inStartMenu)
        {
            const uint32_t str = readU32(rdram, cmd + 0x34u);
            uint32_t length = 0u;
            while (length < 4u && str >= 0x00100000u && str + length < PS2_RAM_SIZE && rdram[str + length] != 0u)
                ++length;
            const bool shadow = (colour & 0x00FFFFFFu) == 0u;
            if (g_inQuestionLoop && length > 0u && !shadow && g_questionTexts.size() < 32u)
                g_questionTexts.push_back(menu_mouse::Text{x, y, colour});
            // a tab's name (not the L1 and R1 icons, one character each; the HUD's name and Exp are at y 38 and 54)
            if (g_inStartMenu && length > 1u && !shadow && y > 43.0f && y < 49.0f && x < 380.0f && g_playTabs.size() < 8u)
            {
                bool seen = false;
                for (const menu_mouse::Text &t : g_playTabs)
                    seen = seen || std::fabs(t.x - x) < 4.0f;
                if (!seen)
                    g_playTabs.push_back(menu_mouse::Text{x, y, colour});
            }
        }
        const bool list = g_inPlayListDraw && stackHolds(rdram, ctx, kListRowCall);
        const bool slot = g_inSaveSlotDraw && x < 160.0f && y > 70.0f && y < 390.0f;
        const bool moves = g_inMovesList && x > 90.0f && x < 115.0f && y > 95.0f && y < 330.0f;
        if (!(list || slot || moves) || g_playLines.size() >= 24u)
            return;
        for (PlayLine &l : g_playLines)
            if (std::fabs(l.y - y) < 4.0f)
            {
                // the moves' highlighted row is drawn again over its grey self, lighter
                if (moves && std::fabs(l.x - x) < 1.0f && (colour & 0x00FFFFFFu) != 0u)
                    l.colour = colour;
                return; // a shadow, or a second column
            }
        g_playLines.push_back(PlayLine{x, y, colour, list ? 0.0f : moves ? 315.0f : 600.0f, // the moves' panel ends at 315
                                       list && g_listDrawSettings});
    }

    void loadGameDrawBefore(uint8_t *, R5900Context *) { g_inLoadGameDraw = true; }
    void loadGameDrawAfter(uint8_t *, R5900Context *) { g_inLoadGameDraw = false; }
    void dialogDrawBefore(uint8_t *, R5900Context *ctx)
    {
        g_dialogDrawing = getRegU32(ctx, 4);
        if (g_coopDialog.load() && (g_dialogDrawing & 0x1FFFFFFFu) == kConfirmDialog)
            coopDialogFooter(true);
    }
    void dialogDrawAfter(uint8_t *, R5900Context *)
    {
        if (g_coopDialog.load() && (g_dialogDrawing & 0x1FFFFFFFu) == kConfirmDialog)
            coopDialogFooter(false);
        g_dialogDrawing = 0u;
    }

    // a string queued (x, y): one of Load Game's rows, or a dialog's option (its call to the font is on the stack)
    void noteFontLine(const uint8_t *rdram, const R5900Context *ctx, float x, float y)
    {
        if (g_dialogDrawing != 0u)
        {
            const uint32_t sp = getRegU32(ctx, 29);
            for (uint32_t at = sp; at < sp + 0x200u && at + 4u <= PS2_RAM_SIZE; at += 4u)
                if (readU32(rdram, at) == kDialogOptionCall)
                {
                    if (g_fontLines.dialog.size() < 8u)
                        g_fontLines.dialog.push_back(y);
                    g_fontLines.dialogObject = g_dialogDrawing;
                    return;
                }
            return;
        }
        if (g_inLoadGameDraw && x < 130.0f && y >= 140.0f && y < 400.0f && g_fontLines.loadGame.size() < 16u)
            g_fontLines.loadGame.push_back(y);
    }

    // one driver for the front end and play: the front end's backdrop is drawn in play too, and an event is used once
    menu_mouse::Driver g_menuMouse;
    menu_mouse::Stability g_feMouseStable, g_playMouseStable;
    int64_t g_feSettingsPageAt = -1000000; // the clock when the Options update last ran on a settings page
    int64_t g_playMouseAt = -1000000; // when a menu or a box of play last stepped the mouse (the front end then stands aside)

    float menuMouseScale(const uint8_t *rdram)
    {
        float k = 1.0f;
        std::memcpy(&k, rdram + kAspectScaleAddress, sizeof(k));
        return g_wide2d && k > 0.05f && k < 0.999f ? k : 1.0f; // the 2D pieces squeezed into the 4:3 box, or not
    }

    void menuMouseStep(menu_mouse::Driver &driver, const Ps2HostPointer &p, menu_mouse::Frame &f, const char *where,
                       const std::vector<std::string> *texts)
    {
        f.now = PSPadBackend::clockMs();
        f.lastInputMs = PSPadBackend::lastHostInputMs();
        f.pulsesIdle = PSPadBackend::pulsesIdle();
        static uint32_t tracedMove = 0, tracedClicks = 0;
        const int before = driver.target();
        const std::vector<uint16_t> out = driver.step(p, f);
        for (uint16_t buttons : out)
            PSPadBackend::pulse(buttons);
        if (!g_traceMouse || !p.active)
            return;
        const uint32_t clicks = p.clickSeq[0] + p.clickSeq[1] * 65536u;
        if (out.empty() && before == driver.target() && tracedMove == p.moveSeq && tracedClicks == clicks)
            return;
        tracedMove = p.moveSeq;
        tracedClicks = clicks;
        const int hovered = menu_mouse::hitRow(f.rows, f.x, f.y);
        std::string pressed;
        for (uint16_t buttons : out)
            pressed += buttons == menu_mouse::kUp ? " up" : buttons == menu_mouse::kDown ? " down"
                     : buttons == menu_mouse::kLeft ? " left" : buttons == menu_mouse::kRight ? " right"
                     : buttons == menu_mouse::kL1 ? " L1" : buttons == menu_mouse::kR1 ? " R1"
                     : buttons == menu_mouse::kCross ? " cross" : buttons == menu_mouse::kTriangle ? " triangle" : " ?";
        const auto name = [&](int row) {
            return texts && row >= 0 && row < static_cast<int>(texts->size()) ? (*texts)[static_cast<size_t>(row)]
                                                                                : std::string("-");
        };
        std::fprintf(stderr,
                     "[mksm-mouse] %lld %s: (%.3f, %.3f) -> (%.1f, %.1f)%s, %zu rows%s, over %d \"%s\", highlight %d \"%s\", "
                     "target %d, pressed%s\n",
                     static_cast<long long>(f.now % 100000), where, p.u, p.v, f.x, f.y, p.inside ? "" : " outside", f.rows.size(), f.stable ? "" : " moving",
                     hovered, name(hovered).c_str(), f.highlight, name(f.highlight).c_str(), driver.target(),
                     pressed.empty() ? " nothing" : pressed.c_str());
    }

    void menuMouseFrontEnd(uint8_t *rdram)
    {
        const Ps2HostPointer p = PSPadBackend::menuPointer();
        if (!p.enabled || PSPadBackend::clockMs() - g_playMouseAt < 250)
            return;
        std::vector<menu_mouse::Label> labels;
        labels.reserve(g_labelMarksLast.size());
        for (const LabelMark &m : g_labelMarksLast)
            labels.push_back(menu_mouse::Label{m.text, m.left, m.right, m.centre, m.height, m.alpha});
        menu_mouse::LabelRows rows = menu_mouse::labelRows(labels);
        const char *where = "front end";
        const auto lineCentres = [](const std::vector<float> &ys) {
            std::vector<float> centres;
            for (float y : ys)
                centres.push_back(y + 10.0f);
            return centres;
        };
        const auto named = [](size_t n, const char *what) {
            std::vector<std::string> names;
            for (size_t i = 0; i < n; ++i)
                names.push_back(std::string(what) + " " + std::to_string(i));
            return names;
        };
        if (!g_fontLinesLast.dialog.empty())
        {
            // the dialog's options: No, Yes, in the order queued (the choice's order). The render's argument is the
            // option list (the dialog's +0x0C): +0x04 the count, +0x0C the choice, +0x34 x, +0x38 y, +0x3C the spacing
            const uint32_t list = g_fontLinesLast.dialogObject;
            rows.rows = menu_mouse::lineRows(lineCentres(g_fontLinesLast.dialog), 240.0f, 400.0f, 13.0f);
            rows.text = named(rows.rows.size(), "option");
            rows.lead = list >= 0x00100000u && list < 0x02000000u - 0x10u ? static_cast<int>(readU32(rdram, list + 0x0Cu)) : -1;
            where = "dialog";
        }
        else if (!g_fontLinesLast.loadGame.empty())
        {
            rows.rows = menu_mouse::lineRows(lineCentres(g_fontLinesLast.loadGame), 95.0f, 580.0f, 13.0f);
            rows.text = named(rows.rows.size(), "slot");
            rows.lead = static_cast<int>(readU32(rdram, 0x005CA3BCu)); // Load Game's highlighted row (kLoadGameRow)
            where = "load game";
        }
        if (rows.lead >= static_cast<int>(rows.rows.size()))
            rows.lead = -1;
        menu_mouse::Frame f;
        f.open = menuOpen();
        if (where == std::string("front end") && PSPadBackend::clockMs() - g_feSettingsPageAt < 250)
            f.press = menu_mouse::kRight; // a settings page (Options' Audio, Gameplay, PC Settings): the next value
        f.stable = g_feMouseStable.step(rows.rows);
        f.rows = rows.rows;
        f.highlight = rows.lead;
        menu_mouse::canvasPoint(p.u, p.v, menuMouseScale(rdram), f.x, f.y);
        menuMouseStep(g_menuMouse, p, f, where, &rows.text);
    }

    // the Start menu's tabs: a click on one steps L1 or R1 until it is chosen (hovering switches nothing, a page change
    // is too big a step for a passing pointer, and no Cross follows: Main's Cross shows the map). Each tab reaches from
    // 41 pixels left of its name to 18 left of the next one's, the last to the R1 icon's end (146 right of its name).
    menu_mouse::Driver g_tabMouse;
    menu_mouse::Stability g_tabMouseStable;

    void menuMouseTabs(const uint8_t *rdram, const Ps2HostPointer &p)
    {
        std::vector<menu_mouse::Text> tabs = g_playTabsLast;
        std::sort(tabs.begin(), tabs.end(),
                  [](const menu_mouse::Text &a, const menu_mouse::Text &b) { return a.x < b.x; });
        menu_mouse::Frame f;
        f.open = tabs.size() >= 2u;
        f.across = true;
        f.prev = menu_mouse::kL1;
        f.next = menu_mouse::kR1;
        f.hover = f.wheel = f.back = f.accept = false;
        std::vector<std::string> names;
        std::vector<uint32_t> colours;
        for (size_t i = 0; f.open && i < tabs.size(); ++i)
        {
            const float left = i == 0u ? tabs[i].x - 41.0f : tabs[i].x - 18.0f;
            const float right = i + 1u < tabs.size() ? tabs[i + 1u].x - 18.0f : tabs[i].x + 146.0f;
            f.rows.push_back(menu_mouse::Row{left, 36.0f, right, 70.0f});
            colours.push_back(tabs[i].colour);
            names.push_back("tab " + std::to_string(i));
        }
        f.highlight = menu_mouse::oddColour(colours);
        f.stable = g_tabMouseStable.step(f.rows);
        menu_mouse::canvasPoint(p.u, p.v, menuMouseScale(rdram), f.x, f.y);
        menuMouseStep(g_tabMouse, p, f, "tabs", &names);
    }

    // in play: the menus' right click and wheel, and a click anywhere answers a box waiting for Cross
    void menuMousePlay(const uint8_t *rdram, bool clickAnywhere)
    {
        const Ps2HostPointer p = PSPadBackend::menuPointer();
        if (!p.enabled)
            return;
        g_playMouseAt = PSPadBackend::clockMs();
        menu_mouse::Frame f;
        f.open = true;
        f.clickAnywhere = clickAnywhere;
        std::vector<std::string> names;
        const std::pair<int, int> options =
            clickAnywhere ? std::pair<int, int>{-1, -1} : menu_mouse::optionPair(g_questionTextsLast);
        if (options.first >= 0)
        {
            const menu_mouse::Text &a = g_questionTextsLast[static_cast<size_t>(options.first)];
            const menu_mouse::Text &b = g_questionTextsLast[static_cast<size_t>(options.second)];
            f.rows = menu_mouse::optionRows(a, b);
            f.highlight = menu_mouse::oddColour({a.colour, b.colour});
            f.across = true;
            f.prev = menu_mouse::kLeft;
            f.next = menu_mouse::kRight;
            names = {"left option", "right option"};
        }
        else if (!clickAnywhere && !g_playLinesLast.empty())
        {
            // left-aligned (the statue's slots) or centred on 320 (the lists): as wide as the widest row can be
            std::vector<float> centres;
            std::vector<uint32_t> colours;
            float left = g_playLinesLast[0].x, right = left, edge = 0.0f;
            for (const PlayLine &l : g_playLinesLast)
            {
                centres.push_back(l.y + 10.0f);
                colours.push_back(l.colour);
                left = std::min(left, l.x);
                right = std::max(right, l.x);
                edge = std::max(edge, l.right);
                char name[32];
                std::snprintf(name, sizeof(name), "row %zu %08X", names.size(), l.colour);
                names.push_back(name);
            }
            const bool aligned = right - left < 1.0f && edge > 0.0f;
            const float spacing = centres.size() > 1u ? std::fabs(centres[1] - centres[0]) : 26.0f;
            f.rows = menu_mouse::lineRows(centres, left - 20.0f, aligned ? edge : 660.0f - left,
                                          std::max(10.0f, spacing * 0.5f));
            f.highlight = menu_mouse::oddColour(colours);
            if (g_playLinesLast[0].setting)
                f.press = menu_mouse::kRight; // as on the settings pages of the front end
        }
        f.stable = clickAnywhere || g_playMouseStable.step(f.rows);
        menu_mouse::canvasPoint(p.u, p.v, menuMouseScale(rdram), f.x, f.y);
        menuMouseStep(g_menuMouse, p, f, clickAnywhere ? "message" : "play menu", &names);
        if (!clickAnywhere)
            menuMouseTabs(rdram, p);
    }

    void backdropBefore(uint8_t *rdram, R5900Context *)
    {
        survivalRowVersus(rdram);
        g_inBackdrop = true;
        labelFrame();
        g_fontLinesLast = std::move(g_fontLines);
        g_fontLines = FontLines{};
        menuMouseFrontEnd(rdram);
    }
    void backdropAfter(uint8_t *rdram, R5900Context *)
    {
        g_inBackdrop = false;
        survivalRowBack(rdram);
    }

    void scissorBefore(uint8_t *rdram, R5900Context *ctx)
    {
        if (g_inScissorCall)
            return;
        g_clipScissor.squeezed = false;
        const uint32_t ra = getRegU32(ctx, 31);
        if (!g_wideCenter || ra < kClipRender || ra >= kClipRenderEnd)
            return;
        const std::pair<float, float> box = wideAnchor(rdram, 0.0f, 1.0f);
        if (box.first == 1.0f)
            return;
        for (int i = 0; i < 4; ++i)
            g_clipScissor.args[i] = getRegU32(ctx, 4 + i);
        const float x0 = static_cast<float>(static_cast<int32_t>(g_clipScissor.args[0]));
        const float x1 = static_cast<float>(static_cast<int32_t>(g_clipScissor.args[2]));
        const int32_t nx0 = static_cast<int32_t>(std::floor(x0 * box.first + box.second));
        const int32_t nx1 = static_cast<int32_t>(std::ceil(x1 * box.first + box.second));
        g_clipScissor.squeezedX[0] = static_cast<uint32_t>(nx0), g_clipScissor.squeezedX[1] = static_cast<uint32_t>(nx1);
        ctx->r[4] = _mm_set_epi64x(0, nx0);
        ctx->r[6] = _mm_set_epi64x(0, nx1);
        g_clipScissor.squeezed = true;
    }
    void scissorAfter(uint8_t *, R5900Context *) {}

    // the clip's own scissor (wide) or the squeezed one again, between two shapes of the clip
    void setClipScissor(uint8_t *rdram, R5900Context *ctx, bool wide)
    {
        const uint32_t *a = g_clipScissor.args;
        g_inScissorCall = true;
        if (wide)
            callGameFunctionF(rdram, ctx, g_displayRuntime, kSetScissor, {a[0], a[1], a[2], a[3]});
        else
            callGameFunctionF(rdram, ctx, g_displayRuntime, kSetScissor,
                              {g_clipScissor.squeezedX[0], a[1], g_clipScissor.squeezedX[1], a[3]});
        g_inScissorCall = false;
    }


    struct ClipShape
    {
        uint32_t clip = 0, bitmap = 0, crc = 0;
        bool valid = false;
        float left = 0, top = 0, right = 0, bottom = 0;
        unsigned alpha = 0; // 0..255 after the colour transform
        uint32_t rgba = 0;
    };

    ClipShape readClipShape(const uint8_t *rdram, const R5900Context *ctx)
    {
        ClipShape shape;
        const uint32_t player = getRegU32(ctx, 16);
        const uint32_t vertices = getRegU32(ctx, 4);
        const uint32_t uv = getRegU32(ctx, 7);
        const int32_t triangles = static_cast<int32_t>(getRegU32(ctx, 8));
        if (triangles <= 0 || triangles > 4096 || player < 0x100000u || player >= 0x2000000u || uv < 0x100004u ||
            uv >= 0x2000000u)
            return shape;
        shape.clip = readU32(rdram, player + 0x1Cu);
        shape.bitmap = readU32(rdram, uv - 4u);
        const uint32_t library = readU32(rdram, player + 0x2E8u);
        if (library >= 0x100000u && library < 0x2000000u)
        {
            const uint32_t count = readU32(rdram, library + 8u);
            const uint32_t entries = readU32(rdram, library + 0xCu);
            const uint32_t entry = shape.bitmap + 4u;
            if (entry >= 4u && entry < count && entries >= 0x100000u && entries < 0x2000000u)
                shape.crc = readU32(rdram, entries + entry * 16u + 0xCu);
        }
        float m[6];
        for (int i = 0; i < 6; ++i)
            m[i] = readF32(rdram, kShapeMatrix + i * 4u);
        float left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
        for (int32_t v = 0; v < triangles * 3; ++v)
        {
            const float x = static_cast<float>(static_cast<int32_t>(readU32(rdram, vertices + v * 8u)));
            const float y = static_cast<float>(static_cast<int32_t>(readU32(rdram, vertices + v * 8u + 4u)));
            const float X = (m[0] * x + m[1] * y + m[2]) / 20.0f, Y = (m[3] * x + m[4] * y + m[5]) / 20.0f;
            left = std::min(left, X), right = std::max(right, X), top = std::min(top, Y), bottom = std::max(bottom, Y);
        }
        if (!std::isfinite(left + top + right + bottom))
            return shape;
        shape.left = left, shape.top = top, shape.right = right, shape.bottom = bottom;
        shape.rgba = readU32(rdram, getRegU32(ctx, 5));
        const float a = static_cast<float>(shape.rgba >> 24) * readF32(rdram, kShapeColourMul + 24u) +
                        readF32(rdram, kShapeColourMul + 28u);
        shape.alpha = static_cast<unsigned>(std::clamp(a, 0.0f, 255.0f));
        shape.valid = true;
        return shape;
    }

    // The menu labels in the font: each label picture of the front end's clips is recognised by its bitmap's CRC (one
    // per language: the clips are localized), not drawn, and its word is queued in the game's font instead, at the
    // picture's box and with its fade, with a soft red halo and a shadow as the pictures have; titles are gold. The
    // words are the disc's own strings where it has the same word (the main menu's rows, the Audio rows, ...) and port
    // strings (label_*) for the others, so a text pack translates them all; with a disc set other than English and no
    // pack the pictures stay (they are translated already). The CRCs are the same as those of the game's Xbox release, which OpenShao (an Xbox recompilation
    // of the game) catalogued for all five languages; the English ones were checked here with MKSM_TRACE_LABELS.
    // MKSM_FONT_LABELS=0 keeps the pictures.
    struct MenuLabel
    {
        uint32_t crc;
        uint32_t text; // the word: a disc text id, or a port string
        bool game;     // text is a disc text id
        bool title;    // gold, larger
    };
    constexpr MenuLabel kMenuLabels[] = {
        {0xD760EEC1u, 1436u, true, false},
        {0x7402188Au, 1436u, true, false},
        {0x8066004Fu, 1436u, true, false},
        {0x68ECE04Eu, 1436u, true, false},
        {0x37F34776u, 1436u, true, false},
        {0x1C583DCEu, 1437u, true, false},
        {0x43219FDFu, 1437u, true, false},
        {0xFA996EADu, kPortLabelVersus, false, false},
        {0x391182DCu, kPortLabelVersus, false, false},
        {0x01F330A4u, kPortLabelVersus, false, false},
        {0x970C4DC2u, kPortLabelVersus, false, false},
        {0x7BDAED3Du, kPortLabelVersus, false, false},
        {0xAF16F1ABu, 1438u, true, false},
        {0x89C36E5Fu, 1438u, true, false},
        {0x4E014705u, 1438u, true, false},
        {0x94DAB74Cu, 1438u, true, false},
        {0x5EC71291u, 1438u, true, false},
        {0x6D70E55Eu, 1439u, true, false},
        {0x4238BA41u, 1439u, true, false},
        {0x3B242351u, 1439u, true, false},
        {0x4FA3AF02u, 1439u, true, false},
        {0xF063C950u, 1440u, true, false},
        {0xCED20CEDu, 1440u, true, false},
        {0x02BDA339u, 1440u, true, false},
        {0x875951BEu, 1440u, true, false},
        {0xCA9D96F6u, 1440u, true, false},
        {0x2CC0BFA5u, 1431u, true, false},
        {0xD2FE5024u, 1431u, true, false},
        {0xC9E8E609u, 1431u, true, false},
        {0xC8163E1Eu, 1431u, true, false},
        {0xEC4946DBu, 1431u, true, false},
        {0x6DB17E79u, kPortLabelController, false, false},
        {0x3F7E1B8Bu, kPortLabelController, false, false},
        {0xE2D47A9Cu, kPortLabelController, false, false},
        {0xD78B2BAFu, kPortLabelAudio, false, false},
        {0xB341BB40u, kPortLabelGameplay, false, false},
        {0x6ECB1645u, kPortLabelGameplay, false, false},
        {0xC70C96CEu, kPortLabelGameplay, false, false},
        {0x000FFAE9u, kPortLabelGameplay, false, false},
        {0xFB75A7ECu, kPortLabelGameplay, false, false},
        {0xC7AE190Cu, 1439u, true, true},
        {0x9A215138u, 1439u, true, true},
        {0x4B5C6182u, 1439u, true, true},
        {0x3229F592u, 1439u, true, true},
        {0x8D55F342u, kPortLabelMode, false, false},
        {0xF34F6A1Eu, kPortLabelMode, false, false},
        {0xACD8D248u, kPortLabelMode, false, false},
        {0xE205E22Fu, kPortLabelMode, false, false},
        {0x64E46E7Eu, kPortLabelAudio, false, true},
        {0x29B6A038u, 1429u, true, false},
        {0xAD3CB06Bu, 1429u, true, false},
        {0x5C05B98Fu, 1429u, true, false},
        {0x0CD2F8DAu, 1429u, true, false},
        {0x514024F7u, 1429u, true, false},
        {0x3973BDEDu, 1428u, true, false},
        {0x5DDC7818u, 1428u, true, false},
        {0x28AE1EC7u, 1428u, true, false},
        {0x2F665D59u, 1428u, true, false},
        {0xF7F057F3u, 1428u, true, false},
        {0xF7900E18u, 1427u, true, false},
        {0x6FF01755u, 1427u, true, false},
        {0x36925D79u, 1427u, true, false},
        {0xB3DB17D3u, 1427u, true, false},
        {0xC3BE01F7u, 1427u, true, false},
        {0xDA6ACBC4u, kPortLabelGameplay, false, true},
        {0xF0E02B7Eu, kPortLabelGameplay, false, true},
        {0x149F33AFu, kPortLabelGameplay, false, true},
        {0xEA3522ADu, kPortLabelGameplay, false, true},
        {0x25875423u, kPortLabelGameplay, false, true},
        {0x1768A9E3u, 1492u, true, false},
        {0x74A8115Fu, 1492u, true, false},
        {0x271C51DAu, 1492u, true, false},
        {0xA2A2CD19u, 1492u, true, false},
        {0x2FB14607u, 1492u, true, false},
        {0x30F2B293u, kPortLabelMatchTime, false, false},
        {0x849643CDu, kPortLabelMatchTime, false, false},
        {0x362E6F2Du, kPortLabelMatchTime, false, false},
        {0xFD603CBAu, kPortLabelMatchTime, false, false},
        {0xAAB38482u, kPortLabelMatchTime, false, false},
        {0xA8F464B5u, kPortLabelRounds, false, false},
        {0x3E05E04Eu, kPortLabelRounds, false, false},
        {0x3E07543Eu, kPortLabelRounds, false, false},
        {0xBD345FC0u, kPortLabelRounds, false, false},
        {0xF6A84A88u, kPortLabelRounds, false, false},
        {0x71A6F7C9u, 1512u, true, false},
        {0xC8429457u, 1512u, true, false},
        {0x20738434u, 1512u, true, false},
        {0x67CA72CFu, 1512u, true, false},
        {0xE9D0E703u, 1512u, true, false},
        {0x521BAF35u, 1510u, true, false},
        {0xA1909599u, 1510u, true, false},
        {0x860C2580u, 1510u, true, false},
        {0x87FEDFB2u, 1510u, true, false},
        {0x86B4BBACu, 1509u, true, false},
        {0x90F0948Fu, 1509u, true, false},
        {0x26E44BCAu, 1509u, true, false},
        {0x87CBF81Du, 1509u, true, false},
        {0x7E6E7624u, 1509u, true, false},
        {0x534AAC71u, kPortLabelConceptArt, false, false},
        {0x3C5EFE0Eu, kPortLabelConceptArt, false, false},
        {0x04B878F5u, kPortLabelConceptArt, false, false},
        {0x80B1D0C8u, kPortLabelConceptArt, false, false},
        {0xA7BF0582u, kPortLabelConceptArt, false, false},
        {0xC093E14Au, 1507u, true, false},
        {0x21547B3Du, 1507u, true, false},
        {0xDD1CC55Bu, 1507u, true, false},
        {0x4678F5BFu, 1507u, true, false},
        {0xA7BE574Au, 1440u, true, true},
        {0xCB309BAFu, 1440u, true, true},
        {0x61294267u, 1440u, true, true},
        {0x589B23B0u, 1440u, true, true},
        {0x841D66DDu, 1440u, true, true},
        {0x36C56E9Du, kPortLabelCharacterSelect, false, true},
        {0xB93C5700u, kPortLabelCharacterSelect, false, true},
        {0x01B10FB6u, kPortLabelCharacterSelect, false, true},
        {0xF69EA3C7u, kPortLabelCharacterSelect, false, true},
        {0x109641AAu, kPortLabelCharacterSelect, false, true},
        {0x86ABCE30u, kPortLabelLevelSelect, false, true},
        {0x18CCA08Du, kPortLabelLevelSelect, false, true},
        {0xD68317BDu, kPortLabelLevelSelect, false, true},
        {0xF0B9B9A1u, kPortLabelLevelSelect, false, true},
        {0xB447C0FBu, kPortLabelLevelSelect, false, true},
        {0x0D41E9C5u, 1438u, true, true},
        {0xDD2C827Du, 1438u, true, true},
        {0x4F74CB0Eu, 1438u, true, true},
        {0xAAEA16E1u, 1438u, true, true},
        {0xC8BCDE15u, 1438u, true, true},
    };
    constexpr uint32_t kFontDraw = 0x002F5778u;    // (x, y, colour, flags, t0 text, f12 scale x, f13 scale y), queued
    constexpr uint32_t kFontMeasure = 0x002F5F90u; // (text, flags): width in pixels at scale 1
    constexpr uint32_t kFontFlags = 2u;            // the font of the front end's values (Options overlay)
    bool g_fontLabels = false;
    bool g_traceLabels = false;
    uint32_t g_labelText = 0;       // a guest ring of string slots for the font queue
    uint32_t g_labelTextSlot = 0;
    constexpr uint32_t kLabelTextSlots = 256u, kLabelTextSlotSize = 96u;

    std::mutex g_labelTraceMutex;
    std::map<uint64_t, unsigned> g_labelTraceSeen; // key (clip, bitmap, crc) -> 1 seen, 2 seen opaque

    const MenuLabel *findMenuLabel(uint32_t crc)
    {
        for (const MenuLabel &label : kMenuLabels)
            if (label.crc == crc)
                return &label;
        return nullptr;
    }

    uint32_t labelString(uint8_t *rdram, const std::string &text)
    {
        if (g_labelText == 0u || text.empty())
            return 0u;
        const uint32_t slot = g_labelText + (g_labelTextSlot++ % kLabelTextSlots) * kLabelTextSlotSize;
        const size_t length = std::min<size_t>(text.size(), kLabelTextSlotSize - 1u);
        std::memcpy(rdram + slot, text.data(), length);
        rdram[slot + length] = 0;
        return slot;
    }

    // One string in the font at (left, top) in frame pixels: the font centres on x, so x is moved by half the width.
    float g_fontTextRight = 0.0f; // the right edge of the last string drawn
    void fontText(uint8_t *rdram, R5900Context *ctx, const std::string &text, float left, float top, float scale,
                  uint32_t rgb, unsigned alpha)
    {
        if (alpha == 0u)
            return;
        const uint32_t string = labelString(rdram, text);
        if (string == 0u)
            return;
        const uint32_t width = callGameFunctionF(rdram, ctx, g_displayRuntime, kFontMeasure, {string, kFontFlags});
        const float centre = left + static_cast<float>(static_cast<int32_t>(width)) * scale * 0.5f;
        g_fontTextRight = left + static_cast<float>(static_cast<int32_t>(width)) * scale;
        noteWidePortText(centre, top);
        const uint32_t colour = (std::min(alpha, 128u) << 24) | (rgb & 0xFFFFFFu);
        callGameFunctionF(rdram, ctx, g_displayRuntime, kFontDraw,
                          {static_cast<uint32_t>(std::lround(centre)), static_cast<uint32_t>(std::lround(top)),
                           static_cast<uint32_t>(-static_cast<int32_t>(colour)), kFontFlags, string},
                          scale, scale);
    }

    // A word in the style of the label pictures, for a picture box (left, top, height) in frame pixels.
    void drawLabelText(uint8_t *rdram, R5900Context *ctx, std::string text, float boxLeft, float boxTop, float boxHeight,
                       bool title, unsigned alpha)
    {
        while (!text.empty() && text.back() == ' ')
            text.pop_back();
        const float k = boxHeight / 60.0f; // the label bitmaps are 60 pixels high
        // the pictures' words: rows from 4.5 px in, capitals 20 px high from 8 px down; titles 26 px from 5 px down
        const float left = boxLeft + (title ? 5.0f : 4.5f) * k;
        const float top = boxTop + (title ? 5.0f + g_labelTitleNudgeY : 8.0f + g_labelNudgeY) * k;
        const float scale = (title ? g_labelTitleScale : g_labelScale) * k;
        if (!title)
        {
            // the capitals: 20 px high from 8 px down a 60 px picture
            if (g_labelMarks.size() >= 256u) // labels drawn outside the front end's render: no frames to compare
                g_labelMarks.clear();
            // the right edge until the text is measured below: about 0.6 capital heights a letter
            const LabelMark mark{text, boxLeft, boxTop + 18.0f * k, 20.0f * k, alpha,
                                 left + 12.0f * k * static_cast<float>(text.size())};
            const float visible = labelVisibility(mark);
            g_labelMarks.push_back(mark);
            static const bool traceAll = [] { const char *t = std::getenv("MKSM_TRACE_LABELS"); return t && std::atoi(t) >= 3; }();
            if (traceAll) // MKSM_TRACE_LABELS=3: every label text drawn, with the frame's count
                std::fprintf(stderr, "[mksm-labels] text %zu \"%s\" left %.1f centre %.1f height %.1f alpha %u x %.2f%s\n",
                             g_labelMarks.size(), text.c_str(), boxLeft, boxTop + 18.0f * k, 20.0f * k, alpha, visible,
                             visible < 1.0f ? " faded" : "");
            alpha = static_cast<unsigned>(std::lround(static_cast<float>(alpha) * visible));
            if (alpha == 0u)
                return;
        }
        const unsigned a = std::min(alpha, 128u);
        // the pictures' glow: dark red-brown, wide and faint outside, denser near the letters (font colours: 0x80 is
        // full intensity, the glyphs are modulated by them)
        for (const auto &offset : {std::pair{-2.0f, -2.0f}, std::pair{2.0f, -2.0f}, std::pair{-2.0f, 2.0f},
                                   std::pair{2.0f, 2.0f}})
            fontText(rdram, ctx, text, left + offset.first * k, top + offset.second * k, scale, 0x100806u, a / 5u);
        for (const auto &offset : {std::pair{-1.0f, 0.0f}, std::pair{1.0f, 0.0f}, std::pair{0.0f, -1.0f},
                                   std::pair{0.0f, 1.0f}})
            fontText(rdram, ctx, text, left + offset.first * k, top + offset.second * k, scale, 0x2A1814u,
                     a * 45u / 100u);
        g_fontTextRight = 0.0f;
        fontText(rdram, ctx, text, left, top, scale, title ? 0x766624u : 0x7C7C7Du, a * 9u / 10u);
        if (!title && g_fontTextRight > left && !g_labelMarks.empty() && g_labelMarks.back().text == text)
            g_labelMarks.back().right = g_fontTextRight;
    }

    std::string menuLabelText(uint8_t *rdram, const MenuLabel &label)
    {
        if (g_portTextBase == 0u)
            return {};
        return gameText(rdram, label.game ? label.text : g_portTextBase + label.text);
    }

    // PC Settings in the front end's Options (the screen object 0x5CA5B8, update 0x136560, page 3 = its top page with
    // Brightness, Audio and Gameplay; docs/research/2026-12-10-options-menu.md): a fourth row "PC Settings" under
    // Gameplay, drawn in the font one row step below it, with the clip's star and highlight moved onto it and the other
    // rows dimmed as the game dims them. Cross on it opens the game's own Gameplay page (page 7, with the clip's
    // animation) and makes it the PC Settings page: its title reads "PC Settings", its three row labels are hidden
    // and the PC rows (those of the pause list) are drawn in the font from where they are, following their slide and
    // fade, the star following the cursor. The buttons are those of the game's Audio and Gameplay pages: Left and Right
    // change a value (applied at once where it can be), Square puts every row back to its default, Cross keeps the
    // values (settings.ini) and Triangle restores them, both closing the page with the clip's own close animation
    // (state 0xC) back to the PC Settings row; the footer is the game's own of those pages (the Options overlay
    // 0x135F88, which draws the Gameplay values and footer, is skipped meanwhile, its footer 0x135C68 called alone). The game's update sees no input while the
    // row or the page has it (its pad words are cleared for the call), and is given the press that puts its own
    // cursor back on Gameplay or Brightness when the row is left, or that opens its Gameplay page.
    constexpr uint32_t kOptionsScreen = 0x005CA5B8u;
    constexpr uint32_t kOptionsTopPage = 3u, kOptionsAudioPage = 6u, kOptionsGameplayPage = 7u;
    constexpr uint32_t kStateCloseGameplay = 0xCu, kStateGameplayRow = 0x14u; // + row 0..2: the page's highlights
    constexpr uint32_t kPlayState = 0x00374B28u; // (player, &state)
    constexpr uint32_t kSoundMove = 0x0052AD00u, kSoundAccept = 0x0052ACF8u, kSoundBack = 0x0052ACFCu;
    constexpr uint32_t kPadUp = 0x1000u, kPadRight = 0x2000u, kPadDown = 0x4000u, kPadLeft = 0x8000u;
    constexpr uint32_t kPadTriangle = 0x10u, kPadCross = 0x40u, kPadSquare = 0x80u;
    constexpr uint32_t kPalFlag = 0x004E5CACu;
    GuestHook g_screenRenderHook{0x00377EB8u, 0x00377F80u, 0x27BDFFC0u, "the front-end screen render", nullptr, 0u};
    GuestHook g_optionsUpdateHook{0x00136560u, 0x001374B0u, 0x27BDFEF0u, "the front-end Options update", nullptr, 0u};
    GuestHook g_optionsOverlayHook{0x00135F88u, 0x00136560u, 0x27BDFF60u, "the front-end Options overlay", nullptr, 0u};
    constexpr uint32_t kStarCrcs[] = {0x54811410u, 0x00017E4Au}; // the highlight's star and its sparkle

    enum FeRole
    {
        kFeBrightness, // the top page's rows
        kFeAudio,
        kFeGameplay,
        kFeTitle, // "Options"
        kFeRounds, // the Gameplay page's rows
        kFeTime,
        kFeCamera,
        kFePageTitle, // "Gameplay"
        kFeRoles,
        kFeStar = kFeRoles,
        kFeNone
    };
    struct FeBox
    {
        bool seen = false;
        float left = 0, top = 0, height = 60;
        unsigned alpha = 0; // as the clip draws it, before any dimming
    };
    bool g_fePc = false;          // the PC Settings row and page are installed
    bool g_renderingOptions = false;
    FeBox g_feBoxes[kFeRoles];    // the boxes of this render of the Options screen
    FeBox g_feLast[kFeRoles];     // those of the previous one
    bool g_fePcRow = false;       // the top page's cursor is on the PC Settings row
    bool g_fePcPage = false;      // the Gameplay page is the PC Settings page
    bool g_fePcClosing = false;   // its close animation is playing (its labels still to hide)
    size_t g_fePcCursor = 0;
    uint32_t g_feHighlight = 0;   // the top page row the clip highlights while the PC row is selected
    uint32_t g_fePageHighlight = 0; // the Gameplay page row the clip highlights (0..2)
    uint32_t g_feStateWord = 0;   // a guest word for the state requested
    uint32_t g_fePadAddress[2] = {}, g_fePadSaved[2] = {};
    bool g_fePadSwapped = false;
    struct ShapeWord
    {
        uint32_t address, value;
    };
    ShapeWord g_shapeRestore[12]; // matrix or colour words changed for one shape, restored after it
    size_t g_shapeRestoreCount = 0;
    uint32_t g_feDumpPage = 0xFFFFFFFFu, g_feDumpFrames = 0; // MKSM_TRACE_LABELS: one dump of each settled page
    bool g_feDumping = false;

    FeRole feRoleOf(const MenuLabel &label, uint32_t crc)
    {
        for (uint32_t star : kStarCrcs)
            if (crc == star)
                return kFeStar;
        if (label.title)
        {
            if (label.game && label.text == 1439u)
                return kFeTitle;
            return !label.game && label.text == kPortLabelGameplay ? kFePageTitle : kFeNone;
        }
        if (label.game && label.text == 1431u)
            return kFeBrightness;
        if (label.game && label.text == 1492u)
            return kFeCamera;
        if (label.game)
            return kFeNone;
        switch (label.text)
        {
        case kPortLabelAudio: return kFeAudio;
        case kPortLabelGameplay: return kFeGameplay;
        case kPortLabelRounds: return kFeRounds;
        case kPortLabelMatchTime: return kFeTime;
        default: return kFeNone;
        }
    }

    const FeBox *feBox(FeRole role)
    {
        if (g_feBoxes[role].seen)
            return &g_feBoxes[role];
        return g_feLast[role].seen ? &g_feLast[role] : nullptr;
    }

    unsigned feAlpha(std::initializer_list<FeRole> roles, const FeBox *boxes)
    {
        unsigned top = 0;
        for (FeRole role : roles)
            if (boxes[role].seen)
                top = std::max(top, boxes[role].alpha);
        return top;
    }

    // The clip draws its idle rows at alpha 38 and ramps the highlighted one from 38 to 127 (six steps in twelve
    // frames; the row left drops at once), all scaled by the page's own fade. The least alpha of the rows is an idle
    // one's, so it gives the fade without the highlight's ramp (with the brightest, every row dipped at each move).
    constexpr float kFeIdleAlpha = 38.0f, kFeLevelStep = 1.0f / 12.0f;
    constexpr uint32_t kTopHighlightStates[3] = {1u, 3u, 4u}; // the top page's highlights of its rows 0..2

    float feFade(std::initializer_list<FeRole> roles, const FeBox *boxes)
    {
        unsigned least = 0xFFFFFFFFu;
        for (FeRole role : roles)
            if (boxes[role].seen)
                least = std::min(least, boxes[role].alpha);
        return least == 0xFFFFFFFFu ? 0.0f : std::min(1.0f, static_cast<float>(least) / kFeIdleAlpha);
    }

    unsigned feRowAlpha(float level, float fade)
    {
        return static_cast<unsigned>(std::lround((kFeIdleAlpha + (127.0f - kFeIdleAlpha) * level) * fade));
    }

    float g_fePcRowLevel = 0.0f;       // the PC row's highlight, 0 idle to 1 highlighted, ramped as the clip's
    std::vector<float> g_fePageLevels; // the page rows' highlights

    // The page's layout is the game's: rows of the Gameplay page's size and step, four at a time as on the Audio page
    // (the window scrolls with the cursor; arrows show the rows above and below), the side bar stretched by one row as
    // on the top page, the values centred in the page's value boxes (a fourth box is the third one drawn again).
    constexpr size_t kPageRows = 4u;
    size_t g_fePcFirst = 0; // the first row of the window
    struct FeValueBox
    {
        bool seen = false;
        float left = 0, top = 0, right = 0, bottom = 0;
    };
    FeValueBox g_feValueBoxes[3]; // the Gameplay page's value boxes, by row
    struct ShapeCall
    {
        bool pending = false;
        uint32_t args[7] = {};
        float depth = 0, dy = 0;
    };
    ShapeCall g_feRedraw;     // a shape to draw again, lower (the fourth value box)
    bool g_feInRedraw = false;

    // The box of the PC Settings row (row < 0: one step below Gameplay on the top page) or of the page's row i (from
    // the Gameplay page's first row)
    bool fePcRowBox(int row, FeBox &box)
    {
        const FeRole a = row < 0 ? kFeAudio : kFeRounds, b = row < 0 ? kFeGameplay : kFeTime;
        const FeBox *first = feBox(a), *second = feBox(b), *third = feBox(row < 0 ? kFeGameplay : kFeCamera);
        if (!first || !second || !third)
            return false;
        const float step = second->top - first->top;
        box = *first;
        if (row < 0)
            box.top = third->top + step;
        else
            box.top = first->top + row * step; // row: the window's slot
        return true;
    }

    void setShapeWord(uint8_t *rdram, uint32_t address, float value);

    // The side bar (two hooks, a medallion on each and a bar of two segments between them; its pictures by CRC) fits
    // the game's three rows: it is stretched for the PC Settings row on the top page and for the six rows of the
    // page. The top part is moved up by `up`, the bottom part down by `down`, the bar segments scaled between.
    constexpr uint32_t kSideHook = 0x4599E8C7u, kSideBar = 0x71960991u, kSideBottomGem = 0x49B7A657u;
    constexpr uint32_t kSideMarker = 0x59FB5186u; // the curl on the bar by the selected row: moves as the star

    void feSideBar(uint8_t *rdram, const ClipShape &shape, uint32_t page)
    {
        const uint32_t crc = shape.crc;
        if (crc != kSideHook && crc != kSideBar && crc != kSideBottomGem)
            return;
        const bool pcPage = (g_fePcPage && page == kOptionsGameplayPage) || g_fePcClosing;
        if (page != kOptionsTopPage && !pcPage)
            return;
        const FeBox *first = feBox(pcPage ? kFeRounds : kFeBrightness), *middle = feBox(pcPage ? kFeTime : kFeAudio);
        if (!first || !middle)
            return;
        const float step = middle->top - first->top;
        const float up = 0.0f;
        // the top page: one more row; the page (whose bar is shorter than the top page's): its rows past the second,
        // which leaves room for the down arrow under the last
        const float down = pcPage ? step * (std::min(kPageRows, g_pcRows.size()) - 2.0f) : step;
        const bool lower = (shape.top + shape.bottom) * 0.5f > middle->top + middle->height * 0.5f;
        float m[6];
        for (int i = 0; i < 6; ++i)
            m[i] = readF32(rdram, kShapeMatrix + i * 4u);
        if (crc == kSideBar)
        {
            // Y' = newTop + (Y - top) * scale, the segments' top P = the upper one's top
            const float height = shape.bottom - shape.top;
            const float pivot = lower ? shape.top - height : shape.top;
            const float scale = (2.0f * height + up + down) / (2.0f * height);
            const float target = pivot - up;
            setShapeWord(rdram, kShapeMatrix + 12u, m[3] * scale);
            setShapeWord(rdram, kShapeMatrix + 16u, m[4] * scale);
            setShapeWord(rdram, kShapeMatrix + 20u, m[5] * scale + (target - pivot * scale) * 20.0f);
        }
        else
        {
            const bool bottom = crc == kSideBottomGem || (crc == kSideHook && lower);
            setShapeWord(rdram, kShapeMatrix + 20u, m[5] + (bottom ? down : -up) * 20.0f);
        }
    }

    void playMenuSound(uint8_t *rdram, R5900Context *ctx, uint32_t pointer)
    {
        const uint32_t function = readU32(rdram, pointer);
        if (function >= 0x100000u && function < 0x2000000u)
            callGameFunctionF(rdram, ctx, g_displayRuntime, function, {});
    }

    uint32_t optionsPage(uint8_t *rdram)
    {
        const uint32_t player = readU32(rdram, kOptionsScreen + 8u);
        return player >= 0x100000u && player < 0x2000000u ? readU32(rdram, player + 0x2E4u) : 0xFFFFFFFFu;
    }

    void playOptionsState(uint8_t *rdram, R5900Context *ctx, uint32_t state)
    {
        const uint32_t player = readU32(rdram, kOptionsScreen + 8u);
        if (g_feStateWord == 0u || player < 0x100000u || player >= 0x2000000u)
            return;
        writeU32(rdram, g_feStateWord, state);
        callGameFunctionF(rdram, ctx, g_displayRuntime, kPlayState, {player, g_feStateWord});
    }

    void setShapeWord(uint8_t *rdram, uint32_t address, float value)
    {
        if (g_shapeRestoreCount < std::size(g_shapeRestore))
            g_shapeRestore[g_shapeRestoreCount++] = {address, readU32(rdram, address)};
        uint32_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        writeU32(rdram, address, bits);
    }

    // the Continue row of the main menu (below)
    bool mainShape(uint8_t *rdram, R5900Context *ctx, const ClipShape &shape, const MenuLabel *known, bool star,
                   bool replace);
    void mainRenderBegin(uint8_t *rdram, R5900Context *ctx, uint32_t screen);
    void drawContinueDetails(uint8_t *rdram, R5900Context *ctx); // Continue's box
    void mainRenderEnd(uint8_t *rdram, R5900Context *ctx);
    bool mainContinueOn();

    void shapeDrawBefore(uint8_t *rdram, R5900Context *ctx)
    {
        if (g_feInRedraw)
            return;
        const ClipShape shape = readClipShape(rdram, ctx);
        if (!shape.valid)
            return;
        if (g_traceWide)
        {
            const float width = static_cast<float>(static_cast<int32_t>(readU32(rdram, kScreenWidthAddress)));
            if (shape.right - shape.left >= width * 0.95f || shape.left <= width * 0.02f || shape.right >= width * 0.98f)
                traceWide("shape", getRegU32(ctx, 16), shape.bitmap, shape.crc, shape.left, shape.right, shape.top, shape.bottom);
        }
        // a wide picture: the shape keeps its 4:3 shape, at its anchor (wideAnchor); the boxes below stay 4:3
        std::tie(g_wideA, g_wideB) = wideElementAnchor(rdram, getRegU32(ctx, 16), shape.clip, getRegU32(ctx, 18), shape.left, shape.right,
                                                        shape.top, shape.bottom, shape.bitmap == 0xFFFFFFFFu);
        // the character select's characters (pictures, one clip player each: 0x5C0798 + slot * 0x348, 8 slots, set up
        // by 0x13B4C8) keep their 4:3 places about the middle, as one group, instead of each going to its side
        if (const uint32_t slot = getRegU32(ctx, 16) - 0x005C0798u; slot < 8u * 0x348u && slot % 0x348u == 0u)
        {
            const float width = static_cast<float>(static_cast<int32_t>(readU32(rdram, kScreenWidthAddress)));
            if (const auto centre = wideAnchor(rdram, width * 0.5f - 1.0f, width * 0.5f + 1.0f); centre.first != 1.0f)
                std::tie(g_wideA, g_wideB) = centre;
        }
        bool cover = false;
        if (g_wideCenter && g_wideCover &&
            ((g_inBackdrop && isBackdropPlayer(getRegU32(ctx, 16))) || (shape.crc != 0u && isTransitionBitmap(shape.crc))))
            if (const float k = wideAnchor(rdram, 0.0f, 1.0f).first; k != 1.0f)
            {
                cover = true;
                g_wideA = 1.0f, g_wideB = 0.0f;
                const float s = 1.0f / k, middle = 240.0f * 20.0f; // the matrix is in twips
                setShapeWord(rdram, kShapeMatrix + 12u, readF32(rdram, kShapeMatrix + 12u) * s);
                setShapeWord(rdram, kShapeMatrix + 16u, readF32(rdram, kShapeMatrix + 16u) * s);
                setShapeWord(rdram, kShapeMatrix + 20u, (readF32(rdram, kShapeMatrix + 20u) - middle) * s + middle);
                if (g_traceWide)
                    traceWide("cover", getRegU32(ctx, 16), shape.bitmap, shape.crc, shape.left, shape.right, shape.top, shape.bottom);
            }
        if (g_clipScissor.squeezed && (shape.bitmap == 0xFFFFFFFFu || cover))
        {
            const std::pair<float, float> box = wideAnchor(rdram, 0.0f, 1.0f);
            if (g_wideA != box.first || g_wideB != box.second)
            {
                setClipScissor(rdram, ctx, true);
                g_scissorWidened = true;
            }
        }
        if (g_wideA != 1.0f)
        {
            setShapeWord(rdram, kShapeMatrix, readF32(rdram, kShapeMatrix) * g_wideA);
            setShapeWord(rdram, kShapeMatrix + 4u, readF32(rdram, kShapeMatrix + 4u) * g_wideA);
            setShapeWord(rdram, kShapeMatrix + 8u, readF32(rdram, kShapeMatrix + 8u) * g_wideA + g_wideB * 20.0f);
        }
        static const bool dumpAll = [] { const char *t = std::getenv("MKSM_TRACE_LABELS"); return t && std::atoi(t) >= 2; }();
        if (g_feDumping || (dumpAll && (g_fePcRow || g_fePcPage)))
            std::fprintf(stderr, "[mksm-labels] page %u%s: crc %08X bmp %u box %.1f,%.1f-%.1f,%.1f alpha %u\n", g_feDumpPage,
                         g_renderingOptions ? "" : " outside",
                         shape.crc, shape.bitmap, shape.left, shape.top, shape.right, shape.bottom, shape.alpha);
        const bool english = g_textLanguage == 0u || g_textPack; // the words of the port's labels
        const uint32_t crc = shape.crc;
        const MenuLabel *known = findMenuLabel(crc);
        bool star = false;
        for (uint32_t s : kStarCrcs)
            star = star || crc == s;
        static const MenuLabel kNoLabel{0u, 0u, false, false};
        if (known && known->title && known->game && known->text == kTextDialogTitle && g_deleteRow >= 0 && g_fontLabels &&
            english && g_portTextBase != 0u)
        {
            // the delete box is up: the screen's title reads "Delete Game" (the box's own reads "Delete saved game?")
            ctx->r[8] = _mm_setzero_si128();
            drawLabelText(rdram, ctx, gameText(rdram, g_portTextBase + kPortDeleteScreenTitle), shape.left, shape.top,
                          shape.bottom - shape.top, true, shape.alpha);
            return;
        }
        // the star's sparkle is a clip of its own, drawn outside the Options screen's render
        const FeRole role = g_fePc && (g_renderingOptions || (star && (g_fePcRow || g_fePcPage)))
                                && (known || star)
                                ? feRoleOf(known ? *known : kNoLabel, crc)
                                : kFeNone;
        if (role < kFeRoles)
            g_feBoxes[role] = {true, shape.left, shape.top, shape.bottom - shape.top, shape.alpha};
        const bool topRow = role == kFeBrightness || role == kFeAudio || role == kFeGameplay;
        const bool pageRow = role == kFeRounds || role == kFeTime || role == kFeCamera;
        const bool replace = g_fontLabels && english && known;
        if (mainContinueOn() && !g_renderingOptions && mainShape(rdram, ctx, shape, known, star, replace))
            return;
        const uint32_t page = optionsPage(rdram);
        const bool onPage = page == kOptionsGameplayPage;
        if (g_fePc && g_renderingOptions)
            feSideBar(rdram, shape, page);
        const bool shown = g_fePcPage || g_fePcClosing;
        if (shown && g_renderingOptions && crc == 0u && shape.bitmap == 0xFFFFFFFFu && shape.left >= 300.0f &&
            shape.right - shape.left < 300.0f)
        {
            // a value box of the Gameplay page: which row, by the nearest row label
            const float centre = (shape.top + shape.bottom) * 0.5f;
            int row = -1;
            float best = 1e9f;
            for (int r = 0; r < 3; ++r)
                if (const FeBox *b = feBox(static_cast<FeRole>(kFeRounds + r)))
                {
                    const float d = std::fabs(b->top + b->height * 0.5f - centre);
                    if (d < best)
                        best = d, row = r;
                }
            if (row >= 0)
            {
                g_feValueBoxes[row] = {true, shape.left, shape.top, shape.right, shape.bottom};
                const FeBox *first = feBox(kFeRounds), *second = feBox(kFeTime);
                if (row == 2 && first && second && std::min(kPageRows, g_pcRows.size()) > 3u)
                {
                    g_feRedraw.pending = true;
                    for (int i = 0; i < 7; ++i)
                        g_feRedraw.args[i] = getRegU32(ctx, 4 + i);
                    g_feRedraw.depth = ctx->f[12];
                    g_feRedraw.dy = second->top - first->top;
                }
            }
        }
        if (shown && (pageRow || role == kFePageTitle))
        {
            ctx->r[8] = _mm_setzero_si128(); // the page draws its own rows; its title becomes "PC Settings"
            if (role == kFePageTitle && g_portTextBase != 0u)
                drawLabelText(rdram, ctx, gameText(rdram, g_portTextBase + kPortLabelPcSettings), shape.left, shape.top,
                              shape.bottom - shape.top, true, shape.alpha);
        }
        else
        {
            unsigned alpha = shape.alpha;
            if (g_fePcRow && topRow)
            {
                // the PC row has the highlight: the row the clip highlights is drawn as the others
                const unsigned idle = feRowAlpha(0.0f, feFade({kFeBrightness, kFeAudio, kFeGameplay}, g_feLast));
                alpha = std::min(alpha, std::max(idle, 1u));
                if (!replace && shape.alpha > 0u) // a picture: scale the colour transform's alpha for this shape
                    setShapeWord(rdram, kShapeColourMul + 24u,
                                 readF32(rdram, kShapeColourMul + 24u) * static_cast<float>(alpha) /
                                     static_cast<float>(shape.alpha));
            }
            if ((role == kFeStar || (crc == kSideMarker && g_renderingOptions)) && (g_fePcPage ? onPage : g_fePcRow))
            {
                // the star moves to the PC row or the page's selected row: shift the element's matrix (twips)
                FeBox target;
                const FeRole base = g_fePcPage ? kFeRounds : kFeBrightness;
                const FeBox *from = feBox(static_cast<FeRole>(base + std::min(g_fePcPage ? g_fePageHighlight
                                                                                         : g_feHighlight, 2u)));
                if (!g_renderingOptions)
                {
                    // the sparkle clip (drawn after the screen) stays by the row where it was when the page opened:
                    // from the row it is by
                    float best = 1e9f;
                    for (int r = 0; r < 3; ++r)
                        if (const FeBox *b = feBox(static_cast<FeRole>(base + r)))
                            if (std::fabs(b->top - shape.top) < best)
                                best = std::fabs(b->top - shape.top), from = b;
                }
                if (from && fePcRowBox(g_fePcPage ? static_cast<int>(g_fePcCursor - g_fePcFirst) : -1, target))
                {
                    const float dy = (target.top + target.height * 0.5f) - (from->top + from->height * 0.5f);
                    if (dy != 0.0f)
                        setShapeWord(rdram, kShapeMatrix + 20u, readF32(rdram, kShapeMatrix + 20u) + dy * 20.0f);
                }
            }
            if (replace)
            {
                ctx->r[8] = _mm_setzero_si128(); // no triangles: the shape draws nothing
                drawLabelText(rdram, ctx, menuLabelText(rdram, *known), shape.left, shape.top, shape.bottom - shape.top,
                              known->title, alpha);
            }
        }
        if (!g_traceLabels)
            return;
        const uint64_t key = (static_cast<uint64_t>(shape.clip & 0xFFFFu) << 48) ^
                             (static_cast<uint64_t>(shape.bitmap & 0xFFFFu) << 32) ^ shape.crc;
        const unsigned level = shape.alpha >= 120u ? 2u : 1u;
        {
            std::lock_guard<std::mutex> lock(g_labelTraceMutex);
            unsigned &seen = g_labelTraceSeen[key];
            if (seen >= level)
                return;
            seen = level;
        }
        std::fprintf(stderr,
                     "[mksm-labels] clip 0x%X bitmap %u crc %08X box %.1f,%.1f-%.1f,%.1f (%.0fx%.0f) rgba %08X "
                     "alpha %u%s%s\n",
                     shape.clip, shape.bitmap, shape.crc, shape.left, shape.top, shape.right, shape.bottom,
                     shape.right - shape.left, shape.bottom - shape.top, shape.rgba, shape.alpha,
                     level == 2u ? " opaque" : "", replace ? " (font label)" : "");
    }

    void shapeDrawAfter(uint8_t *rdram, R5900Context *ctx)
    {
        if (g_feInRedraw)
            return;
        if (g_scissorWidened)
        {
            g_scissorWidened = false;
            setClipScissor(rdram, ctx, false);
        }
        while (g_shapeRestoreCount > 0u)
        {
            --g_shapeRestoreCount;
            writeU32(rdram, g_shapeRestore[g_shapeRestoreCount].address, g_shapeRestore[g_shapeRestoreCount].value);
        }
        if (g_feRedraw.pending)
        {
            // the same shape again, one row lower (the element's matrix moved for the call)
            g_feRedraw.pending = false;
            g_feInRedraw = true;
            const uint32_t saved = readU32(rdram, kShapeMatrix + 20u);
            const float m5 = readF32(rdram, kShapeMatrix + 20u) + g_feRedraw.dy * 20.0f;
            uint32_t bits;
            std::memcpy(&bits, &m5, sizeof(bits));
            writeU32(rdram, kShapeMatrix + 20u, bits);
            const uint32_t *a = g_feRedraw.args;
            uint32_t savedX[3];
            for (uint32_t i = 0; i < 3u; ++i)
                savedX[i] = readU32(rdram, kShapeMatrix + i * 4u);
            if (g_wideA != 1.0f)
                for (uint32_t i = 0; i < 3u; ++i)
                {
                    const float v = readF32(rdram, kShapeMatrix + i * 4u) * g_wideA + (i == 2u ? g_wideB * 20.0f : 0.0f);
                    uint32_t word;
                    std::memcpy(&word, &v, sizeof(word));
                    writeU32(rdram, kShapeMatrix + i * 4u, word);
                }
            callGameFunctionF(rdram, ctx, g_displayRuntime, kShapeDraw, {a[0], a[1], a[2], a[3], a[4], a[5], a[6]},
                              g_feRedraw.depth);
            for (uint32_t i = 0; i < 3u; ++i)
                writeU32(rdram, kShapeMatrix + i * 4u, savedX[i]);
            writeU32(rdram, kShapeMatrix + 20u, saved);
            g_feInRedraw = false;
        }
    }

    // The scene behind the save box (the user's request, 2026-12-15/17): while the card is written (0x2196C8: open,
    // write, flush, close, each polled with sceMcSync in no-wait mode), every frame is drawn by the message box itself
    // (0x216B70 -> 0x2F8F98: the frame renderer 0x2416A0, the box's 2D callback, the packet 0x24C510), with no world
    // in it. Its colour buffer is not cleared (only the depth is), and the end-of-frame glow adds a quarter of the
    // blurred picture to it every frame: the frozen picture turns white and blue behind the box within a few frames
    // (seen with PS2X_MC_DELAY, docs/MKSM.md). The Save Game list just before draws its paused world each frame with
    // 0x2F4900 (the frame renderer, then 0x227180, actor 0 and the visible actors 1..14 through 0x236A48 or
    // 0x225ED0, then 0x30FC40, then the packet). Here the same world steps run after the box frame's renderer call
    // (0x2416A0 returning to 0x2F9754), so the box stands over the paused scene as the game's menus do, and the
    // world's drawing covers the picture again each frame. Before the box (the one clip the screen manager draws in
    // these frames, 0x378440 -> 0x373DD0), a black shape at half opacity over the whole screen darkens the scene as
    // the overwrite question before it does (drawn as the clips draw their solid backgrounds, 0x22FF50, into the
    // box's packet). MKSM_SAVE_BACKDROP=0 leaves the frames as the game draws them.
    constexpr uint32_t kCardWrite = 0x002196C8u;
    constexpr uint32_t kBoxFrameReturn = 0x002F9754u; // 0x2F8F98's call of the frame renderer returns here
    GuestHook g_cardWriteHook{kCardWrite, 0x002198D0u, 0x27BDFF80u, "the save file's card write", nullptr, 0u};
    GuestHook g_frameRendererHook{0x002416A0u, 0x00242030u, 0x27BDFF50u, "the frame renderer", nullptr, 0u};
    std::atomic<int> g_cardWriting{0};
    bool g_saveWorldPending = false;
    bool g_saveWorldLogged = false;

    void cardWriteBefore(uint8_t *, R5900Context *) { ++g_cardWriting; }
    void cardWriteAfter(uint8_t *, R5900Context *) { --g_cardWriting; }

    // The controller-disconnected box (0x2C5C18(player, port), modal: it returns once the pad is back and Cross is
    // pressed; docs/research/2026-12-18-pad-disconnect-box.md), opened when player 1's gamepad is lost in play (the
    // toolkit's Player1Pad: the port reads disconnected). Its frames are drawn by the system dialog drawer 0x2F8F98 as
    // the save box's are (the frame renderer returning to 0x2F9754), after 8 bare lead-in frames (0x2416A0 returning to
    // 0x2C5D38 and 0x2C5DC8): in play the paused scene is drawn in all of them and darkened under the box, as for the
    // save box (in the front end, where it can open too, there is no scene). On its first frame (the game has stopped
    // the sound effects by then) the game's message box sound plays, with a Shao Kahn taunt where his voice is loaded,
    // and the prompt's icon steps through the controllers while none is there (padBoxFrame).
    GuestHook g_padBoxHook{0x002C5C18u, 0x002C6148u, 0x27BDFC10u, "the controller-disconnected box", nullptr, 0u};
    std::atomic<int> g_padBox{0};
    bool g_padBoxInPlay = false; // opened in play, not in the front end (*0x52B01C)
    int g_padBoxFrames = 0;
    int64_t g_padBoxSince = 0;
    uint32_t g_padBoxText = 0u; // the box's text, written once by its sprintf (sp + 0x20 of its frame, 644 bytes)
    uint32_t g_padBoxPort = 1u;
    enum class PromptStyle { PlayStation, Xbox, Keyboard, Nintendo };
    std::atomic<uint32_t> g_gameModeNow{0}; // the game's mode word (1 Ko-op, 2 Versus), from roomTraceLoop
    bool g_padBoxExtras = true; // the sound and the taunt, the two players' sides (not in Classic mode)
    // In a two-player mode's play the box asks both players for their controllers, always player 1 first (the user,
    // 2026-12-18): the toolkit's assignment (PSPadBackend::setAssigning; a press of any gamepad or a key takes player
    // 1, then a press of another gamepad player 2), the box's text the step's instruction, two sides drawn over it
    // (padBoxSides: each player's controller, or none, and its state); the box's own Cross is kept from it until both
    // chose, then given once (padPressedRead), so it closes as the game made it
    bool g_padAssign = false;
    int g_padAssignPlayers = 2; // 1 in one-player play: the box asks player 1 alone, its side in the middle
    // the players asked (0 player 1, 1 player 2): in a two-player mode only the one whose controller was lost, both
    // when both were (the user, 2026-12-18: player 2 back could take player 1); the other keeps his
    int g_padAssignFrom = 0, g_padAssignTo = 1;
    bool g_padAssignClosed = false;
    int64_t g_padAssignDoneAt = 0; // when the last player chose: the box shows the chosen controllers a moment
    // the sides' controller pictures (assets/prompts/devices, Kenney's Input Prompts, CC0): each kind on a spare
    // icon glyph of the large font of its own (kDeviceChars), all painted once while the box shows
    // (registerPromptIcons, g_boxPictures) and drawn scaled up: a controller connected or gone changes only the
    // glyphs drawn, nothing is painted again (a new painting showed the glyphs' own arrows for a moment; the user,
    // 2026-12-18). Each side's row of kinds (g_boxRow: while the player is asked the devices he may choose, then
    // the one chosen) and the kind whose button its prompt shows now (g_boxCurrent, cycling)
    enum BoxDevice { kDeviceNone, kDeviceXbox, kDevicePlayStation, kDeviceNintendo, kDeviceKeyboard, kDeviceKinds };
    constexpr const char *kDeviceFiles[] = {"none", "xbox", "playstation", "nintendo", "keyboard"};
    constexpr char kDeviceChars[kDeviceKinds] = {'`', '{', '}', '<', '>'};
    bool g_boxPictures = false;
    constexpr int kBoxRowMax = 5;
    int g_boxRow[2][kBoxRowMax] = {};
    int g_boxRowCount[2] = {};
    int g_boxCurrent[2] = {kDeviceKeyboard, kDeviceKeyboard};
    // the Cross of each kind on a prompt glyph of its own (Xbox, PlayStation, Nintendo, player 1's key; '$' player
    // 2's own key), painted with the pictures, so the cycling prompts only change the glyph they draw
    constexpr char kBoxCrossChars[4] = {'=', '|', '~', '*'};
    constexpr char kBoxCross2Key = '$';
    bool g_boxCrosses = false;
    PS2PadBindings::Map g_promptPlayer2;     // player 2's own keys (PS2X_PAD2_*), for its keycaps
    PS2PadBindings::Map g_promptPlayer2Menu; // and in menus (his move keys the arrows)
    char boxCrossChar(int side, int kind)
    {
        return side == 1 && kind == kDeviceKeyboard ? kBoxCross2Key : kBoxCrossChars[std::clamp(kind, 1, 4) - 1];
    }
    PromptStyle boxStyleOf(int device)
    {
        return device == kDeviceXbox          ? PromptStyle::Xbox
               : device == kDevicePlayStation ? PromptStyle::PlayStation
               : device == kDeviceNintendo    ? PromptStyle::Nintendo
                                              : PromptStyle::Keyboard;
    }
    std::string deviceFile(int device); // "" without the picture (the kind written out)
    std::string boxKeyText(int side);   // a Cross key without a keycap written out, "" when it has one
    uint32_t g_padSidesText = 0u; // guest text for the sides (8 slots of 64 bytes)
    PromptStyle styleOf(PSPadBackend::InputDevice device, const std::string &gamepadName);
    void padBoxFrame(uint8_t *rdram, R5900Context *ctx); // after the prompts

    void padBoxBefore(uint8_t *rdram, R5900Context *ctx)
    {
        g_padBoxInPlay = readU32(rdram, 0x0052B01Cu) != 1u;
        g_padBoxFrames = 0;
        g_padBoxSince = menuClockMs();
        g_padBoxText = getRegU32(ctx, 29) - 0x3F0u + 0x20u; // at the entry, before its addiu sp,sp,-0x3F0
        g_padBoxPort = getRegU32(ctx, 5) + 1u;
        PSPadBackend::setChoosingPort(static_cast<int>(g_padBoxPort) - 1);
        const uint32_t mode = g_gameModeNow.load();
        // in play, one player's box too (the user, 2026-12-18): the same side, alone in the middle
        g_padAssign = g_padBoxExtras && g_padBoxInPlay && g_padSidesText != 0u;
        g_padAssignPlayers = mode == 1u || mode == 2u ? 2 : 1;
        g_padAssignClosed = false;
        g_padAssignDoneAt = 0;
        g_padAssignFrom = g_padAssignPlayers == 2 && g_padBoxPort == 2u ? 1 : 0;
        g_padAssignTo = g_padAssignPlayers == 2 && (g_padBoxPort == 2u || PSPadBackend::player2PadLost()) ? 1 : 0;
        if (g_padAssign)
        {
            PSPadBackend::setAssigning(true, g_padAssignFrom, g_padAssignTo);
            std::fprintf(stderr, "[mksm-pad] the box asks %s\n",
                         g_padAssignFrom == g_padAssignTo ? (g_padAssignFrom == 0 ? "player 1" : "player 2") : "both players");
        }
        ++g_padBox;
        std::fprintf(stderr, "[mksm-pad] the controller-disconnected box (port %u, %s)\n", getRegU32(ctx, 5) + 1u,
                     g_padBoxInPlay ? "in play" : "front end");
    }
    void padBoxAfter(uint8_t *, R5900Context *)
    {
        --g_padBox;
        PSPadBackend::setChoosingPort(-1);
        if (std::exchange(g_padAssign, false))
            PSPadBackend::setAssigning(false);
        g_boxRowCount[0] = g_boxRowCount[1] = 0;
        g_boxCrosses = g_boxPictures = false;
        std::fprintf(stderr, "[mksm-pad] the box closed after %d frames\n", g_padBoxFrames);
    }

    void frameRendererBefore(uint8_t *rdram, R5900Context *ctx)
    {
        const uint32_t ra = getRegU32(ctx, 31);
        const bool padBox = g_padBox.load() > 0;
        if (padBox && ra == kBoxFrameReturn)
            padBoxFrame(rdram, ctx);
        g_saveWorldPending = (g_cardWriting.load() > 0 && ra == kBoxFrameReturn) ||
                             (padBox && g_padBoxInPlay &&
                              (ra == kBoxFrameReturn || ra == 0x002C5D38u || ra == 0x002C5DC8u));
    }

    void frameRendererAfter(uint8_t *rdram, R5900Context *ctx)
    {
        if (!g_saveWorldPending || !g_displayRuntime)
            return;
        g_saveWorldPending = false;
        // 0x2F4900's world steps, with its flags: *0x6CC340 (the frozen-update marker) around them, *0x6BF12C set
        constexpr uint32_t kFrozenUpdate = 0x006CC340u, kFrozenWorld = 0x006BF12Cu;
        constexpr uint32_t kActors = 0x005E3A80u, kActorSize = 0x33C0u, kActorCount = 15u;
        writeU32(rdram, kFrozenUpdate, 1u);
        writeU32(rdram, kFrozenWorld, 1u);
        callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00227180u, {});
        callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00236A48u, {kActors});
        if (readU32(rdram, 0x006CC2FCu) == 0u)
            for (uint32_t i = 1; i < kActorCount; ++i)
            {
                const uint32_t actor = kActors + i * kActorSize;
                const uint32_t flags = readU32(rdram, actor + 0x70u);   // bytes +0x70 .. +0x73
                const uint32_t flags2 = readU32(rdram, actor + 0x74u);  // byte +0x74
                const bool asSkeleton = (flags2 & 0xFFu) != 0u;
                if (asSkeleton)
                    callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00225ED0u, {actor, 0x0062EB40u, 0u, 0u, 0u, 0u, 1u});
                const bool hidden = (readU32(rdram, actor + 0x7Cu) & 1u) != 0u; // bit 32 of the double word at +0x78
                const uint32_t model = readU32(rdram, actor + 0x1E0Cu) >> 16;  // the half word at +0x1E0E
                if ((flags & 0xFFu) == 0u && !asSkeleton && !hidden && model != 0xFFFFu)
                    callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00236A48u, {actor});
            }
        callGameFunctionF(rdram, ctx, g_displayRuntime, 0x0030FC40u, {});
        writeU32(rdram, kFrozenUpdate, 0u);
        if (!g_saveWorldLogged)
        {
            g_saveWorldLogged = true;
            std::fprintf(stderr, "[mksm] saving: the paused scene drawn behind the box\n");
        }
    }

    GuestHook g_screenClipHook{0x00378440u, 0x003784D0u, 0x27BDFFC0u, "the screen manager's clip render", nullptr, 0u};
    constexpr uint32_t kSolidShape = 0x0022FF50u;
    bool g_saveDarkenLogged = false;

    // a solid rectangle (frame pixels; colour r, g, b, a in the low to high bytes, a 0x80 opaque) drawn as the clips
    // draw their solid backgrounds (0x22FF50), at the nearest depth
    void drawSolidRect(uint8_t *rdram, R5900Context *ctx, int32_t left, int32_t top, int32_t right, int32_t bottom,
                       uint32_t rgba)
    {
        // the shape's points (int x, y in 1/20 pixel, two triangles) and its colour, below the stack: out of the
        // drawing's own frames
        const uint32_t points = ((getRegU32(ctx, 29) - 0x800u) & ~0xFu) & 0x1FFFFFFFu;
        const uint32_t colour = points + 0x40u;
        if (points < 0x00100000u || colour + 4u > PS2_RAM_SIZE)
            return;
        const int32_t x0 = left * 20, x1 = right * 20, y0 = top * 20, y1 = bottom * 20;
        const int32_t corners[6][2] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y0}, {x1, y1}, {x0, y1}};
        for (uint32_t i = 0; i < 6u; ++i)
        {
            writeU32(rdram, points + i * 8u, static_cast<uint32_t>(corners[i][0]));
            writeU32(rdram, points + i * 8u + 4u, static_cast<uint32_t>(corners[i][1]));
        }
        writeU32(rdram, colour, rgba);
        // the clips' 2D state: the matrix (6 floats at 0x4F45D0) and the colour factors (multiply, add per channel,
        // 8 floats after it), kept and set to none around the shape
        constexpr uint32_t kShapeState = 0x004F45D0u, kShapeStateWords = 14u;
        uint32_t saved[kShapeStateWords];
        for (uint32_t i = 0; i < kShapeStateWords; ++i)
            saved[i] = readU32(rdram, kShapeState + i * 4u);
        constexpr uint32_t kOne = 0x3F800000u;
        const uint32_t identity[kShapeStateWords] = {kOne, 0u, 0u, 0u, kOne, 0u, kOne, 0u, kOne, 0u, kOne, 0u, kOne, 0u};
        for (uint32_t i = 0; i < kShapeStateWords; ++i)
            writeU32(rdram, kShapeState + i * 4u, identity[i]);
        const bool pal = readU32(rdram, 0x004E5CACu) != 0u;
        callGameFunctionF(rdram, ctx, g_displayRuntime, kSetScissor, {0u, 0u, 0x280u, pal ? 0x100u : 0xE0u});
        // the fourth argument is the points' depth: the box's own, the nearest (0xFFFFFF), so the world's depth
        // does not hold the shape back and the box (depth test greater or equal) still draws over it
        callGameFunctionF(rdram, ctx, g_displayRuntime, kSolidShape, {points, colour, 2u, 0x00FFFFFFu});
        for (uint32_t i = 0; i < kShapeStateWords; ++i)
            writeU32(rdram, kShapeState + i * 4u, saved[i]);
    }

    void drawSaveBackdrop(uint8_t *rdram, R5900Context *ctx)
    {
        if ((g_cardWriting.load() <= 0 && !(g_padBox.load() > 0 && g_padBoxInPlay)) || !g_displayRuntime)
            return;
        // black, a = 0x40: half, as dark as the overwrite question's scene
        const int32_t width = static_cast<int32_t>(readU32(rdram, kScreenWidthAddress));
        drawSolidRect(rdram, ctx, -40, -80, (width > 0 ? width : 640) + 40, 560, 0x40000000u);
        if (!g_saveDarkenLogged)
        {
            g_saveDarkenLogged = true;
            std::fprintf(stderr, "[mksm] saving: the scene darkened behind the box\n");
        }
    }

    // the two players' sides of the controller box (g_padAssign): "Player 1" and "Player 2", each with its controller
    // (its icon and kind, the keyboard for player 1 without a gamepad, "No controller" for player 2) and its state,
    // over the box's lower half, drawn with the game's centred text after the box's clip
    void padBoxSides(uint8_t *rdram, R5900Context *ctx)
    {
        if (!g_padAssign || g_padBox.load() <= 0 || g_padSidesText == 0u || !g_displayRuntime)
            return;
        const int step = PSPadBackend::assignStep();
        const bool one = g_padAssignPlayers == 1;
        // the scaled centred text of the dialogs' footers (0x2F5778(sx, sy, x, y, colour, 2, text): the front end's font,
        // as the box's own text); the colour a grey level (0x80 white), or negated 0xAARRGGBB: the titles in the game's
        // gold. Between the title and the state, the controllers' pictures: their glyphs drawn large
        constexpr uint32_t kCentredScaledText = 0x002F5778u;
        constexpr int32_t kSideX[2] = {215, 425}, kTitleY = 246, kDeviceY = 250, kStateY = 314;
        constexpr float kDeviceScale = 3.8f;
        constexpr uint32_t kYellow = static_cast<uint32_t>(-static_cast<int32_t>(0x7F806818u));
        uint32_t slot = 0;
        const auto draw = [&](int32_t x, int32_t y, uint32_t colour, const std::string &text, float scale)
        {
            const uint32_t address = g_padSidesText + (slot++ % 8u) * 64u;
            const size_t length = std::min<size_t>(text.size(), 63u);
            std::memcpy(rdram + address, text.data(), length);
            rdram[address + length] = 0;
            callGameFunctionF(rdram, ctx, g_displayRuntime, kCentredScaledText,
                              {static_cast<uint32_t>(x), static_cast<uint32_t>(y), colour, 2u, address}, scale, scale);
        };
        // a device's picture; the keyboard's smaller (its picture is taller than the controllers'), kept on the row's
        // middle (the glyph's quad starts about 1.6 scale units below y and is about 10.2 tall)
        const auto drawDevice = [&](int32_t x, int device, uint32_t colour, float full)
        {
            const float scale = device == kDeviceKeyboard ? full * 0.75f : full;
            const int32_t y = kDeviceY + static_cast<int32_t>(std::lround(6.7f * (kDeviceScale - scale)));
            draw(x, y, colour, std::string(1, kDeviceChars[device]), scale);
        };
        // the pictures are painted when the box opens: not drawn until then (the glyphs' own pictures meanwhile)
        const bool painted = menuClockMs() - g_padBoxSince >= 400;
        for (int side = 0; side < (one ? 1 : 2); ++side)
        {
            const int32_t x = one ? 320 : kSideX[side];
            draw(x, kTitleY, kYellow, side == 0 ? "Player 1" : "Player 2", 0.75f);
            // the row: every device the player may choose (all white: a dimmed one read as not available; the user,
            // 2026-12-18), or the one chosen; narrower and smaller in a side of two players when many
            const int count = g_boxRowCount[side];
            const int32_t step_ = one ? 76 : std::min<int32_t>(64, count > 1 ? 150 / (count - 1) : 64);
            const float scale = one ? kDeviceScale : std::min(kDeviceScale, 0.073f * float(step_));
            for (int i = 0; i < count && painted; ++i)
            {
                const int device = g_boxRow[side][i];
                if (deviceFile(device).empty())
                    continue;
                drawDevice(x + (2 * i - (count - 1)) * step_ / 2, device, device == kDeviceNone ? 0x40u : 0x80u, scale);
            }
            // the state: its button cycling through the devices' kinds while the player is asked; a player not asked
            // keeps his controller
            const bool kept = side < g_padAssignFrom || side > g_padAssignTo;
            const bool asked = !kept && side == step;
            const bool chosen = kept || side < step;
            char state[40];
            if (chosen)
                std::snprintf(state, sizeof(state), count > 0 && g_boxRow[side][0] == kDeviceNone ? "No controller" : "Ready");
            else if (asked && count > 0 && g_boxRow[side][0] != kDeviceNone)
            {
                // a key without a keycap picture (the numpad's 4, the decimal point) written out
                const std::string key = g_boxCurrent[side] == kDeviceKeyboard ? boxKeyText(side) : std::string();
                if (key.empty())
                    std::snprintf(state, sizeof(state), "Press %c to confirm", boxCrossChar(side, g_boxCurrent[side]));
                else
                    std::snprintf(state, sizeof(state), "Press %s to confirm", key.c_str());
            }
            else if (asked)
                std::snprintf(state, sizeof(state), "Connect a controller");
            else
                std::snprintf(state, sizeof(state), "Waiting");
            if (painted)
                draw(x, kStateY, 0x60u, state, 0.75f);
        }
    }

    void installSaveBackdrop(PS2Runtime &runtime)
    {
        const char *keep = std::getenv("MKSM_SAVE_BACKDROP");
        if (keep && std::strcmp(keep, "0") == 0)
            return;
        if (installGuestHook(runtime, g_cardWriteHook, cardWriteBefore, cardWriteAfter))
        {
            installGuestHook(runtime, g_frameRendererHook, frameRendererBefore, frameRendererAfter);
            installGuestHook(runtime, g_screenClipHook, drawSaveBackdrop, padBoxSides);
            installGuestHook(runtime, g_padBoxHook, padBoxBefore, padBoxAfter);
            g_padSidesText = runtime.guestMalloc(8u * 64u, 16u);
        }
    }

    void screenRenderBefore(uint8_t *rdram, R5900Context *ctx)
    {
        markMenuOpen("screen");
        if ((getRegU32(ctx, 4) & 0x1FFFFFFFu) == kConfirmDialog && g_quitDialog && g_mainDialogTitle != 0u)
            if (const uint32_t entry = textEntry(rdram, kTextDialogTitle))
            {
                g_quitDialogRendered = true;
                g_quitTitleSaved = readU32(rdram, entry);
                writeU32(rdram, entry, g_mainDialogTitle); // Quit Game's or Survival Mode's box, for this draw only
            }
        g_renderingContinueBox = (getRegU32(ctx, 4) & 0x1FFFFFFFu) == kConfirmDialog && g_continueDialog;
        mainRenderBegin(rdram, ctx, getRegU32(ctx, 4) & 0x1FFFFFFFu);
        g_renderingOptions = g_fePc && (getRegU32(ctx, 4) & 0x1FFFFFFFu) == kOptionsScreen;
        if (!g_renderingOptions)
            return;
        for (FeBox &box : g_feBoxes)
            box.seen = false;
        if (g_traceLabels)
        {
            // one dump of every shape of each page, two seconds after it is reached
            const uint32_t page = optionsPage(rdram);
            static uint32_t current = 0xFFFFFFFFu;
            static std::set<uint32_t> dumped;
            if (page != current)
                current = page, g_feDumpFrames = 0;
            const uint32_t key = page | (g_fePcPage ? 0x100u : 0u);
            static const bool everyFrame = [] { const char *t = std::getenv("MKSM_TRACE_LABELS"); return t && std::atoi(t) >= 2; }();
            g_feDumping = (++g_feDumpFrames == 120u && dumped.insert(key).second) || everyFrame;
            if (everyFrame)
                std::fprintf(stderr, "[mksm-labels] frame %u page %u pc %d%d%d cursor %zu\n", g_feDumpFrames, page,
                             g_fePcRow, g_fePcPage, g_fePcClosing, g_fePcCursor);
            g_feDumpPage = key;
        }
    }

    void drawPcPageFooter(uint8_t *rdram, R5900Context *ctx);

    void screenRenderAfter(uint8_t *rdram, R5900Context *ctx)
    {
        if (g_renderingContinueBox)
        {
            g_renderingContinueBox = false;
            drawContinueDetails(rdram, ctx);
        }
        if (g_quitTitleSaved != 0u)
        {
            if (const uint32_t entry = textEntry(rdram, kTextDialogTitle))
                writeU32(rdram, entry, g_quitTitleSaved);
            g_quitTitleSaved = 0u;
        }
        mainRenderEnd(rdram, ctx);
        if (!g_renderingOptions)
            return;
        g_renderingOptions = false;
        g_feDumping = false;
        const uint32_t page = optionsPage(rdram);
        if (page != kOptionsTopPage && page != kOptionsGameplayPage)
            g_fePcRow = g_fePcPage = g_fePcClosing = false;
        FeBox box;
        // the PC Settings row, with the top page's rows (also while they come and go)
        const unsigned topAlpha = feAlpha({kFeBrightness, kFeAudio, kFeGameplay}, g_feBoxes);
        g_fePcRowLevel = g_fePcRow ? std::min(1.0f, g_fePcRowLevel + kFeLevelStep) : 0.0f;
        if (g_fePc && topAlpha != 0u && g_portTextBase != 0u && g_feBoxes[kFeGameplay].seen && fePcRowBox(-1, box))
            drawLabelText(rdram, ctx, gameText(rdram, g_portTextBase + kPortLabelPcSettings), box.left, box.top,
                          box.height, false,
                          std::max(feRowAlpha(g_fePcRowLevel, feFade({kFeBrightness, kFeAudio, kFeGameplay}, g_feBoxes)),
                                   1u));
        // the page's rows, from the Gameplay page's
        const unsigned pageAlpha = feAlpha({kFeRounds, kFeTime, kFeCamera}, g_feBoxes);
        if (g_fePcClosing && !g_feBoxes[kFeRounds].seen && !g_feBoxes[kFeTime].seen && !g_feBoxes[kFeCamera].seen)
            g_fePcClosing = false; // the close animation is over
        if (((g_fePcPage && page == kOptionsGameplayPage) || g_fePcClosing) && pageAlpha != 0u)
        {
            const size_t visible = std::min(kPageRows, g_pcRows.size());
            const float fade = feFade({kFeRounds, kFeTime, kFeCamera}, g_feBoxes);
            const unsigned scale = std::min(feRowAlpha(1.0f, fade), 127u);
            g_fePageLevels.resize(g_pcRows.size(), 0.0f);
            for (size_t i = 0; i < g_fePageLevels.size(); ++i)
                g_fePageLevels[i] = i == g_fePcCursor ? std::min(1.0f, g_fePageLevels[i] + kFeLevelStep) : 0.0f;
            for (size_t slot = 0; slot < visible; ++slot)
            {
                const size_t i = g_fePcFirst + slot;
                if (i >= g_pcRows.size() || !fePcRowBox(static_cast<int>(slot), box))
                    break;
                const float level = g_fePageLevels[i];
                drawLabelText(rdram, ctx, gameText(rdram, g_portTextBase + g_pcRows[i].label), box.left, box.top,
                              box.height, false, std::max(feRowAlpha(level, fade), 1u));
                // as the Gameplay page's values (0x135F88): grey 0x7F selected, 0x50 the others, scale 0.9, centred
                // in the row's value box (x 0x184 without one), 8.5 pixels below the row's top
                const FeValueBox &valueBox = g_feValueBoxes[std::min<size_t>(slot, 2u)];
                const float centre = valueBox.seen ? (valueBox.left + valueBox.right) * 0.5f : 388.0f;
                const uint32_t string = labelString(rdram, pcValueText(rdram, g_pcRows[i]));
                const uint32_t grey = static_cast<uint32_t>((0x50 + (0x7F - 0x50) * level) * scale / 127.0f);
                if (string != 0u && grey != 0u)
                {
                    // a value wider than its box ("On (next start)") is scaled down to fit, on the same baseline
                    float valueScale = 0.9f;
                    if (valueBox.seen)
                    {
                        const float room = valueBox.right - valueBox.left - 8.0f;
                        const float width = static_cast<float>(static_cast<int32_t>(callGameFunctionF(
                                                rdram, ctx, g_displayRuntime, kFontMeasure, {string, kFontFlags}))) *
                                            valueScale;
                        if (room > 0.0f && width > room)
                            valueScale *= room / width;
                    }
                    callGameFunctionF(rdram, ctx, g_displayRuntime, kFontDraw,
                                      {static_cast<uint32_t>(std::lround(centre)),
                                       static_cast<uint32_t>(std::lround(box.top + 8.5f + (0.9f - valueScale) * 12.0f)),
                                       grey, kFontFlags, string},
                                      valueScale, valueScale);
                }
            }
            // the rows above and below the window: the font's up and down arrows ("{" and "}") by the labels
            FeBox top, bottom;
            const uint32_t arrowGrey = 0x60u * scale / 127u;
            if (arrowGrey != 0u && fePcRowBox(0, top) && fePcRowBox(static_cast<int>(visible) - 1, bottom))
            {
                const float step = visible > 1u ? (bottom.top - top.top) / (visible - 1u) : 28.0f;
                const float x = top.left + 24.0f;
                if (g_fePcFirst > 0u)
                    if (const uint32_t up = labelString(rdram, "{"))
                        callGameFunctionF(rdram, ctx, g_displayRuntime, kFontDraw,
                                          {static_cast<uint32_t>(std::lround(x)),
                                           static_cast<uint32_t>(std::lround(top.top - step * 0.45f)), arrowGrey,
                                           kFontFlags, up},
                                          0.7f, 0.7f);
                if (g_fePcFirst + visible < g_pcRows.size())
                    if (const uint32_t down = labelString(rdram, "}"))
                        callGameFunctionF(rdram, ctx, g_displayRuntime, kFontDraw,
                                          {static_cast<uint32_t>(std::lround(x)),
                                           static_cast<uint32_t>(std::lround(bottom.top + step * 1.15f)), arrowGrey,
                                           kFontFlags, down},
                                          0.7f, 0.7f);
            }
            drawPcPageFooter(rdram, ctx);
        }
        std::memcpy(g_feLast, g_feBoxes, sizeof(g_feLast));
    }

    // The page's footer: the game's own of its Audio and Gameplay pages (0x135C68, called by the Options overlay
    // 0x135F88, which is skipped on the PC page): "~ Cancel", "* Default" and "= Accept", at the language's places
    constexpr uint32_t kOptionsFooter = 0x00135C68u;
    void drawPcPageFooter(uint8_t *rdram, R5900Context *ctx)
    {
        callGameFunction(rdram, ctx, g_displayRuntime, kOptionsFooter, {});
    }

    // The Options overlay draws nothing while the PC page is open (the Gameplay page's values and footer)
    void optionsOverlayWrapper(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (ctx->pc == g_optionsOverlayHook.address && (g_fePcPage || g_fePcClosing))
        {
            ctx->pc = getRegU32(ctx, 31);
            return;
        }
        g_optionsOverlayHook.original(rdram, ctx, runtime);
    }

    void feSetPad(uint8_t *rdram, uint32_t repeat, uint32_t pressed)
    {
        if (!g_fePadSwapped)
        {
            g_fePadSaved[0] = readU32(rdram, g_fePadAddress[0]);
            g_fePadSaved[1] = readU32(rdram, g_fePadAddress[1]);
            g_fePadSwapped = true;
        }
        writeU32(rdram, g_fePadAddress[0], repeat);
        writeU32(rdram, g_fePadAddress[1], pressed);
    }

    void closePcPage(uint8_t *rdram, R5900Context *ctx, bool keep)
    {
        if (keep)
            acceptPcRows();
        else
            revertPcRows();
        playMenuSound(rdram, ctx, keep ? kSoundAccept : kSoundBack);
        playOptionsState(rdram, ctx, kStateCloseGameplay); // the clip's close animation, back to the top page
        writeU32(rdram, kOptionsScreen + 0x34u, 2u);       // the game's cursor on Gameplay, as its own close leaves it
        g_fePcPage = false;
        g_fePcClosing = true;
        g_fePcRow = true;
        g_feHighlight = 2u;
        g_fePcRowLevel = 1.0f;
    }

    void optionsUpdateBefore(uint8_t *rdram, R5900Context *ctx)
    {
        const uint32_t self = getRegU32(ctx, 4) & 0x1FFFFFFFu;
        g_fePadAddress[0] = getRegU32(ctx, 5) & 0x1FFFFFFFu;
        g_fePadAddress[1] = getRegU32(ctx, 6) & 0x1FFFFFFFu;
        g_fePadSwapped = false;
        if (self != kOptionsScreen || g_fePadAddress[0] >= PS2_RAM_SIZE || g_fePadAddress[1] >= PS2_RAM_SIZE)
            return;
        const uint32_t page = optionsPage(rdram);
        if (page == kOptionsAudioPage || page == kOptionsGameplayPage)
            g_feSettingsPageAt = PSPadBackend::clockMs();
        if (g_pcRows.empty() ||
            (page != kOptionsTopPage && !((g_fePcPage || g_fePcClosing) && page == kOptionsGameplayPage)))
        {
            g_fePcRow = g_fePcPage = g_fePcClosing = false;
            return;
        }
        if (g_fePcClosing && page == kOptionsGameplayPage)
        {
            feSetPad(rdram, 0u, 0u); // the close animation is starting
            return;
        }
        const uint32_t repeat = readU32(rdram, g_fePadAddress[0]);
        const uint32_t pressed = readU32(rdram, g_fePadAddress[1]);
        const uint32_t cursor = readU32(rdram, self + 0x34u);
        if (g_fePcPage)
        {
            feSetPad(rdram, 0u, 0u);
            const size_t count = g_pcRows.size();
            if (repeat & (kPadUp | kPadDown))
            {
                g_fePcCursor = (repeat & kPadDown) ? (g_fePcCursor + 1u) % count : (g_fePcCursor + count - 1u) % count;
                const size_t visible = std::min(kPageRows, count);
                if (g_fePcCursor < g_fePcFirst)
                    g_fePcFirst = g_fePcCursor;
                else if (g_fePcCursor >= g_fePcFirst + visible)
                    g_fePcFirst = g_fePcCursor + 1u - visible;
                playMenuSound(rdram, ctx, kSoundMove);
                const uint32_t highlight = static_cast<uint32_t>(std::min<size_t>(g_fePcCursor - g_fePcFirst, 2u));
                // the clip's own highlight of the first three window rows, played again for the fourth (and when
                // the window scrolls): its streak and sparkle animate on the row the star is moved to
                g_fePageHighlight = highlight;
                playOptionsState(rdram, ctx, kStateGameplayRow + highlight);
            }
            else if (repeat & (kPadLeft | kPadRight))
            {
                stepPcRow(g_pcRows[std::min(g_fePcCursor, count - 1u)], (repeat & kPadRight) != 0u);
                playMenuSound(rdram, ctx, kSoundMove);
            }
            else if (pressed & kPadCross)
                closePcPage(rdram, ctx, true);
            else if (pressed & kPadTriangle)
                closePcPage(rdram, ctx, false);
            else if (pressed & kPadSquare)
            {
                if (defaultPcRows())
                    playMenuSound(rdram, ctx, kSoundMove);
            }
        }
        else if (g_fePcRow)
        {
            if (repeat & kPadUp)
            {
                g_fePcRow = false; // the game's Up from Brightness wraps to Gameplay
                writeU32(rdram, self + 0x34u, 0u);
                feSetPad(rdram, kPadUp, 0u);
            }
            else if (repeat & kPadDown)
            {
                g_fePcRow = false; // the game's Down from Gameplay wraps to Brightness
                writeU32(rdram, self + 0x34u, 2u);
                feSetPad(rdram, kPadDown, 0u);
            }
            else if (pressed & kPadTriangle)
                g_fePcRow = false; // the game leaves Options
            else if (pressed & kPadCross)
            {
                // the game's Cross on Gameplay opens its page, with the clip's animation and sound
                writeU32(rdram, self + 0x34u, 2u);
                feSetPad(rdram, 0u, kPadCross);
                g_fePcPage = true;
                g_fePcCursor = 0u;
                g_fePcFirst = 0u;
                g_fePageHighlight = 0u;
                g_fePageLevels.assign(g_pcRows.size(), 0.0f);
                for (FeValueBox &valueBox : g_feValueBoxes)
                    valueBox.seen = false;
            }
            else
                feSetPad(rdram, 0u, 0u);
        }
        else if (((repeat & kPadDown) && cursor == 2u) || ((repeat & kPadUp) && cursor == 0u))
        {
            g_fePcRow = true;
            g_feHighlight = cursor;
            feSetPad(rdram, 0u, 0u);
            playMenuSound(rdram, ctx, kSoundMove);
            // the clip's highlight of that row played again: its streak and sparkle animate on the PC row
            playOptionsState(rdram, ctx, kTopHighlightStates[std::min(cursor, 2u)]);
        }
    }

    void optionsUpdateAfter(uint8_t *rdram, R5900Context *)
    {
        if (g_fePadSwapped)
        {
            writeU32(rdram, g_fePadAddress[0], g_fePadSaved[0]);
            writeU32(rdram, g_fePadAddress[1], g_fePadSaved[1]);
            g_fePadSwapped = false;
        }
    }

    // Continue on the main menu (the user's request, docs/QOL.md section 4; docs/research/2026-12-10-main-menu-continue.md).
    // The main menu (screen 0x5CA578, update 0x135528, row at +0x34: Single Player, Ko-op, Versus Mode, Load Game,
    // Options, Kontent) gets a first row "Continue" (game text 420, the pause menu's word): the six rows, the star,
    // its streak and the curl move down one row step, the side bar's lower half with them (as on the Options page),
    // and Continue is drawn where Single Player was, following that row's animations. It is greyed out when no saved
    // game can be continued (as the game greys Load Game without save data) and the cursor then passes it by.
    // Up from Single Player and Down from Kontent reach it; while it has the cursor the game's update sees no input and
    // its own cursor stays on Single Player (drawn as an idle row). Cross gives the game a Cross on its Load Game row,
    // which reads the card, rebuilds its unlock lists and asks for the Load Game screen (0x377FD8(this, 0x5CA388, 2));
    // right after the update that request becomes the front end's exit with the load callback 0x130470 (what
    // 0x377FF0(screen, 0x130470) does from the Load Game dialog's Yes), with the slot's row at 0x5CA3BC and port 0 at
    // 0x5CA3F4. The slot is the last one loaded (0x1DAA18, slot in a1) or saved (0x1D2618, slot in a1 or -1 for the
    // first free), kept in continue.txt beside settings.ini; without it, the used one-player slot with the most play
    // time (+0, in frames). A Ko-op slot asks player 2 to press Start first, over the main menu (continueLaunch). MKSM_CONTINUE=0
    // leaves the main menu as it is.
    constexpr uint32_t kLoadGameRow = 0x005CA3BCu, kLoadGamePort = 0x005CA3F4u;
    constexpr uint32_t kLoadCallback = 0x00130470u;
    constexpr uint32_t kTextContinue = 420u;
    constexpr uint32_t kMainRows = 6u;
    constexpr uint32_t kSaveSlotCoopOffset = 0x88u;
    constexpr uint32_t kSaveSlotMapOffset = 0xC8u;      // the map the saved game is in
    constexpr uint32_t kSaveSlotPlayerOffset = 0xCCu;   // the character (game text kCharacterNames + it)
    constexpr uint32_t kSaveSlotPlayer2Offset = 0xD0u;  // Ko-op's second character (the list's "KL-LK", 0x12EC00)
    constexpr uint32_t kSaveSlotProgressOffset = 0xDCu; // percent
    constexpr uint32_t kCharacterNames = 0x67Cu;        // 0x1E7130, as the Load Game list names a saved game's player
    GuestHook g_mainUpdateHook{0x00135528u, 0x00135C68u, 0x27BDFF40u, "the main menu update", nullptr, 0u};
    GuestHook g_slotLoadHook{0x001DAA18u, 0x001DAAF0u, 0x27BDFFC0u, "the saved game load", nullptr, 0u};
    GuestHook g_slotSaveHook{0x001D2618u, 0x001D2B20u, 0x27BDFF00u, "the game save", nullptr, 0u};
    bool g_mmOn = false;            // the Continue row is installed
    bool g_renderingMain = false;   // the main menu screen is being rendered
    uint32_t g_lastScreen = 0;      // the screen rendered last (the star's sparkle is drawn after it)
    bool g_mmOnContinue = false;    // Continue has the cursor
    bool g_mmOnQuit = false;        // Quit Game (a last row under Kontent) has it
    bool g_mmQuitAsking = false;    // Cross on Quit Game: its dialog opens after this update
    bool g_mmBackOnQuit = false;    // the main menu comes back from that dialog: the cursor on Quit Game again
    bool g_mmFromChild = false;     // the main menu went forward to one of its screens (it keeps its cursor on return)
    float g_mmQuitLevel = 0.0f;     // its highlight
    bool g_mmEnabled = false;       // a saved game can be continued
    bool g_mmLaunching = false;     // Continue starts after this update
    bool g_mmContinueAsking = false; // Cross on Continue: its box opens after this update
    bool g_mmClosing = false;       // the menu closes for Continue
    bool g_mmSurvivalClosing = false; // the menu closes for Survival's character select (Load Game's select animation)
    bool g_mmLoadEnabled = true;    // a slot is used: Load Game can be chosen (greyed and skipped otherwise)
    uint32_t g_mmPlayer = 0;        // the saved game Continue loads: its character and progress
    bool g_mmCoop = false;          // a Ko-op saved game, its second character
    uint32_t g_mmPlayer2 = 0;
    // a Ko-op saved game's two characters by their initials, as the Load Game list names it ("KL-LK")
    std::string coopInitials(uint8_t *rdram)
    {
        auto initials = [&](uint32_t character) {
            std::string out;
            bool start = true;
            for (const char c : gameText(rdram, kCharacterNames + character))
            {
                if (c == ' ' || c == '-')
                    start = true;
                else if (start)
                {
                    out += c;
                    start = false;
                }
            }
            return out;
        };
        return initials(g_mmPlayer) + "-" + initials(g_mmPlayer2);
    }
    // Survival Mode (docs/QOL.md): a row under Versus Mode, the game's rows below it (Load Game, Options, Kontent) and
    // Quit Game one more row step down, greyed and passed by until the save file holds the unlock (the port's bit 383
    // of the unlock block, file offset 4 + 0x2C bit 31: a saved game beat Shao Kahn and opened the Foundry's portal;
    // survival:: below). While it has the cursor the game's cursor stays on Versus Mode (drawn idle) and the clip plays
    // Load Game's highlight, its star moved one step down onto Survival Mode.
    bool g_survivalRowOn = false;   // set by survival::install (MKSM_SURVIVAL)
    bool g_mmSurvivalUnlocked = false;
    bool g_mmOnSurvival = false;    // Survival Mode has the cursor
    bool g_mmSurvivalAsking = false; // Cross on it: its dialog opens after this update
    bool g_survivalArmed = false;   // Single Player or Ko-op pressed for Survival: the game's start goes to its arenas
    float g_mmSurvivalLevel = 0.0f; // its highlight
    constexpr uint32_t kSurvivalUnlockFileOffset = 4u + 0x2Cu, kSurvivalUnlockFileBit = 1u << 31;
    bool survivalRow() { return g_mmOn && g_survivalRowOn; }
    // the row steps a game row of the main menu is moved down by: Continue above all, Survival Mode above Load Game
    // the whole column (rows, star, side bar) lifted by half a row step: the longer bar keeps its foot on the picture,
    // its head under the title
    float mainLift(float step) { return g_mmOn ? -0.45f * step : 0.0f; }
    float mainRowShift(int row, float step) { return step + (survivalRow() && row >= 3 ? step : 0.0f) + mainLift(step); }
    float mainExtraSteps() { return survivalRow() ? 3.0f : 2.0f; } // Continue, Quit Game and Survival Mode
    uint32_t g_mmProgress = 0;
    uint32_t g_mmMap = 0xFFFFFFFFu;
    uint32_t g_mmDifficulty = 0;    // the saved game's level (1 Normal, 2 Hard), Immortal with the port's marker
    bool g_mmImmortal = false;
    uint32_t g_mmExperience = 0;
    int g_mmSlot = 0;

    // the game text naming the area of a map, as the Load Game list's Level column does (0x12E528); 0 for none
    uint32_t mapAreaText(uint32_t map)
    {
        struct Range { uint32_t first, count, text; };
        static constexpr Range kRanges[] = {{0x00u, 0x1Fu, 0x172u}, {0x20u, 0x11u, 0x39u}, {0x40u, 0x0Bu, 0x3Bu},
                                            {0x60u, 0x07u, 0x34u},  {0x67u, 0x0Du, 0x175u}, {0x80u, 0x14u, 0x176u},
                                            {0xA0u, 0x09u, 0x38u},  {0xC0u, 0x08u, 0x36u}};
        for (const Range &range : kRanges)
            if (map - range.first < range.count)
                return range.text;
        return 0u;
    }
    float g_mmLevel = 0.0f;         // Continue's highlight, 0 idle to 1
    uint64_t g_mmLastFrame = 0;     // the frame (ps2_frame_counter) of the last main menu update
    bool g_mmUpdated = false;       // the main menu was updated once
    FeBox g_mmBoxes[kMainRows];     // the rows of this render
    FeBox g_mmLast[kMainRows];      // those of the previous one
    uint32_t g_saveUsedBefore = 0;  // the used slots before a save (bit per slot)

    int mainRowOf(const MenuLabel &label)
    {
        if (label.title)
            return -1;
        if (!label.game)
            return label.text == kPortLabelVersus ? 2 : -1;
        switch (label.text)
        {
        case 1436u: return 0;
        case 1437u: return 1;
        case 1438u: return 3;
        case 1439u: return 4;
        case 1440u: return 5;
        default: return -1;
        }
    }

    // the row step and the fade of the six rows (from the previous render, which has them all)
    float mainStep()
    {
        if (!g_mmLast[0].seen || !g_mmLast[1].seen)
            return 0.0f;
        const float step = g_mmLast[1].top - g_mmLast[0].top;
        return step > 10.0f && step < 60.0f ? step : 0.0f;
    }

    float mainFade(const FeBox *boxes)
    {
        unsigned least = 0xFFFFFFFFu;
        for (uint32_t r = 0; r < kMainRows; ++r)
            if (boxes[r].seen)
                least = std::min(least, boxes[r].alpha);
        return least == 0xFFFFFFFFu ? 0.0f : std::min(1.0f, static_cast<float>(least) / kFeIdleAlpha);
    }

    std::filesystem::path continueFilePath()
    {
        return mksm_settings::path().parent_path() / "continue.txt";
    }

    int storedContinueSlot()
    {
        int slot = 0;
        if (FILE *in = _wfopen(continueFilePath().c_str(), L"rb"))
        {
            if (std::fscanf(in, "slot=%d", &slot) != 1)
                slot = 0;
            std::fclose(in);
        }
        return slot >= 1 && slot <= static_cast<int>(kSaveSlotCount) ? slot : 0;
    }

    void storeContinueSlot(int slot)
    {
        if (slot < 1 || slot > static_cast<int>(kSaveSlotCount))
            return;
        if (FILE *out = _wfopen(continueFilePath().c_str(), L"wb"))
        {
            std::fprintf(out, "slot=%d\n", slot);
            std::fclose(out);
        }
    }

    // the slot (1-based) Continue loads from a save file image (header and nine slots), 0 if none
    int pickContinueSlot(const uint8_t *save)
    {
        auto usable = [&](int slot) {
            const uint8_t *record = save + kSaveSlotsOffset + (slot - 1) * kSaveSlotSize;
            return readU32(record, kSaveSlotUsedOffset) == 1u; // Ko-op's too: player 2 is asked to press Start
        };
        const int stored = storedContinueSlot();
        if (stored != 0 && usable(stored))
            return stored;
        int best = 0;
        uint32_t bestTime = 0;
        for (int slot = 1; slot <= static_cast<int>(kSaveSlotCount); ++slot)
            if (usable(slot))
            {
                const uint32_t time = readU32(save + kSaveSlotsOffset + (slot - 1) * kSaveSlotSize, 0u);
                if (best == 0 || time > bestTime)
                    best = slot, bestTime = time;
            }
        return best;
    }

    // whether the save file on disk holds a saved game to continue
    bool continueAvailable()
    {
        const std::filesystem::path path = PS2Runtime::getIoPaths().mcRoot / kSaveDirectoryName / kSaveDirectoryName;
        std::vector<uint8_t> file(kSaveFileSize);
        bool complete = false;
        if (FILE *in = _wfopen(path.c_str(), L"rb"))
        {
            complete = std::fread(file.data(), 1, file.size(), in) == file.size();
            std::fclose(in);
        }
        g_mmLoadEnabled = false;
        g_mmSurvivalUnlocked = complete && (readU32(file.data(), kSurvivalUnlockFileOffset) & kSurvivalUnlockFileBit) != 0u;
        for (uint32_t i = 0; complete && i < kSaveSlotCount; ++i)
            g_mmLoadEnabled |= readU32(file.data() + kSaveSlotsOffset + i * kSaveSlotSize, kSaveSlotUsedOffset) == 1u;
        const int slot = complete ? pickContinueSlot(file.data()) : 0;
        if (slot == 0)
            return false;
        const uint8_t *record = file.data() + kSaveSlotsOffset + (slot - 1) * kSaveSlotSize;
        g_mmPlayer = readU32(record, kSaveSlotPlayerOffset);
        g_mmCoop = readU32(record, kSaveSlotCoopOffset) == 1u;
        g_mmPlayer2 = readU32(record, kSaveSlotPlayer2Offset);
        g_mmProgress = readU32(record, kSaveSlotProgressOffset);
        g_mmMap = readU32(record, kSaveSlotMapOffset);
        g_mmDifficulty = readU32(record, 0xD4u); // the state's level, as a load sets it again (0x130470)
        g_mmImmortal = g_mmDifficulty == 2u && readU32(record, 0x80u) == 0x4C4D4D49u; // "IMML", difficulty::kMarker
        g_mmExperience = readU32(record, 0x4BA4u); // player 1's
        g_mmSlot = slot;
        return true;
    }

    void playScreenState(uint8_t *rdram, R5900Context *ctx, uint32_t screen, uint32_t state)
    {
        const uint32_t player = readU32(rdram, screen + 8u);
        if (g_feStateWord == 0u || player < 0x100000u || player >= 0x2000000u)
            return;
        writeU32(rdram, g_feStateWord, state);
        callGameFunctionF(rdram, ctx, g_displayRuntime, kPlayState, {player, g_feStateWord});
    }

    uint32_t screenPage(uint8_t *rdram, uint32_t screen)
    {
        const uint32_t player = readU32(rdram, screen + 8u);
        return player >= 0x100000u && player < 0x2000000u ? readU32(rdram, player + 0x2E4u) : 0xFFFFFFFFu;
    }

    // the side bar of the main menu: its lower half moves down two row steps (Continue above, Quit Game below), the bar
    // segments stretched between
    void mainSideBar(uint8_t *rdram, const ClipShape &shape, float step)
    {
        const uint32_t crc = shape.crc;
        if ((crc != kSideHook && crc != kSideBar && crc != kSideBottomGem) || !g_mmLast[2].seen || !g_mmLast[3].seen)
            return;
        const float middle = (g_mmLast[2].top + g_mmLast[3].top + g_mmLast[3].height) * 0.5f;
        const bool lower = (shape.top + shape.bottom) * 0.5f > middle;
        float m[6];
        for (int i = 0; i < 6; ++i)
            m[i] = readF32(rdram, kShapeMatrix + i * 4u);
        if (crc == kSideBar)
        {
            const float height = shape.bottom - shape.top;
            const float pivot = lower ? shape.top - height : shape.top;
            const float scale = (2.0f * height + step) / (2.0f * height);
            setShapeWord(rdram, kShapeMatrix + 12u, m[3] * scale);
            setShapeWord(rdram, kShapeMatrix + 16u, m[4] * scale);
            setShapeWord(rdram, kShapeMatrix + 20u, m[5] * scale + (pivot - pivot * scale) * 20.0f);
        }
        else if (crc == kSideBottomGem || lower)
            setShapeWord(rdram, kShapeMatrix + 20u, m[5] + step * 20.0f);
    }

    void drawContinueRow(uint8_t *rdram, R5900Context *ctx);
    void drawQuitRow(uint8_t *rdram, R5900Context *ctx);
    void drawSurvivalRow(uint8_t *rdram, R5900Context *ctx);
    void survivalAsk(uint8_t *rdram, R5900Context *ctx);
    void survivalSessionOver(); // survival:: below

    // a shape of the main menu (or the star's sparkle drawn after it): returns true when the label was drawn here
    bool mainShape(uint8_t *rdram, R5900Context *ctx, const ClipShape &shape, const MenuLabel *known, bool star,
                   bool replace)
    {
        const float step = mainStep();
        // the star, its streak and the curl move with the rows, but stay where the clip puts them for Single Player
        // (the game's row) while Continue has the cursor: that is where Continue is drawn; one more step down from
        // Kontent (the game's row) for Quit Game
        const uint32_t gameCursor = readU32(rdram, kMainMenuScreen + 0x34u);
        const float starDy = g_mmOnContinue ? mainLift(step)
                             : g_mmOnQuit   ? mainExtraSteps() * step + mainLift(step)
                             : g_mmOnSurvival ? step + mainLift(step) // Load Game's highlight, one above Survival Mode
                                              : mainRowShift(static_cast<int>(gameCursor), step);
        const int row = known ? mainRowOf(*known) : -1;
        // while Quit Game's box is up the game draws the main menu's clip under it outside the menu's render
        const bool underBox = g_quitDialog && !g_renderingMain;
        // back from Survival's character select, before its highlight is played again: no star on the clip's own row
        if ((star || shape.crc == kSideMarker) && g_survivalHighlightAgain && (g_renderingMain || underBox ||
                                                                               g_lastScreen == kMainMenuScreen))
            setShapeWord(rdram, kShapeColourMul + 24u, 0.0f);
        if (!g_renderingMain && !underBox)
        {
            // the sparkle clip, after the main menu's render
            // (it follows the game's cursor, on Versus Mode while Survival Mode has it: two steps down from there)
            // (on Single Player or Ko-op while Survival's character select is opening: from that row)
            const float survivalFrom = static_cast<float>(4u - std::min(gameCursor, 2u));
            const float sparkleDy = g_mmOnSurvival ? survivalFrom * step + mainLift(step) : starDy;
            if (star && g_lastScreen == kMainMenuScreen && step != 0.0f && sparkleDy != 0.0f)
                setShapeWord(rdram, kShapeMatrix + 20u, readF32(rdram, kShapeMatrix + 20u) + sparkleDy * 20.0f);
            return false;
        }
        if (row >= 0)
            g_mmBoxes[row] = {true, shape.left, shape.top, shape.bottom - shape.top, shape.alpha};
        if (row == 0 && g_mmClosing)
        {
            // the select animation of row 0, where Continue is: it shows Continue
            if (replace)
            {
                ctx->r[8] = _mm_setzero_si128();
                drawLabelText(rdram, ctx, gameText(rdram, kTextContinue), shape.left, shape.top + mainLift(mainStep()),
                              shape.bottom - shape.top, false, shape.alpha);
            }
            return true;
        }
        if (row == 2 && g_mmOnSurvival && !g_mmSurvivalClosing && step == 0.0f && replace)
        {
            // the way back in, the bar carrying the cursor's label (Versus Mode under Survival Mode's highlight)
            ctx->r[8] = _mm_setzero_si128();
            drawLabelText(rdram, ctx, gameText(rdram, g_portTextBase + kPortLabelSurvivalMode), shape.left, shape.top,
                          shape.bottom - shape.top, false, shape.alpha);
            return true;
        }
        if (row == 3 && g_mmSurvivalClosing && replace)
        {
            // the select animation of Load Game, which Survival Mode borrows: it shows Survival Mode, at its place
            // while the rows are there, then where the clip carries it (the rows gone, nothing is moved)
            ctx->r[8] = _mm_setzero_si128();
            drawLabelText(rdram, ctx, gameText(rdram, g_portTextBase + kPortLabelSurvivalMode), shape.left,
                          shape.top + (step != 0.0f ? step + mainLift(step) : 0.0f), shape.bottom - shape.top, false,
                          shape.alpha);
            if (step != 0.0f && g_mmLast[4].seen) // Load Game itself, fading out as the rows around it
                drawLabelText(rdram, ctx, menuLabelText(rdram, *known), shape.left, shape.top + mainRowShift(row, step),
                              shape.bottom - shape.top, false,
                              g_mmLoadEnabled ? g_mmLast[4].alpha : std::max(1u, g_mmLast[4].alpha * 2u / 5u));
            return true;
        }
        if (step == 0.0f)
            return false;
        mainSideBar(rdram, shape, mainExtraSteps() * step);
        if (shape.crc == kSideHook || shape.crc == kSideBar || shape.crc == kSideBottomGem)
            setShapeWord(rdram, kShapeMatrix + 20u, readF32(rdram, kShapeMatrix + 20u) + mainLift(step) * 20.0f);
        if ((star || shape.crc == kSideMarker) && starDy != 0.0f)
            setShapeWord(rdram, kShapeMatrix + 20u, readF32(rdram, kShapeMatrix + 20u) + starDy * 20.0f);
        if (row < 0)
            return false;
        unsigned alpha = shape.alpha;
        if ((g_mmOnContinue && row == 0) || (g_mmOnQuit && row == 5) || g_mmOnSurvival)
            // the game's row while a PC row has the cursor (Survival Mode: every game row, Load Game's highlight
            // played for it and the clip's own on the way back in): idle
            alpha = std::min(alpha, std::max(feRowAlpha(0.0f, mainFade(g_mmLast)), 1u));
        if (row == 3 && !g_mmLoadEnabled) // Load Game with no saved game: greyed as Continue
            alpha = std::max(1u, std::min(alpha, feRowAlpha(0.0f, mainFade(g_mmLast))) * 2u / 5u);
        if (replace)
        {
            ctx->r[8] = _mm_setzero_si128();
            drawLabelText(rdram, ctx, menuLabelText(rdram, *known), shape.left, shape.top + mainRowShift(row, step),
                          shape.bottom - shape.top, false, alpha);
        }
        else
        {
            setShapeWord(rdram, kShapeMatrix + 20u, readF32(rdram, kShapeMatrix + 20u) + mainRowShift(row, step) * 20.0f);
            if (alpha != shape.alpha && shape.alpha > 0u)
                setShapeWord(rdram, kShapeColourMul + 24u, readF32(rdram, kShapeColourMul + 24u) *
                                                               static_cast<float>(alpha) / static_cast<float>(shape.alpha));
        }
        if (underBox && row == static_cast<int>(kMainRows) - 1)
        {
            // under Quit Game's box: Continue and Quit Game with the rows, before the box is drawn over them
            drawContinueRow(rdram, ctx);
            drawSurvivalRow(rdram, ctx);
            drawQuitRow(rdram, ctx);
        }
        return true;
    }

    // Continue itself, after the main menu's render: where Single Player is drawn by the clip
    void drawContinueRow(uint8_t *rdram, R5900Context *ctx)
    {
        const FeBox &first = g_mmBoxes[0];
        // idle under a box of the main menu (it is see-through), its details in Continue's box itself
        g_mmLevel = g_mmOnContinue && !g_quitDialog ? std::min(1.0f, g_mmLevel + kFeLevelStep) : 0.0f;
        const float fade = mainFade(g_mmBoxes);
        if (!first.seen || fade <= 0.0f || mainStep() == 0.0f || g_mmClosing)
            return;
        unsigned alpha = feRowAlpha(g_mmEnabled ? g_mmLevel : 0.0f, fade);
        if (!g_mmEnabled)
            alpha = std::max(1u, alpha * 2u / 5u); // greyed out
        const std::string label = gameText(rdram, kTextContinue);
        drawLabelText(rdram, ctx, label, first.left, first.top + mainLift(mainStep()), first.height, false, alpha);
        if (!g_mmEnabled || !g_mmOnContinue || g_quitDialog || g_mmPlayer > 0x100u || g_mmProgress > 100u)
            return;
        // at the picture's right edge while it has the cursor, as the Load Game list shows the saved game: its
        // character, where it is and its progress, a little smaller than the rows, outlined dark to read over the sky
        std::string name = gameText(rdram, kCharacterNames + g_mmPlayer);
        if (name.empty())
            return;
        if (g_mmCoop && g_mmPlayer2 <= 0x100u)
            name = coopInitials(rdram);
        std::string details = name;
        if (const uint32_t area = mapAreaText(g_mmMap))
            details += "  " + gameText(rdram, area);
        details += "  " + std::to_string(g_mmProgress) + "%";
        const uint32_t string = labelString(rdram, details);
        if (string == 0u)
            return;
        const float small = first.height * 0.85f, ks = small / 60.0f;
        const float width = static_cast<float>(static_cast<int32_t>(callGameFunctionF(
                                rdram, ctx, g_displayRuntime, kFontMeasure, {string, kFontFlags}))) *
                            g_labelScale * ks;
        const float left = 640.0f - 32.0f - 4.5f * ks - width; // 32 px from the right edge
        // on the line of Continue's capitals (8 to 28 px down a 60 px picture)
        const float top = first.top + mainLift(mainStep()) + 28.0f * (first.height / 60.0f - ks);
        const unsigned a = std::min(alpha, 128u);
        for (const auto &offset : {std::pair{-2.0f, 0.0f}, std::pair{2.0f, 0.0f}, std::pair{0.0f, -2.0f},
                                   std::pair{0.0f, 2.0f}, std::pair{2.0f, 2.0f}})
            fontText(rdram, ctx, details, left + 4.5f * ks + offset.first * ks,
                     top + (8.0f + g_labelNudgeY) * ks + offset.second * ks, g_labelScale * ks, 0x000000u, a * 7u / 10u);
        drawLabelText(rdram, ctx, details, left, top, small, false, alpha);
    }

    // Quit Game, after the main menu's render: one row step under Kontent
    void drawQuitRow(uint8_t *rdram, R5900Context *ctx)
    {
        const FeBox &last = g_mmBoxes[kMainRows - 1u];
        g_mmQuitLevel = g_mmOnQuit ? std::min(1.0f, g_mmQuitLevel + kFeLevelStep) : 0.0f;
        const float fade = mainFade(g_mmBoxes);
        const float step = mainStep();
        if (!last.seen || fade <= 0.0f || step == 0.0f || g_mmClosing || g_portTextBase == 0u)
            return;
        drawLabelText(rdram, ctx, gameText(rdram, g_portTextBase + kPortLabelQuitGame), last.left,
                      last.top + mainExtraSteps() * step + mainLift(step),
                      last.height, false, feRowAlpha(g_mmQuitLevel, fade));
    }

    // Survival Mode, after the main menu's render: two row steps under Versus Mode's place in the clip (one for Continue)
    void drawSurvivalRow(uint8_t *rdram, R5900Context *ctx)
    {
        if (!survivalRow())
            return;
        const FeBox &versus = g_mmBoxes[2];
        // idle under the Survival box (the box is see-through: a highlighted row shows in it)
        g_mmSurvivalLevel = g_mmOnSurvival && !g_quitDialog ? std::min(1.0f, g_mmSurvivalLevel + kFeLevelStep) : 0.0f;
        const float fade = mainFade(g_mmBoxes);
        const float step = mainStep();
        if (!versus.seen || fade <= 0.0f || step == 0.0f || g_mmClosing || g_mmSurvivalClosing || g_portTextBase == 0u)
            return;
        unsigned alpha = feRowAlpha(g_mmSurvivalUnlocked ? g_mmSurvivalLevel : 0.0f, fade);
        if (!g_mmSurvivalUnlocked)
            alpha = std::max(1u, alpha * 2u / 5u); // greyed out, as Continue without a saved game
        drawLabelText(rdram, ctx, gameText(rdram, g_portTextBase + kPortLabelSurvivalMode), versus.left,
                      versus.top + 2.0f * step + mainLift(step), versus.height, false, alpha);
    }

    // Player 1's controller in the front end (the user, 2026-12-18): free in the menus (any gamepad pressing takes
    // player 1), held by the one that chose Continue, Single Player, Ko-op, Versus Mode, Survival Mode or Load Game
    // until the main menu takes input again with no box up (roomTraceLoop: PSPadBackend::setPlayer1Lock)
    std::atomic<bool> g_feLock{false};
    uint64_t g_feLockFrame = 0;

    void mainUpdateBefore(uint8_t *rdram, R5900Context *ctx)
    {
        if (!g_mmOn)
            return;
        const uint32_t self = getRegU32(ctx, 4) & 0x1FFFFFFFu;
        g_fePadAddress[0] = getRegU32(ctx, 5) & 0x1FFFFFFFu;
        g_fePadAddress[1] = getRegU32(ctx, 6) & 0x1FFFFFFFu;
        g_fePadSwapped = false;
        if (self != kMainMenuScreen || g_fePadAddress[0] >= PS2_RAM_SIZE || g_fePadAddress[1] >= PS2_RAM_SIZE)
            return;
        // back on the main menu after another screen (or at the first update): look at the save file again. Counted
        // in the frames the game showed, not in time: a stall of the window (a picture loading) is not a new menu, and
        // the cursor stays where the player moved it.
        const uint64_t frame = ps2_frame_counter::state().frames.load(std::memory_order_relaxed);
        if (!g_mmUpdated || frame - g_mmLastFrame > 15u)
        {
            g_mmEnabled = continueAvailable();
            const bool backDrawn = g_mmSurvivalBackDrawn && g_mmSurvivalUnlocked; // already on Survival Mode
            g_mmOnContinue = false;
            g_mmOnSurvival = backDrawn;
            g_mmOnQuit = g_mmBackOnQuit;
            g_mmClosing = false;
            g_mmSurvivalClosing = false;
            const bool launching = g_survivalLaunching; // leaving for Survival's character select
            g_survivalLaunching = false;
            if (!launching)
            {
                g_survivalArmed = false; // back on the main menu (the character select left, a session over)
                g_survivalSelect = false;
                survivalSessionOver();
            }
            // a fresh main menu (the boot, the title screen, the end of a game) starts on Continue; back from one of its
            // own screens it keeps the row it left
            if (!launching && !backDrawn && !g_mmOnQuit && g_mmEnabled && (!g_mmFromChild || g_mmBackOnContinue))
            {
                g_mmOnContinue = true;
                g_mmLevel = 1.0f;
                if (readU32(rdram, self + 0x34u) != 0u)
                {
                    writeU32(rdram, self + 0x34u, 0u);
                    g_mainHighlightAgain = true;
                }
            }
            if (!launching && !backDrawn && (g_mmBackOnSurvival || g_mmReturnToSurvival) && g_mmSurvivalUnlocked)
            {
                g_mmOnContinue = false; // back from its dialog without a choice: on Survival Mode again
                g_mmOnSurvival = true;
                g_mmSurvivalLevel = 1.0f;
                writeU32(rdram, self + 0x34u, 2u);
                g_mainHighlightAgain = false;
                playScreenState(rdram, ctx, self, 4u);
            }
            g_mmBackOnQuit = false;
            g_mmBackOnContinue = false;
            g_mmBackOnSurvival = false;
            if (!launching)
                g_mmReturnToSurvival = false;
            g_mmFromChild = false;
        }
        g_mmLastFrame = frame;
        g_mmUpdated = true;
        g_survivalLaunching = false; // it covers the next update only (the main menu also updates under the box)
        g_mmSurvivalBackDrawn = false;
        const uint32_t page = screenPage(rdram, self);
        if (page != 0u && page != 2u)
            return; // the game reads no input during its select and leave animations
        if (g_continueConfirmed)
        {
            g_continueConfirmed = false; // Yes in Continue's box: Continue starts now (the menu is back and takes input)
            if (g_mmEnabled && g_mmOnContinue)
            {
                feSetPad(rdram, 0u, 0u);
                g_mmLaunching = true;
            }
        }
        if (g_mmOnContinue && !g_mmEnabled)
            g_mmOnContinue = false;
        if (g_mmOnSurvival && !g_mmSurvivalUnlocked)
            g_mmOnSurvival = false;
        if (!g_mmLoadEnabled && !g_mmOnSurvival && readU32(rdram, self + 0x34u) == 3u)
        {
            writeU32(rdram, self + 0x34u, 0u); // on Load Game with nothing to load: Single Player
            g_mainHighlightAgain = true;
        }
        if (g_survivalHighlightAgain)
        {
            g_survivalHighlightAgain = false;
            g_mainHighlightAgain = false;
            if (g_mmOnSurvival)
                playScreenState(rdram, ctx, self, 4u);
        }
        if (g_mainHighlightAgain)
        {
            // the clip came back with the highlight where the cursor was: on the cursor's row now
            g_mainHighlightAgain = false;
            playScreenState(rdram, ctx, self, readU32(rdram, self + 0x34u) + 1u);
        }
        const uint32_t repeat = readU32(rdram, g_fePadAddress[0]);
        const uint32_t pressed = readU32(rdram, g_fePadAddress[1]);
        const uint32_t cursor = readU32(rdram, self + 0x34u);
        if (g_coopAsking && frame - g_dialogInputFrame.load() > 5u)
            g_coopAsking = false; // Continue's Ko-op question closed
        if ((pressed & kPadCross) && (g_mmOnContinue || g_mmOnSurvival || (!g_mmOnQuit && cursor <= 3u)))
        {
            g_feLock = true; // a game is being started or loaded: player 1 stays on this controller
            g_feLockFrame = frame;
        }
        else if (g_feLock && frame - g_feLockFrame > 30u && frame - g_dialogInputFrame.load() > 5u)
            g_feLock = false; // back on the main menu, no box: the menus are free again
        auto toContinue = [&] {
            g_mmOnContinue = true;
            g_mmOnQuit = false;
            g_mmOnSurvival = false;
            g_mmLevel = 0.0f;
            writeU32(rdram, self + 0x34u, 0u);
            feSetPad(rdram, 0u, 0u);
            playMenuSound(rdram, ctx, kSoundMove);
            playScreenState(rdram, ctx, self, 1u); // the clip's highlight of Single Player, its star moved to Continue
        };
        auto toQuit = [&] {
            g_mmOnQuit = true;
            g_mmOnContinue = false;
            g_mmOnSurvival = false;
            g_mmQuitLevel = 0.0f;
            writeU32(rdram, self + 0x34u, kMainRows - 1u);
            feSetPad(rdram, 0u, 0u);
            playMenuSound(rdram, ctx, kSoundMove);
            playScreenState(rdram, ctx, self, kMainRows); // the clip's highlight of Kontent, its star moved to Quit Game
        };
        auto toSurvival = [&] {
            g_mmOnSurvival = true;
            g_mmOnContinue = false;
            g_mmOnQuit = false;
            g_mmSurvivalLevel = 0.0f;
            writeU32(rdram, self + 0x34u, 2u); // the game's cursor on Versus Mode
            feSetPad(rdram, 0u, 0u);
            playMenuSound(rdram, ctx, kSoundMove);
            playScreenState(rdram, ctx, self, 4u); // the clip's highlight of Load Game, its star moved to Survival Mode
        };
        if (g_mmOnSurvival)
        {
            if (repeat & kPadUp)
            {
                g_mmOnSurvival = false; // the game's cursor is already on Versus Mode
                feSetPad(rdram, 0u, 0u);
                playMenuSound(rdram, ctx, kSoundMove);
                playScreenState(rdram, ctx, self, 3u); // Versus Mode's highlight
            }
            else if (repeat & kPadDown)
            {
                g_mmOnSurvival = false;
                const uint32_t next = g_mmLoadEnabled ? 3u : 4u; // Load Game, or Options past a greyed Load Game
                writeU32(rdram, self + 0x34u, next);
                feSetPad(rdram, 0u, 0u);
                playMenuSound(rdram, ctx, kSoundMove);
                playScreenState(rdram, ctx, self, next + 1u);
            }
            else if (pressed & kPadCross)
            {
                feSetPad(rdram, 0u, 0u); // the game sees no input this update; the dialog opens after it
                g_mmSurvivalAsking = true;
            }
            else
                feSetPad(rdram, 0u, 0u);
        }
        else if (survivalRow() && g_mmSurvivalUnlocked && !g_mmOnQuit && !g_mmOnContinue &&
                 (((repeat & kPadDown) && cursor == 2u) ||
                  ((repeat & kPadUp) && (cursor == 3u || (cursor == 4u && !g_mmLoadEnabled)))))
            toSurvival();
        else if (g_mmOnQuit)
        {
            if (repeat & kPadUp)
            {
                g_mmOnQuit = false; // the game's cursor is already on Kontent
                feSetPad(rdram, 0u, 0u);
                playMenuSound(rdram, ctx, kSoundMove);
                playScreenState(rdram, ctx, self, kMainRows);
            }
            else if (repeat & kPadDown)
            {
                if (g_mmEnabled)
                    toContinue();
                else
                {
                    g_mmOnQuit = false; // the game's Down from Kontent wraps to Single Player
                    feSetPad(rdram, kPadDown, 0u);
                }
            }
            else if (pressed & kPadCross)
            {
                feSetPad(rdram, 0u, 0u); // the game sees no input this update; the dialog opens after it
                g_mmQuitAsking = true;
            }
            else
                feSetPad(rdram, 0u, 0u);
        }
        else if (g_mmOnContinue)
        {
            if (repeat & kPadDown)
            {
                g_mmOnContinue = false; // the game's cursor is already on Single Player
                feSetPad(rdram, 0u, 0u);
                playMenuSound(rdram, ctx, kSoundMove);
                playScreenState(rdram, ctx, self, 1u); // Single Player's highlight
            }
            else if (repeat & kPadUp)
                toQuit();
            else if (pressed & kPadCross)
            {
                // the game sees no input this update; Continue starts after it (the cursor stays on row 0)
                feSetPad(rdram, 0u, 0u);
                g_mmContinueAsking = true; // its box first
            }
            else
                feSetPad(rdram, 0u, 0u);
        }
        else if (!g_mmLoadEnabled && (((repeat & kPadDown) && cursor == 2u) || ((repeat & kPadUp) && cursor == 4u)))
            writeU32(rdram, self + 0x34u, 3u); // the game's step then goes past Load Game
        else if ((repeat & kPadDown) && cursor == kMainRows - 1u)
            toQuit();
        else if ((repeat & kPadUp) && cursor == 0u)
        {
            if (g_mmEnabled)
                toContinue();
            else
                toQuit();
        }
    }

    // Continue: what the game's Cross does on Load Game (the Cross prologue at 0x135828, then the row at 0x135A34:
    // the card read, the unlock lists, the select animation, the Load background and its sound), without moving the
    // cursor to Load Game nor opening its screen: the front end ends and loads the slot (0x377FF0(self, 0x130470))
    void continueLaunch(uint8_t *rdram, R5900Context *ctx)
    {
        PS2Runtime *runtime = g_displayRuntime;
        auto call = [&](uint32_t address, std::initializer_list<uint32_t> arguments) {
            return callGameFunctionF(rdram, ctx, runtime, address, arguments);
        };
        const uint32_t self = kMainMenuScreen;
        call(0x0012ADD0u, {});            // stops the error sound
        call(0x00374D40u, {0x005C2520u});
        writeU32(rdram, 0x004AEF00u, 0u);
        playMenuSound(rdram, ctx, kSoundAccept);
        call(0x001A72E8u, {});            // the card read
        const uint32_t read = call(0x001A7B78u, {});
        writeU32(rdram, 0x004AFE8Cu, read);
        const uint32_t buffer = readU32(rdram, kSaveBufferPointer) & 0x1FFFFFFFu;
        const bool bufferOk = buffer != 0u && buffer + kSaveFileSize <= PS2_RAM_SIZE;
        if (read != 1u || !bufferOk)
        {
            call(0x001A7408u, {call(0x001A72D8u, {})});
            call(0x0012ACB0u, {});        // the error sound
            std::fprintf(stderr, "[mksm] Continue: the card read failed, the main menu stays\n");
            return;
        }
        const int slot = pickContinueSlot(rdram + buffer);
        if (slot == 0)
        {
            g_mmEnabled = false;
            g_mmOnContinue = false;
            playScreenState(rdram, ctx, self, 1u);
            std::fprintf(stderr, "[mksm] Continue: no saved game to continue\n");
            return;
        }
        call(0x0013AB20u, {});            // the unlock lists
        call(0x0013ABF0u, {});
        call(0x0013ACC8u, {});
        call(0x0013AD88u, {});
        const bool coop = readU32(rdram + buffer + kSaveSlotsOffset + (slot - 1) * kSaveSlotSize, kSaveSlotCoopOffset) == 1u;
        const bool coopConfirmed = std::exchange(g_coopConfirmed, false);
        if (coop && !coopConfirmed)
        {
            // a Ko-op saved game: the dialog of Load Game's Cross on it (0x12F728), "Player 2 Press START button to
            // Confirm" (0x131498, mode 6), over the main menu; player 2's Start brings its No/Yes, whose Yes loads the
            // slot (0x377FF0(dialog, 0x130470)) and whose No goes back to the main menu
            writeU32(rdram, kLoadGameRow, static_cast<uint32_t>(slot - 1));
            writeU32(rdram, kConfirmDialog + 0x2Cu, 0u); // player 1's port
            writeU32(rdram, self + kScreenEntryDelay, 0xFFFFFFFFu);
            call(0x00377FD8u, {self, kConfirmDialog, 2u});
            call(0x00131498u, {kConfirmDialog});
            g_coopDialog = true;
            g_coopContinue = true;
            g_coopAsking = true;
            g_mmBackOnContinue = true;
            g_quitDialog = true;     // the main menu's rows and Continue's details hidden behind it, as for its box
            g_quitAnswer = false;    // the game answers it
            g_mainDialogTitle = 0u;  // with the game's own titles
            std::fprintf(stderr, "[mksm] Continue: Ko-op saved game %d, player 2 asked to press Start\n", slot);
            return;
        }
        playScreenState(rdram, ctx, self, 7u); // the select animation of row 0, where Continue is
        call(0x00374D40u, {0x005C2520u});
        call(0x0012A9D0u, {0x34u, 0x85u, 0x1Au}); // the Load background
        writeU32(rdram, kLoadGameRow, static_cast<uint32_t>(slot - 1));
        writeU32(rdram, kLoadGamePort, 0u); // player 1's port (a Ko-op game: player 2's at +0x30, from its Start)
        call(0x0012ABA8u, {});            // its sound
        writeU32(rdram, self + 4u, kLoadCallback);
        writeU32(rdram, self + 0x18u, 3u);
        g_mmClosing = true;
        std::fprintf(stderr, "[mksm] Continue: loading saved game %d\n", slot);
    }

    // Quit Game asks first, with the No/Yes dialog of Load Game (0x5CA3C8) opened as Load Game opens it (0x12F858:
    // the accept sound, its entry delay -1, 0x377FD8(this, dialog, 2), 0x131148(dialog) builds the No/Yes list with No
    // chosen), titled "Quit the game?"; its Cross and Triangle are answered in afterConfirmDialogInput
    void quitAsk(uint8_t *rdram, R5900Context *ctx)
    {
        const uint32_t self = kMainMenuScreen;
        const uint32_t titleEntry = textEntry(rdram, kTextDialogTitle);
        if (titleEntry == 0u || g_quitTitle == 0u || g_deleteRow >= 0)
            return;
        g_mainDialogTitle = g_quitTitle;
        g_survivalDialog = false;
        playMenuSound(rdram, ctx, kSoundAccept);
        writeU32(rdram, self + kScreenEntryDelay, 0xFFFFFFFFu);
        callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00374D40u, {0x005C2520u});
        callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00377FD8u, {self, kConfirmDialog, 2u});
        callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00131148u, {kConfirmDialog});
        g_quitDialog = true;
        g_quitAnswer = true;
        g_mmBackOnQuit = true;
    }

    // Survival Mode asks One Player or Ko-op in the same box, titled "Survival Mode"
    void continueAsk(uint8_t *rdram, R5900Context *ctx)
    {
        const uint32_t self = kMainMenuScreen;
        if (textEntry(rdram, kTextDialogTitle) == 0u || g_continueTitle == 0u || g_deleteRow >= 0)
        {
            g_mmLaunching = true; // no box to ask with: as before
            continueLaunch(rdram, ctx);
            g_mmLaunching = false;
            return;
        }
        playMenuSound(rdram, ctx, kSoundAccept);
        g_survivalDialog = false;
        g_continueDialog = true;
        g_mainDialogTitle = g_continueTitle;
        writeU32(rdram, self + kScreenEntryDelay, 0xFFFFFFFFu);
        callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00374D40u, {0x005C2520u});
        callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00377FD8u, {self, kConfirmDialog, 2u});
        callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00131148u, {kConfirmDialog});
        // the list (0x131148: at y 205, its title 35 above it, +0x38 and +0x40) one step down, the title kept, and
        // Yes chosen
        const uint32_t list = readU32(rdram, kConfirmDialog + kDialogOptions) & 0x1FFFFFFFu;
        if (list >= 0x00100000u && list < 0x02000000u - 0x44u)
        {
            const int32_t y = static_cast<int32_t>(readU32(rdram, list + 0x38u));
            const int32_t above = static_cast<int32_t>(readU32(rdram, list + 0x40u));
            if (y > 100 && y < 300 && above > 0 && above < 100)
            {
                writeU32(rdram, list + 0x38u, static_cast<uint32_t>(y + kContinueBoxShift));
                writeU32(rdram, list + 0x40u, static_cast<uint32_t>(above + kContinueBoxShift));
            }
            else
                std::fprintf(stderr, "[mksm] Continue's box: the list at %d, its title %d above: not moved\n", y, above);
            writeU32(rdram, list + kOptionsChoice, 1u);
        }
        g_quitDialog = true;
        g_quitAnswer = true;
        g_mmBackOnContinue = true;
    }

    // the saved game's details in Continue's box, under its title: the character, where and how far; the difficulty
    // and the experience (smaller, centred on the box)
    void drawContinueDetails(uint8_t *rdram, R5900Context *ctx)
    {
        const uint32_t list = readU32(rdram, kConfirmDialog + kDialogOptions) & 0x1FFFFFFFu;
        if (list < 0x00100000u || list >= 0x02000000u - 0x44u || g_mmPlayer > 0x100u || g_mmProgress > 100u ||
            g_fontLinesLast.dialog.empty()) // the box open (its rows were drawn)
            return;
        const float titleY = static_cast<float>(static_cast<int32_t>(readU32(rdram, list + 0x38u)) -
                                                static_cast<int32_t>(readU32(rdram, list + 0x40u)));
        std::string first = gameText(rdram, kCharacterNames + g_mmPlayer);
        if (g_mmCoop && g_mmPlayer2 <= 0x100u)
            first = coopInitials(rdram);
        if (const uint32_t area = mapAreaText(g_mmMap))
            first += "  -  " + gameText(rdram, area);
        first += "  -  " + std::to_string(g_mmProgress) + "%";
        std::string second;
        if (g_mmImmortal)
            second = gameText(rdram, g_portTextBase + kPortDifficultyImmortal);
        else if (g_mmDifficulty == 1u || g_mmDifficulty == 2u)
            second = gameText(rdram, g_mmDifficulty == 1u ? 368u : 369u); // Normal, Hard
        if (!second.empty())
            second += "  -  ";
        second += gameText(rdram, g_portTextBase + kPortContinueExperience) + " " + std::to_string(g_mmExperience);
        const auto centred = [&](const std::string &text, float top, float scale, uint32_t rgb) {
            const uint32_t string = labelString(rdram, text);
            if (string == 0u)
                return;
            const float width = static_cast<float>(static_cast<int32_t>(
                                    callGameFunctionF(rdram, ctx, g_displayRuntime, kFontMeasure, {string, kFontFlags}))) *
                                scale;
            fontText(rdram, ctx, text, 320.0f - width * 0.5f, top, scale, rgb, 128u);
        };
        centred(first, titleY + 23.0f, 0.85f, 0x7C7C7Du);
        centred(second, titleY + 42.0f, 0.75f, 0x6A6A6Au);
    }

    void survivalAsk(uint8_t *rdram, R5900Context *ctx)
    {
        const uint32_t self = kMainMenuScreen;
        if (textEntry(rdram, kTextDialogTitle) == 0u || g_survivalTitle == 0u || g_deleteRow >= 0)
            return;
        playMenuSound(rdram, ctx, kSoundAccept);
        g_survivalDialog = true; // before the list is built: its rows get Survival's words
        g_mainDialogTitle = g_survivalTitle;
        writeU32(rdram, self + kScreenEntryDelay, 0xFFFFFFFFu);
        callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00374D40u, {0x005C2520u});
        callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00377FD8u, {self, kConfirmDialog, 2u});
        callGameFunctionF(rdram, ctx, g_displayRuntime, 0x00131148u, {kConfirmDialog});
        g_quitDialog = true;
        g_quitAnswer = true;
        g_mmBackOnSurvival = true;
    }

    // the main menu's Single Player (row 0) and Ko-op (row 1), made from the Survival box's answer (0x135528's cases 0
    // and 1): the accept sound, the row's select animation, the character select's background, the screen change, the
    // controller that pressed (0x378778 looks for the pad whose buttons are the pressed word: the box's own, a real
    // press), the select's set-up and its one-player or Ko-op state. Ko-op needs two controllers, as the game's row
    uint32_t g_survivalWord = 0u;
    bool survivalLaunch(uint8_t *rdram, R5900Context *ctx, uint32_t row, uint32_t pressedAddress)
    {
        PS2Runtime *runtime = g_displayRuntime;
        auto call = [&](uint32_t address, std::initializer_list<uint32_t> arguments) {
            return callGameFunctionF(rdram, ctx, runtime, address, arguments);
        };
        if (runtime == nullptr || pressedAddress == 0u)
            return false;
        if (g_survivalWord == 0u)
            g_survivalWord = runtime->guestMalloc(32u, 16u);
        if (g_survivalWord == 0u)
            return false;
        const uint32_t self = kMainMenuScreen;
        if (row == 1u && static_cast<int32_t>(call(0x00378B90u, {})) < 2)
        {
            call(readU32(rdram, 0x0052ACFCu), {}); // the error sound
            return false;
        }
        // the row first: the character select's set-up 0x13B4C8 reads it (Versus Mode, the row under Survival Mode's
        // highlight, set it up for two players)
        writeU32(rdram, self + 0x34u, row);
        call(0x0012ADD0u, {});
        call(0x00374D40u, {0x005C2520u});
        writeU32(rdram, 0x004AEF00u, 0u);
        call(readU32(rdram, 0x0052ACF8u), {}); // the accept sound
        // Survival Mode's own select: Load Game's (state 13; the rows' are 7 + 2 * row), whose highlight it borrows, the
        // star one step down; not Single Player's or Ko-op's
        playScreenState(rdram, ctx, self, 13u);
        call(0x0012A9D0u, {0x50u, 0xEBu, 0x1Cu});
        call(0x00377FD8u, {self, 0x005CC8F0u, 2u});
        call(0x00378778u, {0x005CC910u, pressedAddress});
        // the Versus roster (set up as for Versus Mode's row), the row put back
        constexpr uint32_t select = 0x005CC8F0u;
        writeU32(rdram, kMainMenuRow, 2u);
        call(0x0013B4C8u, {select});
        writeU32(rdram, kMainMenuRow, row);
        if (row == 0u)
        {
            // One Player: one cursor, as the set-up makes for row 0 (the second cursor's box free again, no accepts,
            // the one-player random pick over the roster's list), and the portraits told their states again
            const uint32_t first = readU32(rdram, select + 0x3Cu), second = readU32(rdram, select + 0x40u);
            if (second < 8u)
            {
                const uint32_t box = select + 0x4Cu + second * 12u;
                writeU32(rdram, box, second == first ? 2u : 1u);
            }
            writeU32(rdram, select + 0x44u, 0u);
            writeU32(rdram, select + 0x48u, 0u);
            const uint32_t args = g_survivalWord + 16u;
            writeU32(rdram, args, 2u);
            writeU32(rdram, args + 4u, 0u);
            writeU32(rdram, args + 8u, rdram[0x004B0A08u]);
            call(0x003770C8u, {0x005CCB00u, args, args + 4u, args + 8u});
            call(0x0013EE98u, {select});
        }
        g_survivalSelect = true;
        writeU32(rdram, g_survivalWord, row);
        call(0x00377F80u, {0x005CC8F0u, g_survivalWord});
        call(0x0012ABA8u, {});
        // the game's cursor stays on the row while the character select is up (it reads it: on Versus Mode it would be
        // Versus' select); Survival Mode keeps the highlight drawn
        g_mmOnContinue = g_mmOnQuit = false;
        g_mmOnSurvival = true;
        g_mmBackOnSurvival = false;
        g_mmReturnToSurvival = true;
        g_mmSurvivalClosing = true;
        g_mmLastRender = ps2_frame_counter::state().frames.load(std::memory_order_relaxed); // the pause counts from here
        g_survivalArmed = true;
        g_survivalLaunching = true;
        return true;
    }

    void mainUpdateAfter(uint8_t *rdram, R5900Context *ctx)
    {
        optionsUpdateAfter(rdram, ctx); // the pad words back
        if (g_mmQuitAsking)
        {
            g_mmQuitAsking = false;
            quitAsk(rdram, ctx);
        }
        if (g_mmSurvivalAsking)
        {
            g_mmSurvivalAsking = false;
            survivalAsk(rdram, ctx);
        }
        if (g_mmContinueAsking)
        {
            g_mmContinueAsking = false;
            continueAsk(rdram, ctx);
        }
        if (g_mmLaunching)
        {
            g_mmLaunching = false;
            continueLaunch(rdram, ctx);
        }
        const uint32_t transition = readU32(rdram, kMainMenuScreen + kScreenTransition);
        if (transition == 2u)
            g_mmFromChild = true; // forward to one of its screens
        else if (transition == 1u || transition == 3u)
            g_mmFromChild = false; // back to the title screen, or into the game
    }

    uint32_t usedSlots(uint8_t *rdram)
    {
        const uint32_t buffer = readU32(rdram, kSaveBufferPointer) & 0x1FFFFFFFu;
        if (buffer == 0u || buffer + kSaveFileSize > PS2_RAM_SIZE)
            return 0u;
        uint32_t used = 0u;
        for (uint32_t i = 0; i < kSaveSlotCount; ++i)
            if (readU32(rdram + buffer + kSaveSlotsOffset + i * kSaveSlotSize, kSaveSlotUsedOffset) == 1u)
                used |= 1u << i;
        return used;
    }

    void slotLoadBefore(uint8_t *, R5900Context *ctx)
    {
        const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
        storeContinueSlot(slot);
    }

    void slotLoadAfter(uint8_t *, R5900Context *) {}

    int32_t g_saveSlotArgument = 0;

    void slotSaveBefore(uint8_t *rdram, R5900Context *ctx)
    {
        g_saveSlotArgument = static_cast<int32_t>(getRegU32(ctx, 5));
        g_saveUsedBefore = usedSlots(rdram);
        difficultyBeforeSave(rdram); // Immortal's marker goes with the save
    }

    void slotSaveAfter(uint8_t *rdram, R5900Context *)
    {
        int slot = g_saveSlotArgument;
        if (slot < 1 || slot > static_cast<int>(kSaveSlotCount))
        {
            const uint32_t added = usedSlots(rdram) & ~g_saveUsedBefore;
            slot = 0;
            for (uint32_t i = 0; i < kSaveSlotCount && slot == 0; ++i)
                if (added & (1u << i))
                    slot = static_cast<int>(i) + 1;
        }
        storeContinueSlot(slot);
    }

    bool mainContinueOn() { return g_mmOn; }

    void mainRenderBegin(uint8_t *rdram, R5900Context *ctx, uint32_t screen)
    {
        g_lastScreen = screen;
        g_renderingMain = g_mmOn && screen == kMainMenuScreen;
        if (g_renderingMain)
        {
            // the main menu is neither updated nor drawn while the character select is up (its first update after the
            // launch is the return): drawn again after a pause is back on it
            const uint64_t frame = ps2_frame_counter::state().frames.load(std::memory_order_relaxed);
            if (g_mmReturnToSurvival && frame - g_mmLastRender > 15u)
            {
                // back from Survival's character select (or its session), before this first frame is drawn: Single
                // Player starts the campaign again, and the cursor is on Survival Mode
                g_mmReturnToSurvival = false;
                g_survivalLaunching = false;
                g_mmSurvivalClosing = false;
                g_survivalSelect = false;
                g_survivalArmed = false;
                survivalSessionOver();
                if (g_mmSurvivalUnlocked)
                {
                    g_mmOnContinue = g_mmOnQuit = false;
                    g_mmOnSurvival = true;
                    g_mmSurvivalLevel = 1.0f;
                    writeU32(rdram, kMainMenuScreen + 0x34u, 2u);
                    g_mainHighlightAgain = false;
                    g_survivalHighlightAgain = true; // after the main menu's own way back in
                    g_mmSurvivalBackDrawn = true;
                }
                std::fprintf(stderr, "[mksm-survival] back on the main menu\n");
            }
            g_mmLastRender = frame;
        }
        if (g_renderingMain)
            for (FeBox &box : g_mmBoxes)
                box.seen = false;
    }

    void mainRenderEnd(uint8_t *rdram, R5900Context *ctx)
    {
        if (!g_renderingMain)
            return;
        // Quit Game's box answered and no longer drawn: the main menu draws itself again
        if (g_quitDialog && !g_quitAnswer && !g_coopAsking && !g_quitDialogRendered)
            g_quitDialog = false;
        g_quitDialogRendered = false;
        drawContinueRow(rdram, ctx);
        drawSurvivalRow(rdram, ctx);
        drawQuitRow(rdram, ctx);
        std::copy(std::begin(g_mmBoxes), std::end(g_mmBoxes), std::begin(g_mmLast));
        g_renderingMain = false;
    }

    void installContinue(PS2Runtime &runtime)
    {
        const char *flag = std::getenv("MKSM_CONTINUE");
        if (flag && *flag == '0')
            return;
        g_mmOn = installGuestHook(runtime, g_mainUpdateHook, mainUpdateBefore, mainUpdateAfter) &&
                 installGuestHook(runtime, g_slotLoadHook, slotLoadBefore, slotLoadAfter) &&
                 installGuestHook(runtime, g_slotSaveHook, slotSaveBefore, slotSaveAfter);
        if (g_mmOn)
            std::fprintf(stderr, "[mksm] main menu: a Continue row\n");
    }

    // The game's other 2D keeps its 4:3 shape on a wide picture too, each piece at its anchor (wideAnchor), from its own
    // box (docs/research/2026-12-10-widescreen-2d.md): every string of the font (0x37E4B8 draws one: a1 its glyphs, 4
    // vertices of 0x30 bytes each, x a float in frame pixels at +0; a3 the glyph count), the sprite objects (0x265F50
    // appends 4 vertices [ST, RGBAQ, XYZ2] to the packet at a0: u32 base, u32 qword count; x in GS 12.4 fixed point
    // around 2048 - W / 2), and the filled rectangles (0x24BC60, 0x2FA260: a0 = x0, a2 = x1, frame pixels).
    GuestHook g_glyphHook{0x0037E4B8u, 0x0037E878u, 0x27BDFED0u, "the font's glyph drawing", nullptr, 0u};
    GuestHook g_spriteHook{0x00265F50u, 0x00266B10u, 0x27BDFF20u, "the sprite drawing", nullptr, 0u};
    GuestHook g_rectHook{0x0024BC60u, 0x0024BF60u, 0x44842000u, "the rectangle drawing", nullptr, 0u};
    // the immediate sprite (a0..a3: x0, y0, x1, y1 about the screen's centre, t0: its colours), with which the loading
    // screen's bar is drawn (by 0x24BA10, on the 512-wide frame the game sets while loading)
    GuestHook g_centreSpriteHook{0x0022E6B8u, 0x0022E988u, 0x27BDFF50u, "the immediate sprite drawing", nullptr, 0u};
    GuestHook g_boxRectHook{0x002FA260u, 0x002FA428u, 0x27BDFFA0u, "the message box rectangle drawing", nullptr, 0u};
    uint32_t g_spritePacket = 0, g_spriteCount = 0, g_spriteObj = 0;
    // The cinematic bars (enhancements.cinematic_bars, MKSM_CINEMATIC_BARS): the black bars of the in-game cutscenes are
    // two sprites 640 wide made by 0x323170 (pointers at 0x6FB778 and 0x6FB77C, their height at 0x6FB788, the callback
    // 0x323398 sliding them in and out), drawn over a 3D picture of the full height, as on the Xbox (OpenShao's cinematic
    // bars). Off (the default, 0): their quads are collapsed when drawn, and the scene fills the picture. Classic mode
    // keeps them.
    constexpr uint32_t kCinematicBarsAddress = 0x006FB778u;
    bool g_cinematicBars = true; // read in installWide2d, once settings.ini is in the environment
    // the game's two fade and wipe sprites (callbacks 0x2F77C8 and 0x2F7E28): pointers at 0x51354C and 0x513550
    constexpr uint32_t kFadeSpriteAddress = 0x0051354Cu;
    // the sprite list being drawn (0x266B10: a1 its nodes; 0x266FD0: a1 the layer): a narrow list in the middle (a
    // panel of pieces, the pause menu's) is anchored as a whole, in the middle
    GuestHook g_spriteListHook{0x00266B10u, 0x00266FD0u, 0x27BDFF90u, "the sprite list drawing", nullptr, 0u};
    GuestHook g_spriteLayerHook{0x00266FD0u, 0x00267358u, 0x27BDFF60u, "the sprite layer drawing", nullptr, 0u};
    uint32_t g_spriteList = 0, g_wideLastList = 0;
    std::unordered_map<uint32_t, WideElement> g_wideLists;
    // the in-level Start screen (map, stats, moves) draws its lists from these, and no other screen does
    std::chrono::steady_clock::time_point g_startScreenSeen{};
    bool startScreenOpen()
    {
        return !g_wideCenter && std::chrono::steady_clock::now() - g_startScreenSeen < std::chrono::milliseconds(100);
    }
    bool isStartScreenList(uint32_t list)
    {
        list &= ~1u;
        return list == 0x00669200u || list == 0x00669110u || list == 0x00669068u || list == 0x00669050u;
    }
    // x' of the Start screen (a 640-wide frame): its frame's corners and side edges (43..84 and 556..598, both pages)
    // keep their shape at the frame's outer edges, the sections between are stretched to meet them
    float startScreenX(float k, float x)
    {
        constexpr float outerLeft = 43.0f, innerLeft = 84.0f, innerRight = 556.0f, outerRight = 598.0f;
        const float left = outerLeft + (innerLeft - outerLeft) * k, right = outerRight - (outerRight - innerRight) * k;
        if (x <= innerLeft)
            return outerLeft + (x - outerLeft) * k;
        if (x >= innerRight)
            return outerRight - (outerRight - x) * k;
        return left + (x - innerLeft) * (right - left) / (innerRight - innerLeft);
    }
    // the box of a piece of the Start screen's frame (x0, x1 in 4:3 pixels, y0, y1 in field lines), told by its box
    // as the game draws it (the Moves page's is half a field line lower and its left side a pixel to the right): the
    // corners a quarter of a field line lower (chosen by eye); the
    // side edges and bars end where the corners and joints begin, without the overlaps (darker shadows) and the gaps
    // (the map showing through) the game leaves; the Moves page takes the map page's boxes. False for another piece
    constexpr float kMovesMiddleLeft = 297.5f; // the left edge of the Moves page's middle joints and divider, placed
    // how far the bars beside the Moves page's middle joints run on under the joints' edges: the left ones a pixel, the
    // right ones not at all (chosen by eye)
    constexpr float kMovesBarReachLeft = 1.0f, kMovesBarReachRight = 0.0f;
    bool startFrameBox(float left, float right, float top, float bottom, std::array<float, 4> &box)
    {
        const float w = right - left, h = bottom - top;
        const bool atLeft = left < 100.0f, atRight = right > 540.0f;
        if (w >= 37.0f && w <= 41.0f && h >= 18.0f && h <= 21.0f && (top < 1980.0f || top > 2120.0f) && (atLeft || atRight))
            box = {atLeft ? 43.0f : 560.0f, atLeft ? 81.0f : 598.0f, top < 1980.0f ? 1958.75f : 2125.25f, top < 1980.0f ? 1977.75f : 2144.25f};
        else if (w >= 37.0f && w <= 41.0f && h >= 18.0f && h <= 21.0f && top > 2050.0f && top < 2075.0f && (atLeft || atRight))
            box = atLeft ? std::array<float, 4>{43.5f, 82.5f, 2066.25f, 2085.75f} : std::array<float, 4>{558.5f, 597.5f, 2065.75f, 2085.25f};
        else if (left > 298.0f && left < 302.0f && right > 337.0f && right < 341.0f && h >= 18.0f)
        {
            // the Moves page's middle joints (299.5..338.5) and the divider between them (a pixel to their right): the
            // joints on the rows of the corners and of the middle bar, centred alike, the divider from one to the other
            // and a pixel to their right as the game has it (its line meets theirs there), the column two pixels to
            // the left (chosen by eye)
            box = h > 30.0f ? std::array<float, 4>{kMovesMiddleLeft + 1.0f, kMovesMiddleLeft + 40.0f, 1978.0f, 2066.5f}
                  : top < 2000.0f ? std::array<float, 4>{kMovesMiddleLeft, kMovesMiddleLeft + 39.0f, 1958.5f, 1978.0f}
                                  : std::array<float, 4>{kMovesMiddleLeft, kMovesMiddleLeft + 39.0f, 2066.5f, 2086.0f};
        }
        else if (w >= 18.0f && w <= 21.0f && h >= 30.0f && (atLeft || atRight))
        {
            const bool upper = top < 2000.0f;
            box = {atLeft ? 52.5f : 569.5f, atLeft ? 71.5f : 588.5f, upper ? 1977.75f : (atLeft ? 2085.75f : 2085.25f),
                   upper ? (atLeft ? 2066.25f : 2065.75f) : 2125.25f};
        }
        else if (w >= 100.0f && (atLeft || atRight || std::fabs(left - 338.0f) < 2.0f || std::fabs(right - 300.0f) < 2.0f) &&
                 ((std::fabs(h - 9.5f) < 0.3f && ((top > 1962.0f && top < 1965.0f) || (top > 2129.0f && top < 2132.0f))) ||
                  (std::fabs(h - 19.5f) < 0.3f && top > 2065.0f && top < 2068.0f)))
        {
            // a bar (the top and bottom ones 9.5 field lines tall, the middle one 19.5, in their bands: not a room of
            // the map), or a Moves page bar's half, ending at the middle joints' edges
            const bool topBar = top < 1970.0f, bottomBar = top > 2120.0f;
            const float outerLeft = topBar || bottomBar ? 81.0f : 82.5f, outerRight = topBar || bottomBar ? 560.0f : 558.5f;
            box = {atLeft ? outerLeft : kMovesMiddleLeft + 39.0f - kMovesBarReachRight, atRight ? outerRight : kMovesMiddleLeft + kMovesBarReachLeft, topBar ? 1963.25f : bottomBar ? 2130.25f : 2065.75f,
                   topBar ? 1972.75f : bottomBar ? 2139.75f : 2085.25f};
        }
        else
            return false;
        return true;
    }
    constexpr float kStartTabLeft = 56.0f; // the left edge of the Start screen's first tab
    // the anchor of a string of the Start screen (640 units): a tab's keeps the frame's corner; another keeps its shape
    // at the edge it shares with another string (a column of labels or of right-aligned values), or at the side of the
    // screen it is on, placed where the stretched screen puts that edge; a lone glyph (the cursor of a list) keeps its
    // right edge, beside the text it points at
    std::pair<float, float> startScreenTextAnchor(float k, float left, float right, float top, int32_t glyphs)
    {
        if (top < 70.0f && right <= 400.0f)
            return {k, startScreenX(k, kStartTabLeft) - kStartTabLeft * k};
        struct Text { float left, right, top; std::chrono::steady_clock::time_point seen; };
        static std::vector<Text> texts;
        const auto now = std::chrono::steady_clock::now();
        std::erase_if(texts, [&](const Text &t) { return now - t.seen > std::chrono::milliseconds(300); });
        bool sharesLeft = false, sharesRight = false, known = false;
        for (Text &t : texts)
        {
            const bool sameLeft = std::fabs(t.left - left) <= 1.0f, sameRight = std::fabs(t.right - right) <= 1.0f;
            if (sameLeft && sameRight && t.top == top)
                t.seen = now, known = true;
            else
                sharesLeft |= sameLeft, sharesRight |= sameRight && !sameLeft;
        }
        if (!known && texts.size() < 256u)
            texts.push_back({left, right, top, now});
        const float mid = (left + right) * 0.5f;
        const float at = glyphs == 1 ? right
                         : sharesLeft ? left
                         : sharesRight ? right
                         : mid < 640.0f * 0.4f ? left
                         : mid > 640.0f * 0.6f ? right
                                               : mid;
        return {k, startScreenX(k, at) - at * k};
    }
    void spriteListBefore(uint8_t *, R5900Context *ctx)
    {
        const uint32_t list = getRegU32(ctx, 5);
        g_spriteList = list | 1u;
        if (list == 0x00669200u || list == 0x00669110u || list == 0x00669068u || list == 0x00669050u)
            g_startScreenSeen = std::chrono::steady_clock::now();
    }
    // the pieces of a framed panel (0x192040(menu, sprite, x0, x1, ...), the pause menu's), allocated by 0x30F948 during
    // the call, take the anchor of the whole panel
    GuestHook g_panelHook{0x00192040u, 0x00193758u, 0x27BDFF10u, "the panel building", nullptr, 0u};
    GuestHook g_spriteAllocHook{0x0030F948u, 0x0030FA58u, 0x27BDFFD0u, "the sprite allocation", nullptr, 0u};
    bool g_inPanel = false;
    float g_panelLeft = 0.0f, g_panelRight = 0.0f;
    std::unordered_map<uint32_t, std::pair<float, float>> g_panelObjects; // object -> its panel's box
    void panelBefore(uint8_t *, R5900Context *ctx)
    {
        g_inPanel = true;
        g_panelLeft = static_cast<float>(static_cast<int32_t>(getRegU32(ctx, 6)));
        g_panelRight = static_cast<float>(static_cast<int32_t>(getRegU32(ctx, 7)));
        const float y0 = static_cast<float>(static_cast<int32_t>(getRegU32(ctx, 8)));
        const float y1 = static_cast<float>(static_cast<int32_t>(getRegU32(ctx, 9)));
        const float l = std::min(g_panelLeft, g_panelRight), r = std::max(g_panelLeft, g_panelRight);
        noteWideRegion(l, r, std::min(y0, y1), std::max(y0, y1), wideAnchor(g_displayRuntime->memory().getRDRAM(), l, r));
    }
    void panelAfter(uint8_t *, R5900Context *) { g_inPanel = false; }
    // The message manager's band (the tutorial's: 0x196AA0(manager, image, x0 0, x1 640, y0, y1, ...), from its frame
    // 0x17F5C8 for the kinds 6, 8 and 9; docs/research/2026-12-13-openshao-aspect-map.md S6): the pieces it allocates
    // are tagged (it runs every frame the band is up; they are allocated on its first); at a wide aspect the band (a
    // piece half the width or wider) reaches from the left edge to the portrait's panel, which keeps the right edge (as
    // do the narrower pieces of each side), and the manager's text on the band keeps the left edge (fontQueueBefore)
    GuestHook g_messageBandHook{0x00196AA0u, 0x001973D8u, 0x27BDFF30u, "the message band building", nullptr, 0u};
    bool g_inMessageBand = false;
    std::unordered_set<uint32_t> g_bandObjects;
    std::chrono::steady_clock::time_point g_bandShown{}; // the band's last piece drawn at a wide aspect
    bool bandShown()
    {
        return std::chrono::steady_clock::now() - g_bandShown < std::chrono::milliseconds(250);
    }
    void messageBandBefore(uint8_t *, R5900Context *) { g_inMessageBand = true; }
    void messageBandAfter(uint8_t *, R5900Context *) { g_inMessageBand = false; }
    void spriteAllocBefore(uint8_t *, R5900Context *) {}
    void spriteAllocAfter(uint8_t *, R5900Context *ctx)
    {
        const uint32_t object = getRegU32(ctx, 2);
        if (g_inPanel)
            g_panelObjects[object] = {std::min(g_panelLeft, g_panelRight), std::max(g_panelLeft, g_panelRight)};
        else
            g_panelObjects.erase(object);
        if (g_inMessageBand)
            g_bandObjects.insert(object);
        else
            g_bandObjects.erase(object);
    }
    void spriteListAfter(uint8_t *, R5900Context *) { g_spriteList = 0u; }

    // guest memory a packet may live in: RDRAM or the scratchpad
    uint8_t *wideGuestBytes(uint32_t address, uint32_t size)
    {
        if (address >= 0x70000000u && address < 0x70004000u && address + size <= 0x70004000u)
            return g_displayRuntime->memory().getScratchpad() + (address - 0x70000000u);
        address &= 0x1FFFFFFFu;
        if (address + size <= PS2_RAM_SIZE)
            return g_displayRuntime->memory().getRDRAM() + address;
        return nullptr;
    }

    // The HUD's text by producer (OpenShao's rule, step 4 of docs/research/2026-12-13-openshao-aspect-map.md): the
    // font queues a string (0x37E878(font, cmd): x, y at cmd+0, +4, the string at cmd+0x34; entries of 0x60 bytes at
    // font+0x10, their count at font+0) and draws the queue later (0x37EA18 copies each entry with 0x37FCF8(dst, font,
    // index) and packs its glyphs with 0x37E4B8). A string queued by a HUD widget is tagged with the widget's side
    // when it is queued, and its glyphs keep that edge of the picture when they are drawn, as the widget's sprites do.
    GuestHook g_fontQueueHook{0x0037E878u, 0x0037EA18u, 0x27BDFFB0u, "the font's queue", nullptr, 0u};
    GuestHook g_fontFlushHook{0x0037EA18u, 0x0037EC80u, 0x27BDFED0u, "the font's queue drawing", nullptr, 0u};
    GuestHook g_fontEntryHook{0x0037FCF8u, 0x0037FD40u, 0x24020060u, "the font's entry copy", nullptr, 0u};
    // the OSD frame's widgets cb(player, descriptor, x, y): experience (P1, P2) and combos; the solo bar fill
    GuestHook g_hudText1Hook{0x00170AA8u, 0x00172038u, 0x27BDFE50u, "the HUD's experience text (P1)", nullptr, 0u};
    GuestHook g_hudText2Hook{0x00172038u, 0x00173700u, 0x27BDFE30u, "the HUD's experience text (P2)", nullptr, 0u};
    GuestHook g_hudText3Hook{0x00173700u, 0x00173D68u, 0x27BDFEA0u, "the HUD's combo text", nullptr, 0u};
    GuestHook g_hudText4Hook{0x00173D68u, 0x00174308u, 0x27BDFEB0u, "the HUD's combo count", nullptr, 0u};
    GuestHook g_hudBarHook{0x001882B8u, 0x00188830u, 0x27BDFEB0u, "the HUD's bar", nullptr, 0u};
    // the message manager's text 0x1805C0(manager, font, text, alpha, x, y, centred): a left-aligned string it queues in
    // the bottom right corner (the "Activate" prompt, at 478, 400) keeps the right edge, the tutorial band's text the
    // left edge while the band is up, its other text the box
    GuestHook g_messageTextHook{0x001805C0u, 0x00180668u, 0x27BDFFF0u, "the message manager's text", nullptr, 0u};
    constexpr int kSideByCorner = 2; // a producer whose strings take their side from their place
    int g_textProducerSide = 0;  // the side of the HUD widget running (-1 left, +1 right), 0 outside one
    uint32_t g_textProducer = 0; // its address, for the trace
    int g_textDrawSide = 0;      // the side of the entry being drawn
    struct FontTag
    {
        float x, y;
        int side;
    };
    std::unordered_map<uint64_t, FontTag> g_fontTags; // (font, index) -> the tag of the string queued there
    // MKSM_TRACE_FONT_QUEUE=1: each string queued, once per (caller chain, text, colour), with its place ([mksm-fontq])
    const bool g_traceFontQueue = [] { const char *t = std::getenv("MKSM_TRACE_FONT_QUEUE"); return t && std::atoi(t) != 0; }();

    bool soloPlay(const uint8_t *rdram)
    {
        const uint32_t preferences = readU32(rdram, 0x004D8E70u);
        return preferences >= 0x00100000u && preferences < 0x02000000u && readU32(rdram, preferences + 0x88u) == 0u;
    }
    void hudWidgetBefore(uint8_t *rdram, R5900Context *ctx)
    {
        g_textProducer = ctx->pc;
        g_textProducerSide = static_cast<int32_t>(getRegU32(ctx, 6)) < 320 ? -1 : 1; // each player's group, any mode
    }
    void hudBarBefore(uint8_t *rdram, R5900Context *ctx)
    {
        g_textProducer = ctx->pc;
        g_textProducerSide = soloPlay(rdram) ? -1 : 0;
    }
    void messageTextBefore(uint8_t *, R5900Context *ctx)
    {
        g_textProducer = ctx->pc;
        g_textProducerSide = getRegU32(ctx, 10) == 0u ? kSideByCorner : 0;
    }
    void hudWidgetAfter(uint8_t *, R5900Context *) { g_textProducerSide = 0, g_textProducer = 0u; }

    void fontQueueBefore(uint8_t *rdram, R5900Context *ctx)
    {
        const uint32_t font = getRegU32(ctx, 4), cmd = getRegU32(ctx, 5);
        if (font < 0x00100000u || font >= 0x02000000u - 0x10u || cmd < 0x00100000u || cmd >= 0x02000000u - 0x40u)
            return;
        const uint32_t index = readU32(rdram, font);
        float x, y;
        std::memcpy(&x, rdram + cmd, sizeof(x));
        std::memcpy(&y, rdram + cmd + 4u, sizeof(y));
        noteFontLine(rdram, ctx, x, y);
        notePlayLine(rdram, ctx, cmd, x, y);
        const uint64_t key = (static_cast<uint64_t>(font) << 32) | index;
        // the message manager's: the bottom right corner keeps the right edge; with the band up, its text (left-aligned
        // at the bottom left, 15, 366) keeps the left edge as the band does
        const int side = g_textProducerSide != kSideByCorner ? g_textProducerSide
                         : y < 360.0f                        ? 0
                         : x >= 400.0f                       ? 1
                         : bandShown()                       ? -1
                                                             : 0;
        if (side != 0 && index < 0x7Fu)
            g_fontTags[key] = {x, y, side};
        else
            g_fontTags.erase(key);
        if (!g_traceFontQueue)
            return;
        // the callers: return addresses on the stack (a word whose instruction two before is a jal)
        uint32_t chain[4] = {getRegU32(ctx, 31), 0u, 0u, 0u};
        const uint32_t sp = getRegU32(ctx, 29);
        for (uint32_t at = sp, n = 1; n < 4 && at < sp + 0x800u && at + 4u <= PS2_RAM_SIZE; at += 4u)
        {
            const uint32_t word = readU32(rdram, at);
            if (word >= 0x00100008u && word < 0x00500000u && (word & 3u) == 0u && (readU32(rdram, word - 8u) >> 26) == 3u &&
                word != chain[n - 1])
                chain[n++] = word;
        }
        char text[48] = {};
        const uint32_t str = readU32(rdram, cmd + 0x34u);
        for (uint32_t i = 0; i + 1 < sizeof(text) && str >= 0x00100000u && str + i < PS2_RAM_SIZE; ++i)
        {
            const uint8_t c = rdram[str + i];
            if (c == 0)
                break;
            text[i] = c >= 0x20 && c < 0x7F ? static_cast<char>(c) : '.';
        }
        const uint32_t colour = readU32(rdram, cmd + 0x30u);
        static std::set<std::tuple<uint32_t, uint32_t, uint32_t, std::string, uint32_t>> seen;
        if (seen.size() > 4096u || !seen.insert({chain[0], chain[1], chain[2], text, colour}).second)
            return;
        std::fprintf(stderr, "[mksm-fontq] %08X %08X %08X %08X producer %08X side %d at %.1f,%.1f colour %08X \"%s\"\n",
                     chain[0], chain[1], chain[2], chain[3], g_textProducer, side, x, y, colour, text);
    }
    void fontQueueAfter(uint8_t *, R5900Context *) {}
    void fontFlushBefore(uint8_t *, R5900Context *) { g_textDrawSide = 0; }
    void fontFlushAfter(uint8_t *, R5900Context *) { g_textDrawSide = 0; }
    void fontEntryBefore(uint8_t *rdram, R5900Context *ctx)
    {
        const uint32_t font = getRegU32(ctx, 5), index = getRegU32(ctx, 6);
        g_textDrawSide = 0;
        const auto tag = g_fontTags.find((static_cast<uint64_t>(font) << 32) | index);
        if (tag == g_fontTags.end() || font >= 0x02000000u - 0x10u - 0x60u * 0x80u)
            return;
        // the entry still holds the string tagged (not a later one queued at its index)
        float x, y;
        std::memcpy(&x, rdram + font + 0x10u + index * 0x60u, sizeof(x));
        std::memcpy(&y, rdram + font + 0x14u + index * 0x60u, sizeof(y));
        if (x == tag->second.x && y == tag->second.y)
            g_textDrawSide = tag->second.side;
        g_fontTags.erase(tag);
    }
    void fontEntryAfter(uint8_t *, R5900Context *) {}

    void glyphBefore(uint8_t *rdram, R5900Context *ctx)
    {
        const int32_t glyphs = static_cast<int32_t>(getRegU32(ctx, 7));
        if (glyphs <= 0 || glyphs > 4096)
            return;
        uint8_t *v = wideGuestBytes(getRegU32(ctx, 5), static_cast<uint32_t>(glyphs) * 0xC0u);
        if (!v)
            return;
        float left = INFINITY, right = -INFINITY, top = INFINITY, bottom = -INFINITY;
        for (int32_t i = 0; i < glyphs * 4; ++i)
        {
            float x, y;
            std::memcpy(&x, v + i * 0x30, sizeof(x));
            std::memcpy(&y, v + i * 0x30 + 4, sizeof(y));
            left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
        }
        traceWide("text", static_cast<uint32_t>(glyphs), static_cast<uint32_t>(g_wideRegions.size()), 0u, left, right, top, bottom);
        const WideRegion *region = isWidePortText(left, right, top, bottom) ? nullptr : wideRegionOf(left, right, top, bottom);
        // the font's vertices are in a 640-wide frame, also while loading (when the game's frame is 512 wide)
        const float k = wideAnchor(rdram, 0.0f, 1.0f).first;
        const std::pair<float, float> anchor =
            g_textDrawSide != 0 && k != 1.0f
                ? (g_textDrawSide < 0 ? std::pair<float, float>{k, 0.0f} : std::pair<float, float>{k, 640.0f * (1.0f - k)})
            : startScreenOpen() ? startScreenTextAnchor(k, left, right, top, glyphs)
            : region          ? (region->stretch && k != 1.0f ? topStretchAnchor(k, 640.0f, left, right) : region->anchor)
                              : wideAnchor(rdram, left, right, 640.0f);
        if (anchor.first == 1.0f)
            return;
        for (int32_t i = 0; i < glyphs * 4; ++i)
        {
            float x;
            std::memcpy(&x, v + i * 0x30, sizeof(x));
            x = x * anchor.first + anchor.second;
            std::memcpy(v + i * 0x30, &x, sizeof(x));
        }
    }
    void glyphAfter(uint8_t *, R5900Context *) {}

    // The HUD by identity (OpenShao's rule, our tables: docs/research/2026-12-13-openshao-aspect-map.md 2.2): a HUD
    // sprite keeps its layout entry's callback at +0x204, and the pieces of the corners keep their edge of the picture
    // instead of the 4:3 box: -1 the left edge, +1 the right, 0 not a corner piece (the other rules decide), and
    // kHudStretch for Ko-op's shared top bar. The game mode is +0x88 of the preferences object: 0 one player, 1 Ko-op,
    // 2 Versus. In Ko-op and Versus each player's pieces keep the edge of the side they are on.
    constexpr int kHudStretch = 2;
    int soloHudSide(uint32_t callback, float middle, float width)
    {
        switch (callback)
        {
        case 0x0018E508u: case 0x0018EBE0u: case 0x001882B8u: case 0x0018F3A8u: // the player's orb, frame, bar, name
        case 0x00181F58u: case 0x001814C0u: case 0x00182020u: case 0x00182048u: case 0x00181630u: // bottom left
        case 0x0018A010u: case 0x00179630u: // the bottom bar's left part, the left top bar
        case 0x0018F558u: case 0x0018F590u: case 0x0018F5C8u: case 0x0018F668u: // left middle
            return -1;
        case 0x0018A5C0u: case 0x00179878u: case 0x0018C430u: case 0x00185F80u: case 0x0018F708u: case 0x0018F7A8u:
            return 1;
        case 0x0017C8C8u: case 0x0017C930u: case 0x0017C998u: case 0x0017CA00u: case 0x0017CA68u: // placed each frame
        case 0x001819E0u: case 0x00180B38u: case 0x00180F50u:                                     // the minimap
            return middle < width * 0.25f ? -1 : middle > width * 0.75f ? 1 : 0;
        default:
            return 0;
        }
    }

    int hudSideOf(const uint8_t *rdram, uint32_t callback, float middle, float width)
    {
        const uint32_t preferences = readU32(rdram, 0x004D8E70u);
        if (preferences < 0x00100000u || preferences >= 0x02000000u)
            return 0;
        const uint32_t mode = readU32(rdram, preferences + 0x88u);
        if (mode == 0u)
            return soloHudSide(callback, middle, width);
        if (mode != 1u && mode != 2u)
            return 0;
        // Ko-op's shared top bar (its frame's pieces at 95, 244, 395, 545), with what is drawn in it: the health fill
        // across both halves (75..566), the two blue bars (75..253, 388..566) and the portraits in the end circles
        // (0x17C930 at 24..71, 0x17C998 at 568..615), all placed by the frame's own stretch so that they stay in it
        if (mode == 1u && ((callback >= 0x00186D50u && callback < 0x00186F90u) || callback == 0x00188830u ||
                           callback == 0x0018F410u || callback == 0x0018F4D0u ||
                           (callback >= 0x0017C8C8u && callback <= 0x0017CA68u)))
            return kHudStretch;
        // Versus: each fighter's bar, its health fill (green: 0x188F18 at 72..290, 0x1893C0 at 351..569) and its blue
        // bar (0x18B268 at 74..202, 0x18B3A0 at 439..567), which otherwise stayed in the 4:3 box, out of the frame
        if (mode == 2u && ((callback >= 0x001872D0u && callback < 0x00187860u) || callback == 0x00188F18u ||
                           callback == 0x0018B268u))
            return -1; // player 1's
        if (mode == 2u && ((callback >= 0x00187860u && callback < 0x00187E80u) || callback == 0x001893C0u ||
                           callback == 0x0018B3A0u))
            return 1; // player 2's
        // a player's pieces (the corner pieces of one-player play, Ko-op's bar fills and names): by their side
        const bool corner = soloHudSide(callback, width * 0.5f, width) != 0 || callback == 0x00188830u ||
                            callback == 0x0018F410u || callback == 0x0018F4D0u;
        if (!corner)
            return 0;
        return middle < width * 0.5f ? -1 : 1;
    }

    void spriteBefore(uint8_t *, R5900Context *ctx)
    {
        g_spritePacket = getRegU32(ctx, 4);
        g_spriteObj = getRegU32(ctx, 5);
        const uint8_t *packet = wideGuestBytes(g_spritePacket, 8u);
        g_spriteCount = packet ? readU32(packet, 4u) : 0u;
        if (!packet)
            g_spritePacket = 0u;
    }
    void spriteAfter(uint8_t *rdram, R5900Context *)
    {
        const uint8_t *packet = g_spritePacket ? wideGuestBytes(g_spritePacket, 8u) : nullptr;
        if (!packet)
            return;
        const uint32_t count = readU32(packet, 4u);
        if (count < g_spriteCount + 12u)
            return;
        uint8_t *v = wideGuestBytes(readU32(packet, 0u) + (count - 12u) * 16u, 12u * 16u);
        if (!v)
            return;
        if (!g_cinematicBars && g_spriteObj != 0u &&
            (g_spriteObj == readU32(rdram, kCinematicBarsAddress) || g_spriteObj == readU32(rdram, kCinematicBarsAddress + 4u)))
        {
            uint32_t x = 0;
            std::memcpy(&x, v + 2u * 16u, sizeof(x)); // every vertex at the first one's x: nothing drawn
            for (uint32_t i = 1; i < 4; ++i)
                std::memcpy(v + (3u * i + 2u) * 16u, &x, sizeof(x));
            return;
        }
        if (!g_wide2d) // installed for the bars only
            return;
        const float width = static_cast<float>(static_cast<int32_t>(readU32(rdram, kScreenWidthAddress)));
        const float origin = 2048.0f - width * 0.5f; // GS x of the frame's left edge
        float left = INFINITY, right = -INFINITY;
        for (int i = 0; i < 4; ++i)
        {
            const float px = static_cast<float>(static_cast<int32_t>(readU32(v, (3u * i + 2u) * 16u))) / 16.0f - origin;
            left = std::min(left, px), right = std::max(right, px);
        }
        if (g_traceWide && g_spriteObj >= 0x100000u && g_spriteObj < 0x2000000u)
        {
            float t = INFINITY, b = -INFINITY;
            for (int i = 0; i < 4; ++i)
            {
                const float y = static_cast<float>(static_cast<int32_t>(readU32(v, (3u * i + 2u) * 16u + 4u))) / 16.0f - 2048.0f;
                t = std::min(t, y), b = std::max(b, y);
            }
            const uint32_t fade = g_spriteObj == readU32(rdram, kFadeSpriteAddress) ? 1u
                                  : g_spriteObj == readU32(rdram, kFadeSpriteAddress + 4u) ? 2u : 0u;
            traceWide("sprite", readU32(rdram, g_spriteObj + 0x204u), g_spriteList, fade, left, right, t, b);
        }
        std::pair<float, float> anchor = wideAnchor(rdram, left, right);
        bool twoSided = false; // the two players' HUD of Ko-op: stretched to fit, see below
        bool hudStretch = false; // Ko-op's shared top bar by identity: its ends at the edges, stretched between
        bool startFrame = false; // the Start screen's frame and sections, see startScreenX
        // the Start screen's frame: a piece placed on its box (startFrameBox), the Moves page's other pieces moved
        // onto the map page's (half a field line up)
        std::array<float, 4> frameBox{}; // x0, x1 (4:3 pixels), y0, y1 (field lines)
        bool hasFrameBox = false, startTab = false;
        float movesDy = 0.0f, movesDyFoot = 0.0f; // the Moves page's pieces: their top's and their foot's move
        float top = INFINITY, bottom = -INFINITY; // field lines (GS y)
        for (int i = 0; i < 4; ++i)
        {
            const float y = static_cast<float>(static_cast<int32_t>(readU32(v, (3u * i + 2u) * 16u + 4u))) / 16.0f;
            top = std::min(top, y), bottom = std::max(bottom, y);
        }
        if (!g_wideCenter && isStartScreenList(g_spriteList))
        {
            // the Start screen's frame and panels are stretched to fit; its tabs (the top row) keep the frame's corner.
            // MKSM_WIDE_2D=anchor only, as its text (startScreenOpen): in the box layout (the default) the screen is in
            // the 4:3 box with the rest of the 2D (the frame stretched while its text stayed in the box: the Moves page
            // at 16:9, whose lists still had the addresses told here; the map page's had moved on)
            const float k = wideAnchor(rdram, 0.0f, 1.0f).first;
            const uint32_t list = g_spriteList & ~1u;
            // each page draws its frame through two lists: the map page 0x669200 and 0x669110, the Moves page
            // 0x669068 and 0x669050
            const bool mapPage = list == 0x00669200u || list == 0x00669110u, movesPage = list == 0x00669068u || list == 0x00669050u;
            if (k != 1.0f && (mapPage || movesPage) && bottom >= 2048.0f - 82.0f)
            {
                hasFrameBox = startFrameBox(left, right, top, bottom, frameBox);
                // the Moves page's other pieces (its panels) move with its frame
                if (!hasFrameBox && movesPage)
                    movesDy = movesDyFoot = -0.5f;
            }
            if (bottom < 2048.0f - 82.0f)
                anchor = {k, startScreenX(k, kStartTabLeft) - kStartTabLeft * k}, startTab = k != 1.0f;
            else
                startFrame = k != 1.0f;
        }
        else if (const auto panel = g_panelObjects.find(g_spriteObj); panel != g_panelObjects.end())
            anchor = wideAnchor(rdram, panel->second.first, panel->second.second);
        else if (g_bandObjects.count(g_spriteObj) != 0u && wideAnchor(rdram, 0.0f, 1.0f).first != 1.0f)
        {
            const float k = wideAnchor(rdram, 0.0f, 1.0f).first;
            // the band (0..432 beside the portrait's panel, 431.5..670.5): its left end keeps the left edge and its right
            // end meets the panel, which keeps the right edge; stretched between (a piece across the frame covers it all)
            const float l = left * k, r = right * k + width * (1.0f - k);
            const float s = right - left > 1.0f ? (r - l) / (right - left) : k;
            anchor = right - left >= width * 0.5f              ? std::pair<float, float>{s, l - s * left}
                     : (left + right) * 0.5f < width * 0.5f ? std::pair<float, float>{k, 0.0f}
                                                              : std::pair<float, float>{k, width * (1.0f - k)};
            g_bandShown = std::chrono::steady_clock::now();
            if (g_traceWide)
                traceWide("band", readU32(rdram, g_spriteObj + 0x204u), g_spriteList, 0u, left, right, top, bottom);
        }
        else if (g_spriteObj != 0u && (g_spriteObj == readU32(rdram, kFadeSpriteAddress) ||
                                       g_spriteObj == readU32(rdram, kFadeSpriteAddress + 4u)))
            anchor = {1.0f, 0.0f}; // the fade and wipe sprites cover the whole picture, side bars too
        else if (const int side = g_spriteObj >= 0x00100000u && g_spriteObj < 0x02000000u - 0x208u
                                      ? hudSideOf(rdram, readU32(rdram, g_spriteObj + 0x204u), (left + right) * 0.5f, width)
                                      : 0;
                 side != 0 && wideAnchor(rdram, 0.0f, 1.0f).first != 1.0f)
        {
            const float k = wideAnchor(rdram, 0.0f, 1.0f).first;
            hudStretch = side == kHudStretch;
            anchor = side < 0 ? std::pair<float, float>{k, 0.0f} : std::pair<float, float>{k, width * (1.0f - k)};
            if (hudStretch)
                anchor = {k, width * 0.5f * (1.0f - k)}; // the region below; the vertices are placed by place()
            // its text (the name, the experience: queued by the HUD, drawn later by the font) follows it: the font's y is
            // in frame lines about 16 below the sprite's field lines doubled; a margin takes the text just above or below
            const float height = static_cast<float>(static_cast<int32_t>(readU32(rdram, kScreenWidthAddress + 4u)));
            const float half = height > 300.0f ? height * 0.25f : height > 0.0f ? height * 0.5f : 112.0f; // a field's half
            const float textTop = (top - 2048.0f + half) * 2.0f + 16.0f, textBottom = (bottom - 2048.0f + half) * 2.0f + 16.0f;
            noteWideRegion(left - 8.0f, right + 8.0f, textTop - 28.0f, textBottom + 28.0f, anchor, hudStretch);
            traceWide("hud-region", static_cast<uint32_t>(side), static_cast<uint32_t>(g_wideRegions.size()), 0u, left - 8.0f, right + 8.0f, textTop - 28.0f, textBottom + 28.0f);
        }
        else if (right - left >= width * 0.95f)
        {
            // across the screen: a picture (the boot screen's legal text) is shown at 4:3 in the middle, a fill (a
            // fade, a dimming layer) covers the whole picture; told apart by the texture's S over the sprite
            float s0 = 0.0f, s1 = 0.0f;
            std::memcpy(&s0, v, sizeof(s0));
            std::memcpy(&s1, v + 3u * 3u * 16u, sizeof(s1));
            anchor = std::fabs(s1 - s0) > 0.25f ? wideAnchor(rdram, width * 0.5f - 1.0f, width * 0.5f + 1.0f)
                                                : std::pair<float, float>{1.0f, 0.0f};
        }
        else if (g_spriteList != 0u)
        {
            // a list's pieces are grouped by the band of the screen they lie in (top, middle, bottom third): the HUD at
            // the top and a boss's bar at the bottom share a list, and each is anchored as a group of its own
            const float height = static_cast<float>(static_cast<int32_t>(readU32(rdram, kScreenWidthAddress + 4u)));
            float y = 0.0f;
            for (int i = 0; i < 4; ++i)
                y += static_cast<float>(static_cast<int32_t>(readU32(v, (3u * i + 2u) * 16u + 4u))) / 64.0f;
            const float third = (height > 0.0f ? height : 448.0f) / 6.0f;
            const uint32_t band = y - 2048.0f < -third ? 1u : y - 2048.0f > third ? 3u : 2u;
            const uint32_t group = (g_spriteList & 0x3FFFFFFFu) | (band << 30);
            const std::pair<float, float> list = wideBox(g_wideLists, g_wideLastList, group, left, right);
            // a list from one edge to the other: one player's HUD on each side. In Ko-op the two bars meet in the middle
            // (a piece crosses it): stretched to fit, each side's outer part (the orb and the name) keeps the 4:3 scale
            // at its edge, the bars stretch from there to the middle. In Versus they stay apart (the timer between):
            // each piece keeps its 4:3 shape at the edge of its side.
            static std::unordered_map<uint32_t, std::chrono::steady_clock::time_point> crossed;
            const auto now = std::chrono::steady_clock::now();
            if (left < width * 0.5f - 2.0f && right > width * 0.5f + 2.0f)
                crossed[group] = now;
            const bool edgeToEdge = list.first <= width * 0.05f && list.second >= width * 0.95f;
            const auto seen = crossed.find(group);
            twoSided = !g_wideCenter && edgeToEdge && seen != crossed.end() && now - seen->second < std::chrono::milliseconds(250);
            if (edgeToEdge && !twoSided)
                anchor = (left + right) * 0.5f < width * 0.5f ? wideAnchor(rdram, 0.0f, 1.0f)
                                                              : wideAnchor(rdram, width - 1.0f, width);
            // a narrow list is anchored as a whole: in the middle (the pause menu's panel), or at the side it keeps to
            // (the HUD's bars, whose end pieces reach near the middle)
            if (list.second - list.first < width * 0.6f)
            {
                if (std::fabs((list.first + list.second) * 0.5f - width * 0.5f) <= width * 0.08f)
                    anchor = wideAnchor(rdram, width * 0.5f - 1.0f, width * 0.5f + 1.0f);
                else if (list.second <= width * 0.6f)
                    anchor = wideAnchor(rdram, 0.0f, 1.0f);
                else if (list.first >= width * 0.4f)
                    anchor = wideAnchor(rdram, width - 1.0f, width);
            }
        }
        const float k = wideAnchor(rdram, 0.0f, 1.0f).first;
        if (twoSided && k != 1.0f)
            anchor = {k, 0.0f};
        if (anchor.first == 1.0f && !startFrame)
            return;
        const auto place = [&](float px) // x' in frame pixels (the frame is 512 wide while loading)
        {
            if (startFrame)
                return startScreenX(k, px);
            if (hudStretch)
            {
                return topStretchX(k, width, px);
            }
            if (!twoSided)
                return px * anchor.first + anchor.second;
            const float half = width * 0.5f, outer = width * 0.16f;
            const auto side = [&](float x) // the left side; the right one mirrors it
            { return x <= outer ? x * k : outer * k + (x - outer) * (half - outer * k) / (half - outer); };
            return px <= half ? side(px) : width - side(width - px);
        };
        for (int i = 0; i < 4; ++i)
        {
            uint8_t *word = v + (3u * i + 2u) * 16u;
            float px = static_cast<float>(static_cast<int32_t>(readU32(word, 0u))) / 16.0f - origin;
            const float py = static_cast<float>(static_cast<int32_t>(readU32(word, 4u))) / 16.0f;
            float dy = py < (top + bottom) * 0.5f ? movesDy : movesDyFoot;
            if (hasFrameBox)
            {
                // each vertex is at a corner of the piece's box: moved to the same corner of the new box
                const bool atLeft = px < (left + right) * 0.5f, atTop = py < (top + bottom) * 0.5f;
                px = atLeft ? frameBox[0] : frameBox[1];
                dy = (atTop ? frameBox[2] : frameBox[3]) - py;
            }
            // a tab's pieces (its ends and middle) meet on whole pixels: on a fraction of a pixel (16:9 puts the tabs'
            // joints a quarter in) both pieces' textures fade at the joint and a gap shows; so do the Moves page's middle
            // joints, its divider and the bars' ends at the joints (the middle column of the frame)
            const bool wholePixel = startTab || (hasFrameBox && px > kMovesMiddleLeft - 1.0f && px < kMovesMiddleLeft + 41.0f);
            const float x = ((wholePixel ? std::round(place(px)) : place(px)) + origin) * 16.0f;
            if (dy != 0.0f)
            {
                const int32_t y = static_cast<int32_t>(readU32(word, 4u)) + static_cast<int32_t>(std::lround(dy * 16.0f));
                std::memcpy(word + 4, &y, sizeof(y));
            }
            const uint32_t fixed = static_cast<uint32_t>(std::lround(x));
            std::memcpy(word, &fixed, sizeof(fixed));
        }
    }

    // The movies keep 4:3 in a wide picture, as on a 4:3 screen: the movie frame (0x272740, one textured GS sprite
    // about the frame's centre) writes its two corners as XYZ2 through sceGifPkAddGsAD (0x384FE0: packet, register,
    // data); inside it, their x is squeezed about the centre (0x8000, 1/16 pixel) as the 2D box is
    GuestHook g_movieFrameHook{0x00272740u, 0x00272A68u, 0x3C030050u, "the movie frame drawing", nullptr, 0u};
    GuestHook g_gifAdHook{0x00384FE0u, 0x00385008u, 0x8C820000u, "the GIF register write", nullptr, 0u};
    bool g_inMovieFrame = false;
    void movieFrameBefore(uint8_t *, R5900Context *) { g_inMovieFrame = true; }
    void movieFrameAfter(uint8_t *, R5900Context *) { g_inMovieFrame = false; }
    void gifAdBefore(uint8_t *rdram, R5900Context *ctx)
    {
        if (!g_inMovieFrame || getRegU32(ctx, 5) != 5u) // XYZ2
            return;
        const float k = wideAnchor(rdram, 0.0f, 1.0f).first;
        if (k == 1.0f)
            return;
        const uint64_t data = static_cast<uint64_t>(_mm_cvtsi128_si64(ctx->r[6]));
        const float x = static_cast<float>(data & 0xFFFFu);
        const uint64_t squeezed = static_cast<uint64_t>(std::clamp(std::lround(32768.0f + (x - 32768.0f) * k), 0L, 0xFFFFL));
        ctx->r[6] = _mm_set_epi64x(0, static_cast<int64_t>((data & ~0xFFFFull) | squeezed));
    }
    void gifAdAfter(uint8_t *, R5900Context *) {}

    void rectBefore(uint8_t *rdram, R5900Context *ctx)
    {
        const float x0 = static_cast<float>(static_cast<int32_t>(getRegU32(ctx, 4)));
        const float x1 = static_cast<float>(static_cast<int32_t>(getRegU32(ctx, 6)));
        const float y0 = static_cast<float>(static_cast<int32_t>(getRegU32(ctx, 5)));
        const float y1 = static_cast<float>(static_cast<int32_t>(getRegU32(ctx, 7)));
        // centred 2D: a solid rectangle across the screen (a clear, a fade) keeps the whole picture's width, so the
        // margins beside the 4:3 box are cleared too (squeezed, they kept old pictures beside the main menu)
        const float screenWidth = static_cast<float>(static_cast<int32_t>(readU32(rdram, kScreenWidthAddress)));
        if (g_wideCenter && std::fabs(x1 - x0) >= screenWidth * 0.95f)
            return;
        if (g_inMessageBand)
        {
            // the band's narrower fills keep the edge of their side (see g_messageBandHook)
            const float k = wideAnchor(rdram, 0.0f, 1.0f).first;
            if (k == 1.0f)
                return;
            const float b = (x0 + x1) * 0.5f < screenWidth * 0.5f ? 0.0f : screenWidth * (1.0f - k);
            ctx->r[4] = _mm_set_epi64x(0, static_cast<int64_t>(std::lround(x0 * k + b)));
            ctx->r[6] = _mm_set_epi64x(0, static_cast<int64_t>(std::lround(x1 * k + b)));
            return;
        }
        const WideRegion *region = wideRegionOf(std::min(x0, x1), std::max(x0, x1), std::min(y0, y1), std::max(y0, y1));
        const std::pair<float, float> anchor = region ? region->anchor : wideAnchor(rdram, std::min(x0, x1), std::max(x0, x1));
        if (anchor.first == 1.0f)
            return;
        if (region && region->stretch)
        {
            // each end where the bar's stretch puts it (a health fill keeps its share of the bar)
            ctx->r[4] = _mm_set_epi64x(0, static_cast<int64_t>(std::lround(topStretchX(anchor.first, screenWidth, x0))));
            ctx->r[6] = _mm_set_epi64x(0, static_cast<int64_t>(std::lround(topStretchX(anchor.first, screenWidth, x1))));
            return;
        }
        ctx->r[4] = _mm_set_epi64x(0, static_cast<int64_t>(std::lround(x0 * anchor.first + anchor.second)));
        ctx->r[6] = _mm_set_epi64x(0, static_cast<int64_t>(std::lround(x1 * anchor.first + anchor.second)));
    }
    void rectAfter(uint8_t *, R5900Context *) {}

    // the loading screen's bar, drawn about the centre of the screen on the 4:3 picture: squeezed with it (only the
    // bar's calls: the sprite is the immediate drawing's, which other code may use)
    void centreSpriteBefore(uint8_t *rdram, R5900Context *ctx)
    {
        const uint32_t caller = getRegU32(ctx, 31);
        if (caller < 0x0024BA10u || caller >= 0x0024BC60u)
            return;
        const float k = wideAnchor(rdram, 0.0f, 1.0f).first;
        if (k == 1.0f)
            return;
        const int32_t x0 = static_cast<int32_t>(getRegU32(ctx, 4)), x1 = static_cast<int32_t>(getRegU32(ctx, 6));
        ctx->r[4] = _mm_set_epi64x(0, static_cast<int64_t>(std::lround(x0 * k)));
        ctx->r[6] = _mm_set_epi64x(0, static_cast<int64_t>(std::lround(x1 * k)));
    }

    // MKSM_UNLOCK_ALL=1 (for tests, such as the widescreen pass of the Versus screen): every character of the character
    // select is unlocked. The select's setup (0x13B4C8) reads, for each of its 8 slots (table 0x4B0A10: state, name
    // text, character id), the character's bit in the unlock words at 0x5D8580 (masks at 0x4D9B18, 1 << (id & 31));
    // the bits are set just before it. They stay in memory, so a save made afterwards keeps them.
    GuestHook g_selectSetupHook{0x0013B4C8u, 0x0013BA80u, 0x27BDFF30u, "the character select setup", nullptr, 0u};
    void selectSetupBefore(uint8_t *rdram, R5900Context *)
    {
        for (uint32_t slot = 0; slot < 8u; ++slot)
        {
            const uint32_t id = readU32(rdram, 0x004B0A10u + slot * 12u + 8u);
            if (id >= 256u)
                continue;
            uint8_t *word = rdram + 0x005D8580u + (id / 32u) * 4u;
            const uint32_t value = readU32(rdram, 0x005D8580u + (id / 32u) * 4u) | (1u << (id & 31u));
            std::memcpy(word, &value, sizeof(value));
        }
    }

    // A progressive picture for the native renderer, made by the game itself. The game draws 640x224 fields and puts
    // every other one half a field line lower, which a TV interleaves: BuildProjectionMatrices 0x24A0C8 adds 0.5 to the
    // projection's y offset (0x4F4E04) when the frame parity 0x4F5038 is odd, unless 0x661B9C (read nowhere else: the
    // developers' switch) or 0x67BA58 is set; the text 0x37E4B8 moves its glyphs 8/16 of a pixel down when the parity
    // is even, the other phase; the screen copies of the wave and swirl effects (0x22A540, 0x22A8A8) take the parity
    // as their `interlace` argument (a1). The native renderer shows each field at full height, one picture a frame, so
    // these offsets made the picture bob a line every frame; lining the pictures up afterwards depended on guessing
    // each picture's field (a late frame got the other one). Here the offsets are not made: 0x661B9C is set, the copies
    // are told the screen is not interlaced, and the text reads an odd parity while it is built (with the guest's
    // interrupts deferred, as its DI would: the GS signal handler reads the parity to kick the texture streams).
    // Only with the native renderer and MKSM_PROGRESSIVE=1 (with PS2X_NATIVE_FIELD_SHIFT=0); MKSM_FRAME_MODE=1 also
    // switches the game to its frame mode (below).
    constexpr uint32_t kFrameParity = 0x004F5038u;
    constexpr uint32_t kNoHalfLineOffset = 0x00661B9Cu;
    GuestHook g_projectionHook{0x0024A0C8u, 0x0024A990u, 0x27BDFEE0u, "the projection matrices", nullptr, 0u};
    GuestHook g_screenCopyHook{0x0022A540u, 0x0022A8A8u, 0x27BDFF60u, "the screen copy packet", nullptr, 0u};
    GuestHook g_rotatedCopyHook{0x0022A8A8u, 0x0022AFA0u, 0x27BDFEA0u, "the rotated screen copy packet", nullptr, 0u};
    GuestHook g_textFlushHook{0x0037E4B8u, 0x0037E878u, 0x27BDFED0u, "the text packet", nullptr, 0u};
    bool g_textParityForced = false;
    uint32_t g_textSavedStatus = 0u;

    void projectionBefore(uint8_t *rdram, R5900Context *) { writeU32(rdram, kNoHalfLineOffset, 1u); }
    void noAfter(uint8_t *, R5900Context *) {}
    void screenCopyBefore(uint8_t *, R5900Context *ctx) { ctx->r[5] = _mm_set_epi64x(0, 0); }
    void textFlushBefore(uint8_t *rdram, R5900Context *ctx)
    {
        g_textParityForced = readU32(rdram, kFrameParity) == 0u;
        if (!g_textParityForced)
            return;
        g_textSavedStatus = ctx->cop0_status;
        ctx->cop0_status &= ~0x10000u; // Status.EIE: the scheduler holds interrupts while it is clear
        writeU32(rdram, kFrameParity, 1u);
    }
    void textFlushAfter(uint8_t *rdram, R5900Context *ctx)
    {
        if (!g_textParityForced)
            return;
        g_textParityForced = false;
        writeU32(rdram, kFrameParity, 0u);
        ctx->cop0_status = (ctx->cop0_status & ~0x10000u) | (g_textSavedStatus & 0x10000u);
    }

    // The display set-up 0x274030 (screen object 0x67BA58, PAL flag, frame flag, full-height flag): the game calls it
    // with (obj, pal, 0, 0), field mode (sceGsResetGraph's ffmd 1, 640x224 buffers). Its own other path, (obj, pal, 1, 1), sets the
    // screen object's +0 and +4: FRAME mode (ffmd 0), full-height 640x448 buffers with a 16-bit depth buffer, the
    // projection twice as tall without the half-line offset (0x24A0C8), the loading bar at full height (0x24BA10).
    // That is the progressive picture: every frame drawn whole, the same lines every time.
    GuestHook g_displaySetupHook{0x00274030u, 0x00274308u, 0x27BDFFB0u, "the display set-up", nullptr, 0u};
    void displaySetupBefore(uint8_t *, R5900Context *ctx)
    {
        std::fprintf(stderr, "[mksm] progressive: display set-up (%u, %u) made frame mode (1, 1)\n",
                     getRegU32(ctx, 6), getRegU32(ctx, 7));
        ctx->r[6] = _mm_set_epi64x(0, 1);
        ctx->r[7] = _mm_set_epi64x(0, 1);
    }

    void installProgressive(PS2Runtime &runtime)
    {
        const char *backend = std::getenv("PS2X_GS_BACKEND");
        if (!backend || std::strcmp(backend, "native") != 0)
            return;
        // an experiment, off by default (2026-12-13: the menu background still flickered, its 448-line picture drawn
        // into 224-line fields; frame mode stalled the game): the native renderer lines the fields up afterwards
        const char *mode = std::getenv("MKSM_PROGRESSIVE");
        if (!(mode && std::strcmp(mode, "1") == 0))
            return;
        const char *frameMode = std::getenv("MKSM_FRAME_MODE"); // opt-in: the front end's 2D is laid out for fields
        if (frameMode && std::strcmp(frameMode, "1") == 0)
            installGuestHook(runtime, g_displaySetupHook, displaySetupBefore, noAfter);
        const bool ok =
            installGuestHook(runtime, g_projectionHook, projectionBefore, noAfter) &&
            installGuestHook(runtime, g_screenCopyHook, screenCopyBefore, noAfter) &&
            installGuestHook(runtime, g_rotatedCopyHook, screenCopyBefore, noAfter) &&
            installGuestHook(runtime, g_textFlushHook, textFlushBefore, textFlushAfter);
        std::fprintf(stderr, "[mksm] progressive: %s\n",
                     ok ? "the game draws every field at the same place" : "not installed (a function differs)");
    }

    void installUnlockAll(PS2Runtime &runtime)
    {
        const char *unlock = std::getenv("MKSM_UNLOCK_ALL");
        if (!unlock || std::strcmp(unlock, "1") != 0)
            return;
        installGuestHook(runtime, g_selectSetupHook, selectSetupBefore, rectAfter);
        std::fprintf(stderr, "[mksm] every character of the character select is unlocked (MKSM_UNLOCK_ALL=1)\n");
    }

    // the font's queue (the wide 2D's text sides, the mouse's rows of Load Game and the No/Yes dialog): always
    void installFontLines(PS2Runtime &runtime)
    {
        installGuestHook(runtime, g_fontQueueHook, fontQueueBefore, fontQueueAfter);
        installGuestHook(runtime, g_loadGameDrawHook, loadGameDrawBefore, loadGameDrawAfter);
        installGuestHook(runtime, g_dialogDrawHook, dialogDrawBefore, dialogDrawAfter);
        installGuestHook(runtime, g_saveSlotDrawHook, saveSlotDrawBefore, saveSlotDrawAfter);
        installGuestHook(runtime, g_questionLoopHook, questionLoopBefore, questionLoopAfter);
        installGuestHook(runtime, g_startMenuHook, startMenuBefore, startMenuAfter);
        installGuestHook(runtime, g_movesListHook, movesListBefore, movesListAfter);
    }

    void setCinematicBars(bool shown)
    {
        g_cinematicBars = shown;
        std::fprintf(stderr, "[mksm] the cutscenes %s their cinematic bars\n", shown ? "with" : "without");
    }

    void installWide2d(PS2Runtime &runtime)
    {
        const char *bars = std::getenv("MKSM_CINEMATIC_BARS");
        g_cinematicBars = bars && *bars == '1'; // unset: the default, 0 (settings.ini sets only what differs)
        if (!g_cinematicBars)
            std::fprintf(stderr, "[mksm] the cutscenes without their cinematic bars\n");
        if (!g_wide2d)
        {
            // the bars are skipped in the sprite drawing; the PC Settings row can take them off while the game runs
            const char *pc = std::getenv("MKSM_PC_OPTIONS");
            if (!g_cinematicBars || !(pc && std::strcmp(pc, "0") == 0))
                installGuestHook(runtime, g_spriteHook, spriteBefore, spriteAfter);
            return;
        }
        installGuestHook(runtime, g_glyphHook, glyphBefore, glyphAfter);
        installGuestHook(runtime, g_fontFlushHook, fontFlushBefore, fontFlushAfter);
        installGuestHook(runtime, g_fontEntryHook, fontEntryBefore, fontEntryAfter);
        installGuestHook(runtime, g_hudText1Hook, hudWidgetBefore, hudWidgetAfter);
        installGuestHook(runtime, g_hudText2Hook, hudWidgetBefore, hudWidgetAfter);
        installGuestHook(runtime, g_hudText3Hook, hudWidgetBefore, hudWidgetAfter);
        installGuestHook(runtime, g_hudText4Hook, hudWidgetBefore, hudWidgetAfter);
        installGuestHook(runtime, g_hudBarHook, hudBarBefore, hudWidgetAfter);
        installGuestHook(runtime, g_messageTextHook, messageTextBefore, hudWidgetAfter);
        installGuestHook(runtime, g_spriteHook, spriteBefore, spriteAfter);
        installGuestHook(runtime, g_panelHook, panelBefore, panelAfter);
        installGuestHook(runtime, g_spriteAllocHook, spriteAllocBefore, spriteAllocAfter);
        installGuestHook(runtime, g_messageBandHook, messageBandBefore, messageBandAfter);
        installGuestHook(runtime, g_spriteListHook, spriteListBefore, spriteListAfter);
        installGuestHook(runtime, g_spriteLayerHook, spriteListBefore, spriteListAfter);
        installGuestHook(runtime, g_rectHook, rectBefore, rectAfter);
        installGuestHook(runtime, g_scissorHook, scissorBefore, scissorAfter);
        installGuestHook(runtime, g_movieFrameHook, movieFrameBefore, movieFrameAfter);
        installGuestHook(runtime, g_gifAdHook, gifAdBefore, gifAdAfter);
        installGuestHook(runtime, g_boxRectHook, rectBefore, rectAfter);
        installGuestHook(runtime, g_centreSpriteHook, centreSpriteBefore, rectAfter);
    }

    void installFontLabels(PS2Runtime &runtime)
    {
        const char *trace = std::getenv("MKSM_TRACE_LABELS");
        g_traceLabels = trace && std::atoi(trace) != 0;
        const char *labels = std::getenv("MKSM_FONT_LABELS");
        g_fontLabels = !(labels && std::strcmp(labels, "0") == 0);
        const char *pc = std::getenv("MKSM_PC_OPTIONS");
        g_fePc = !(pc && std::strcmp(pc, "0") == 0);
        if (const char *tune = std::getenv("MKSM_LABEL_TUNE")) // scale,title scale,row y,title y (calibration)
            std::sscanf(tune, "%f,%f,%f,%f", &g_labelScale, &g_labelTitleScale, &g_labelNudgeY, &g_labelTitleNudgeY);
        const char *continueFlag = std::getenv("MKSM_CONTINUE");
        const bool wantContinue = !(continueFlag && std::strcmp(continueFlag, "0") == 0);
        if (!g_traceLabels && !g_fontLabels && !g_fePc && !wantContinue && !g_wide2d)
            return;
        g_labelText = runtime.guestMalloc(kLabelTextSlots * kLabelTextSlotSize, 16u);
        g_feStateWord = runtime.guestMalloc(16u, 16u);
        if (g_labelText == 0u || g_feStateWord == 0u)
            g_fontLabels = g_fePc = false;
        if (!installGuestHook(runtime, g_shapeDrawHook, shapeDrawBefore, shapeDrawAfter))
            return;
        installGuestHook(runtime, g_backdropHook, backdropBefore, backdropAfter); // the cover and the label frames
        if (wantContinue && g_labelText != 0u && g_feStateWord != 0u)
            installContinue(runtime);
        if ((g_fePc || g_mmOn) && !installGuestHook(runtime, g_screenRenderHook, screenRenderBefore, screenRenderAfter))
            g_fePc = g_mmOn = false;
        if (g_fePc && (!installGuestHook(runtime, g_optionsUpdateHook, optionsUpdateBefore, optionsUpdateAfter) ||
                       !installGuestHook(runtime, g_optionsOverlayHook, optionsOverlayWrapper)))
            g_fePc = false;
        if (g_traceLabels)
            std::fprintf(stderr, "[mksm-labels] tracing the front end's clip bitmaps\n");
        if (g_fontLabels)
            std::fprintf(stderr, "[mksm] menu labels drawn in the font (%zu pictures known)\n", std::size(kMenuLabels));
        if (g_fePc)
            std::fprintf(stderr, "[mksm] Options: a PC Settings row and page\n");
    }

    // PS2X_TRACE_AUDIO=1 (with the runtime's own [ps2x-audio] line about the output ring): every five seconds, how the
    // sound unit's data side fared ([ps2x-audio] spu2): blocks fetched from the drivers' ADMA rings, the blocks that
    // repeated a non-silent block of the same slot (the driver had not refilled it), the holds of the paced IOP and
    // the holds given up, with the frames displayed in those seconds. Repeated blocks with the crackle point at a late
    // feed (docs/research/2026-12-08-sound-crackle.md).
    void spu2TraceLoop(PS2Runtime *runtime)
    {
        static const char *const kNames[] = {"blocks_fetched", "repeated_blocks", "holds", "hold_timeouts",
                                             "input_interrupts"};
        constexpr size_t kCount = sizeof(kNames) / sizeof(kNames[0]);
        uint64_t last[kCount] = {};
        uint64_t lastFrames = ps2_frame_counter::displayedFrames();
        bool primed = false;
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::seconds(5));
            uint64_t now[kCount] = {};
            const ps2x::iop::DebugSnapshot snapshot = runtime->iopDebugSnapshot();
            for (const ps2x::iop::DebugService &service : snapshot.services)
            {
                if (service.name != "spu2")
                    continue;
                for (const ps2x::iop::DebugMetric &metric : service.metrics)
                    for (size_t i = 0; i < kCount; ++i)
                        if (metric.name == kNames[i])
                            now[i] = metric.value;
            }
            const uint64_t frames = ps2_frame_counter::displayedFrames();
            if (primed)
                std::fprintf(stderr,
                             "[ps2x-audio] spu2: fetched=%llu repeated=%llu holds=%llu hold_timeouts=%llu "
                             "interrupts=%llu, %.1f frames a second\n",
                             static_cast<unsigned long long>(now[0] - last[0]),
                             static_cast<unsigned long long>(now[1] - last[1]),
                             static_cast<unsigned long long>(now[2] - last[2]),
                             static_cast<unsigned long long>(now[3] - last[3]),
                             static_cast<unsigned long long>(now[4] - last[4]),
                             static_cast<double>(frames - lastFrames) / 5.0);
            std::memcpy(last, now, sizeof(last));
            lastFrames = frames;
            primed = true;
        }
    }

    void installSpu2Trace(PS2Runtime &runtime)
    {
        const char *flag = std::getenv("PS2X_TRACE_AUDIO");
        if (flag && *flag == '1')
            std::thread(spu2TraceLoop, &runtime).detach();
    }

    // MKSM_ISO=<path>: the disc image for the sector reads the game does outside the files extracted into game\
    // (the runtime serves sceCdRead from the registered files first, then from this image).
    void configureDiscImage()
    {
        const char *iso = std::getenv("MKSM_ISO");
        if (!iso || !*iso)
            return;
        PS2Runtime::IoPaths paths = PS2Runtime::getIoPaths();
        paths.cdImage = std::filesystem::path(iso);
        PS2Runtime::setIoPaths(paths);
        std::fprintf(stderr, "[mksm] disc image: %s\n", iso);
    }

    // The game's own NTSC mode, 60 fields a second, by default; MKSM_VIDEO=pal keeps the disc's PAL mode (50 Hz). The
    // PAL disc keeps the NTSC build's code: its boot function stores 1 into the PAL flag (0x4E5CAC, at 0x2132E0), and
    // some 180 places read the flag (the video mode sceGsResetGraph gets, 3 or 2, the field height and the rest). The
    // flag is cleared right after that store, in the call that follows it (sub_00476C38, an allocation, called from
    // 0x2132E4), so the game starts in NTSC mode; SetGsCrt's mode then gives the 60 Hz vertical blank
    // (patches/0027).
    constexpr uint32_t kPalFlagAddress = 0x004E5CACu;
    constexpr uint32_t kAfterPalFlagFunction = 0x00476C38u;
    constexpr uint32_t kAfterPalFlagReturn = 0x002132ECu; // 0x2132E4 + 8
    constexpr uint32_t kPalFlagStore = 0x002132E0u;
    constexpr uint32_t kPalFlagStoreWord = 0xAFC25CACu; // sw $v0, 0x5CAC($fp)
    PS2Runtime::RecompiledFunction g_originalAfterPalFlag = nullptr;

    void ntscAfterPalFlag(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (getRegU32(ctx, 31) == kAfterPalFlagReturn && readU32(rdram, kPalFlagAddress) != 0u)
        {
            writeU32(rdram, kPalFlagAddress, 0u);
            std::fprintf(stderr, "[mksm] NTSC mode: the PAL flag is cleared\n");
        }
        g_originalAfterPalFlag(rdram, ctx, runtime);
    }

    void configureVideoMode(PS2Runtime &runtime)
    {
        const char *setting = std::getenv("MKSM_VIDEO");
        if (setting && std::strcmp(setting, "pal") == 0)
        {
            std::fprintf(stderr, "[mksm] MKSM_VIDEO=pal: the disc's PAL mode (50 Hz)\n");
            return;
        }
        if (readU32(runtime.memory().getRDRAM(), kPalFlagStore) != kPalFlagStoreWord)
        {
            std::fprintf(stderr, "[mksm] NTSC mode: unexpected code at 0x%06X, the game stays PAL\n", kPalFlagStore);
            return;
        }
        g_originalAfterPalFlag = runtime.lookupFunction(kAfterPalFlagFunction);
        if (!g_originalAfterPalFlag || !runtime.replaceFunction(kAfterPalFlagFunction, ntscAfterPalFlag))
        {
            std::fprintf(stderr, "[mksm] NTSC mode: sub_%08X not found, the game stays PAL\n", kAfterPalFlagFunction);
            return;
        }
        std::fprintf(stderr, "[mksm] the game's NTSC mode (60 Hz; MKSM_VIDEO=pal for the disc's 50 Hz)\n");
    }

    // MKSM_DEBUG_MENU=1: the pause menu's Continue opens the game's own debug menu instead, as the "Debug Menu" option
    // of ermaccer's MKSMHook does on the US release (it rewrites the menu entry at 0x4C6FD8 to text 0x19F, handler
    // 0x1AAE80). On the PAL disc the same table is at 0x4C72C8 (Continue: text 0x1A4, handler 0x1AA9C0, which sets
    // the resume flag) and the code lies 0x2D0 bytes higher: the debug menu's handler is 0x1AB150 (it builds a menu
    // from 0x4C7690). The table is static data, so it is rewritten once, after the ELF is loaded.
    constexpr uint32_t kPauseMenuEntry = 0x004C72C8u;
    constexpr uint32_t kContinueText = 0x1A4u;
    constexpr uint32_t kContinueHandler = 0x001AA9C0u;
    constexpr uint32_t kDebugMenuText = 0x19Fu;
    constexpr uint32_t kDebugMenuHandler = 0x001AB150u;

    // whether the pause menu's first entry is the game's Continue or the debug menu put there (also by the hook
    // menu's "Debug Menu" row, its section below)
    bool pauseEntryKnown(PS2Runtime &runtime)
    {
        const uint8_t *rdram = runtime.memory().getRDRAM();
        const uint32_t text = readU32(rdram, kPauseMenuEntry), handler = readU32(rdram, kPauseMenuEntry + 4u);
        return runtime.lookupFunction(kDebugMenuHandler) &&
               ((text == kContinueText && handler == kContinueHandler) ||
                (text == kDebugMenuText && handler == kDebugMenuHandler));
    }

    bool pauseEntryIsDebugMenu(const uint8_t *rdram) { return readU32(rdram, kPauseMenuEntry) == kDebugMenuText; }

    void setPauseEntryDebugMenu(uint8_t *rdram, bool debug)
    {
        writeU32(rdram, kPauseMenuEntry, debug ? kDebugMenuText : kContinueText);
        writeU32(rdram, kPauseMenuEntry + 4u, debug ? kDebugMenuHandler : kContinueHandler);
    }

    void configureDebugMenu(PS2Runtime &runtime)
    {
        const char *setting = std::getenv("MKSM_DEBUG_MENU");
        if (!setting || *setting == '0')
            return;
        uint8_t *rdram = runtime.memory().getRDRAM();
        if (!pauseEntryKnown(runtime))
        {
            std::fprintf(stderr, "[mksm] MKSM_DEBUG_MENU: the pause menu entry at 0x%06X is not the expected one\n",
                         kPauseMenuEntry);
            return;
        }
        setPauseEntryDebugMenu(rdram, true);
        std::fprintf(stderr, "[mksm] MKSM_DEBUG_MENU: the pause menu's Continue opens the debug menu\n");
    }

    // The room being played, every time it changes: told to the HD textures (ps2xTextureReplacementsScene: the pictures
    // a room used are loaded ahead when it is entered again, during its loading screen), and with MKSM_TRACE_ROOM=1
    // logged ([mksm-room]): the map number the room manager
    // (0x5E32C0) holds at +4 and the room's name from the room table (0x4E1260, one record pointer per map number,
    // counted from 0: the record keeps its number at +0x48 and its name at +0x1C), with the time since the start; a host thread polls it every 100 ms. Map Select and the room pass
    // label rooms by their place in a list; this tells which room actually loaded.
    constexpr uint32_t kRoomManager = 0x005E32C0u;
    constexpr uint32_t kRoomTable = 0x004E1260u;
    // The game's mode, polled with the room: the preferences object (*0x4D8E70, the getter 0x1DA828) keeps it at
    // +0x88, 0 one player, 1 Ko-op, 2 Versus (set by 0x166330); told to the pad (patches/0112: with one gamepad, it
    // plays player 2 in Ko-op and Versus).
    constexpr uint32_t kPreferencesPointer = 0x004D8E70u;

    std::string guestString(const uint8_t *rdram, uint32_t address, size_t limit = 64)
    {
        std::string text;
        if (address < 0x00100000u || address >= 0x02000000u)
            return text;
        for (size_t i = 0; i < limit; ++i)
        {
            const char c = static_cast<char>(rdram[(address + i) & 0x1FFFFFFFu]);
            if (c == 0)
                break;
            text.push_back(c >= 32 && c < 127 ? c : '?');
        }
        return text;
    }

    // Discord's Rich Presence (presence_state.h, z_discord_presence.cpp), read with the room while the presence runs:
    // the front end runs while *0x52B01C is 1 (its loop 0x141648, state 8 of the game state machine 0x5E12C8, calls
    // 0x129148 while it is; set by 0x378328, cleared when a start callback leaves the screen stack); the heroes are the
    // record's +0xCC (player 1) and +0xD0 (player 2) character ids (the start callbacks 0x131028, 0x12FDF0, 0x12FED8
    // write them; in one-player play +0xD0 is the unseen monk), named by the game text 0x67C + id; the level by the
    // room (mksm_presence::levelOfRoom), else the room table's name. Map 0 is also the value before any room loads: play only after the front end.
    constexpr uint32_t kFrontEndRunning = 0x0052B01Cu;

    // The boss fight, for the presence's boss line (BossTracker, presence_state.h). The game's boss bar (the HUD
    // callback 0x189A80, layout table 0x4C00E8) asks its finder 0x189910 each frame for the boss, stores the record's
    // index at 0x4C11EC (a half word, -1 for none) and draws it with the HUD on (*0x4BBDC8), not at "finish him" and
    // once hit (its health under its top). Its callback is wrapped: after it, the boss it shows (with the same tests)
    // is noted with the time; the callback does not run in the cutscenes, and the game shows no bar for a boss turned
    // ally (Sub-Zero after his fight). The records: the n-th (1 and 2 the players, the finder looks at 1..13) is
    // the pointer at 0x67C89C + n * 0xC (0x283E08 on the list 0x67C890; the bar shows record index + 1), the type at
    // +0x1E0E (named by the game text 0x67C + type), shown +0x70 0, the actor at +0x210 with its health at +0x398 and
    // its top at +0x3A0; "finish him": health 1 with the bit 0x400000 of the word at *(actor + 0xE0) + 0x10. Whether
    // the bar is drawn is the game's own decision: its sprite (the callback's argument) shown (+0x70 0) after it.
    constexpr uint32_t kBossBarCallback = 0x00189A80u, kBossBarIndex = 0x004C11ECu, kHudOn = 0x004BBDC8u;
    constexpr uint32_t kCharacterList = 0x0067C89Cu, kCharacterListStep = 0xCu;
    PS2Runtime::RecompiledFunction g_originalBossBar = nullptr;
    std::atomic<uint32_t> g_bossBarType{0};      // the type the bar showed last
    std::atomic<int64_t> g_bossBarAt{0};         // when (menuClockMs)

    struct BossRecord
    {
        uint16_t type = 0;
        bool shown = false;
        int32_t health = 0, top = 0;
        bool finish = false;
    };
    bool readBossRecord(const uint8_t *rdram, uint32_t index, BossRecord &out)
    {
        if (index >= 20u)
            return false;
        const uint32_t rec = readU32(rdram, kCharacterList + index * kCharacterListStep);
        if (rec < 0x00100000u || rec >= 0x02000000u - 0x3400u)
            return false;
        std::memcpy(&out.type, rdram + rec + 0x1E0Eu, sizeof(out.type));
        const uint32_t actor = readU32(rdram, rec + 0x210u);
        if (rdram[rec + 0x276Au] != 0u || actor < 0x00100000u || actor >= 0x02000000u)
            return false;
        out.shown = rdram[rec + 0x70u] == 0u;
        out.health = static_cast<int32_t>(readU32(rdram, actor + 0x398u));
        out.top = static_cast<int32_t>(readU32(rdram, actor + 0x3A0u));
        const uint32_t flags = readU32(rdram, actor + 0xE0u);
        out.finish = out.health == 1 && flags >= 0x00100000u && flags < 0x02000000u &&
                     (readU32(rdram, flags + 0x10u) & 0x00400000u) != 0u;
        return true;
    }

    void bossBarWatched(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t sprite = getRegU32(ctx, 4);
        g_originalBossBar(rdram, ctx, runtime);
        int16_t index = -1;
        std::memcpy(&index, rdram + kBossBarIndex, sizeof(index));
        BossRecord boss;
        static const bool trace = std::getenv("MKSM_TRACE_DISCORD") != nullptr;
        if (trace)
        {
            static std::string last;
            BossRecord r;
            const bool read = index >= 0 && readBossRecord(rdram, static_cast<uint32_t>(index) + 1u, r);
            const bool drawn = sprite >= 0x00100000u && sprite < 0x02000000u && rdram[sprite + 0x70u] == 0u;
            char line[200];
            std::snprintf(line, sizeof line, "bar %s: index %d%s type 0x%02X health %d/%d finish %d",
                          drawn ? "drawn" : "hidden", index, read ? "" : " (no record)", r.type, r.health, r.top,
                          r.finish ? 1 : 0);
            if (last != line)
                std::fprintf(stderr, "[mksm-boss] %s\n", line), last = line;
        }
        if (index >= 0 && sprite >= 0x00100000u && sprite < 0x02000000u && rdram[sprite + 0x70u] == 0u &&
            readBossRecord(rdram, static_cast<uint32_t>(index) + 1u, boss))
        {
            g_bossBarType = boss.type;
            g_bossBarAt = menuClockMs();
        }
    }

    void installBossBarWatch(PS2Runtime &runtime)
    {
        g_originalBossBar = runtime.lookupFunction(kBossBarCallback);
        if (!g_originalBossBar || !runtime.replaceFunction(kBossBarCallback, bossBarWatched))
            std::fprintf(stderr, "[mksm] the boss bar could not be watched (no boss in Discord's presence)\n");
    }

    // The fatality level, 0..3 (the HUD's marks around the portrait, each in a socket ring: one ring picture per
    // level, 0x1D + level - 1, drawn by 0x17C748). The script action "setfatalitylevel" (0x1282D0, the Multality and
    // Brutality coins) adds to it without a limit, and the save keeps it: at 4 and more no ring picture matches, the
    // three marks stand bare beside the portrait for good (the user, 2026-12-17, after a multality; the PS2 game does
    // the same). The setter 0x1DA258 (a0 the character record, a1 the level) keeps it at 3 at most, and the room
    // watcher brings a stored level above 3 back (a save already written so), both players' (state + 0x4BE0 + 0x60 p).
    constexpr uint32_t kFatalityLevelSetter = 0x001DA258u;
    constexpr int32_t kFatalityLevelTop = 3;
    PS2Runtime::RecompiledFunction g_originalFatalityLevelSet = nullptr;

    void fatalityLevelSet(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const int32_t level = static_cast<int32_t>(getRegU32(ctx, 5));
        if (level > kFatalityLevelTop)
        {
            std::fprintf(stderr, "[mksm-fatality] level %d kept at %d\n", level, kFatalityLevelTop);
            ctx->r[5] = _mm_set_epi64x(0, kFatalityLevelTop);
        }
        g_originalFatalityLevelSet(rdram, ctx, runtime);
    }

    void fatalityLevelRepair(uint8_t *rdram)
    {
        const uint32_t state = readU32(rdram, 0x004D8E70u);
        if (state < 0x00100000u || state >= 0x02000000u - 0x4D00u)
            return;
        for (uint32_t player = 0u; player < 2u; ++player)
        {
            const uint32_t address = state + 0x4BE0u + 0x60u * player;
            const int32_t level = static_cast<int32_t>(readU32(rdram, address));
            if (level > kFatalityLevelTop && level < 1000)
            {
                std::fprintf(stderr, "[mksm-fatality] player %u's stored level %d set back to %d\n", player + 1u, level,
                             kFatalityLevelTop);
                const uint32_t top = kFatalityLevelTop;
                std::memcpy(rdram + address, &top, sizeof(top));
            }
        }
    }

    // A freeze at a Versus KO by Sub-Zero's slide (2026-12-18, docs/MKSM.md): 0x2EF228 (the angle from one fighter
    // to another) returned to 0x33C0, the stride of the character records it had just computed, its saved return
    // address (sp + 0x10) read back changed. The guard keeps the return address and sp it was called with; a return
    // outside the game's code goes back there, with a [mksm-guard] line (the slot's value, sp before and after), so
    // the game goes on and the next run tells more. MKSM_FIGHTER_ANGLE_GUARD=0 leaves the function alone.
    GuestHook g_fighterAngleHook{0x002EF228u, 0x002EF4D0u, 0x27BDFF70u, "fighter angle", nullptr, 0u};
    void fighterAngleWrapper(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t ra = getRegU32(ctx, 31), sp = getRegU32(ctx, 29);
        const uint32_t a0 = getRegU32(ctx, 4), a1 = getRegU32(ctx, 5);
        g_fighterAngleHook.original(rdram, ctx, runtime);
        const uint32_t pc = static_cast<uint32_t>(ctx->pc);
        if (pc == ra || (pc >= 0x00100000u && pc < 0x01000000u))
            return; // its return, or a thread switch inside it (resumed later)
        const uint32_t slot = sp >= 0x90u && sp - 0x90u + 0x18u < PS2_RAM_SIZE ? readU32(rdram, sp - 0x90u + 0x10u) : 0u;
        std::fprintf(stderr,
                     "[mksm-guard] fighter angle (a0 %u, a1 %u) returned to 0x%X instead of 0x%X: ra slot 0x%X, sp 0x%X "
                     "then 0x%X; repaired\n",
                     a0, a1, pc, ra, slot, sp, getRegU32(ctx, 29));
        ctx->r[29] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(sp)));
        ctx->r[31] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(ra)));
        ctx->pc = ra;
    }
    void installFighterAngleGuard(PS2Runtime &runtime)
    {
        const char *off = std::getenv("MKSM_FIGHTER_ANGLE_GUARD");
        if (off && std::strcmp(off, "0") == 0)
            return;
        installGuestHook(runtime, g_fighterAngleHook, fighterAngleWrapper);
    }

    void installFatalityLevelLimit(PS2Runtime &runtime)
    {
        g_originalFatalityLevelSet = runtime.lookupFunction(kFatalityLevelSetter);
        if (!g_originalFatalityLevelSet || !runtime.replaceFunction(kFatalityLevelSetter, fatalityLevelSet))
            std::fprintf(stderr, "[mksm] the fatality level setter could not be wrapped\n");
    }

    std::string characterName(uint8_t *rdram, uint32_t type)
    {
        return mksm_presence::titleCase(mksm_presence::fromGameText(gameText(rdram, kCharacterNames + type)));
    }

    // The bosses being fought now. In a battle a level's script marks with "inbossbattle" (*0x4D8E88, cleared at a
    // room load; such a battle has no generic bar: the finder returns -1 while it is set; Sub-Zero's in Wasteland Map
    // 13), every boss character shown and alive; otherwise the one the game's bar showed in the last half second, and
    // Kitana, Mileena and Jade (0x41..0x43, fought together in the Evil Monastery, with no bar: its meter 0x18ABD8 is
    // the objective's) while one of them is shown, alive and hit, the HUD on. MKSM_TRACE_DISCORD=1 logs the changes
    // ([mksm-boss]: the bar's boss or the scripted battle's, the cutscene).
    constexpr uint32_t kInBossBattle = 0x004D8E88u;
    // present: every boss shown, alive and hit, with or without its bar (the bar hides a while after the last hit)
    std::vector<std::string> bossesFighting(uint8_t *rdram, bool cutscene, bool trace, std::vector<std::string> &present)
    {
        static constexpr uint16_t kBossTypes[] = {0x1E, 0x24, 0x34, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B,
                                                  0x3E, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x47};
        std::vector<std::string> names;
        const bool scripted = readU32(rdram, kInBossBattle) != 0u;
        const bool bar = !scripted && menuClockMs() - g_bossBarAt.load() <= 500;
        std::vector<uint16_t> types;
        if (bar)
            types.push_back(static_cast<uint16_t>(g_bossBarType.load()));
        bool trioHit = false;
        std::vector<uint16_t> trio;
        for (uint32_t i = 3u; i <= 13u; ++i)
        {
            BossRecord boss;
            if (!readBossRecord(rdram, i, boss) || !boss.shown || boss.health <= 0 || boss.finish ||
                std::find(std::begin(kBossTypes), std::end(kBossTypes), boss.type) == std::end(kBossTypes))
                continue;
            if (boss.health < boss.top)
            {
                const std::string name = characterName(rdram, boss.type);
                if (std::find(present.begin(), present.end(), name) == present.end())
                    present.push_back(name);
            }
            if (scripted && std::find(types.begin(), types.end(), boss.type) == types.end())
                types.push_back(boss.type);
            if (!scripted && boss.type >= 0x41u && boss.type <= 0x43u)
            {
                trioHit = trioHit || boss.health < boss.top;
                if (std::find(trio.begin(), trio.end(), boss.type) == trio.end())
                    trio.push_back(boss.type);
            }
        }
        if (trioHit && readU32(rdram, kHudOn) != 0u)
            for (const uint16_t type : trio)
                if (std::find(types.begin(), types.end(), type) == types.end())
                    types.push_back(type);
        for (const uint16_t type : types)
            names.push_back(characterName(rdram, type));
        static std::string lastTrace;
        if (trace)
        {
            std::string line = scripted ? "scripted battle:" : bar ? "bar:" : "no fight";
            for (const std::string &name : names)
                line += " " + name;
            if (cutscene)
                line += ", cutscene";
            if (line != lastTrace)
                std::fprintf(stderr, "[mksm-boss] %s\n", line.c_str()), lastTrace = line;
        }
        return names;
    }
    void presenceWatch(uint8_t *rdram, uint32_t map, uint32_t preferences, uint32_t mode, bool &seenFrontEnd)
    {
        if (!mksm_presence::store().active())
            return;
        const bool frontEnd = readU32(rdram, kFrontEndRunning) == 1u;
        seenFrontEnd = seenFrontEnd || frontEnd;
        // the front end's flag drops before the room is in: the map is still the one before (map 0 at the first
        // start) for a few seconds, so the menus stay until the map changes, or 8 s (a Continue into the same map)
        static uint32_t frontEndMap = 0xFFFFFFFFu;
        static bool wasFrontEnd = false;
        static std::chrono::steady_clock::time_point leftFrontEnd;
        const auto now = std::chrono::steady_clock::now();
        if (frontEnd)
            frontEndMap = map;
        else if (wasFrontEnd)
            leftFrontEnd = now;
        wasFrontEnd = frontEnd;
        const bool loading =
            !frontEnd && seenFrontEnd && map == frontEndMap && now - leftFrontEnd < std::chrono::seconds(8);
        // the loading screen: the game's 2D frame is 512 wide while it is drawn (0x2FAE40), 640 otherwise
        const bool loadingScreen = readU32(rdram, 0x004F500Cu) == 512u;
        std::string area, hero1, hero2;
        if (map < 256u)
        {
            const uint32_t record = readU32(rdram, kRoomTable + 4u * map);
            area = mksm_presence::levelOfRoom(map);
            if (area.empty() && record >= 0x00100000u && record < 0x02000000u)
                area = mksm_presence::placeOfRoom(guestString(rdram, readU32(rdram, record + 0x1Cu)));
        }
        const auto hero = [&](uint32_t offset)
        {
            const uint32_t id = readU32(rdram, preferences + offset);
            return id < 256u ? mksm_presence::titleCase(mksm_presence::fromGameText(gameText(rdram, kCharacterNames + id)))
                              : std::string();
        };
        const bool recordValid = preferences >= 0x00100000u && preferences < 0x02000000u;
        if (recordValid)
            hero1 = hero(0xCCu);
        if (recordValid && mode != 0u)
            hero2 = hero(0xD0u);
        // a Versus mirror match: the players named apart, "Sub-Zero (P1) 1 - 0 Sub-Zero (P2)" (the user, 2026-12-18)
        if (mode == 2u && !hero1.empty() && hero1 == hero2)
        {
            hero1 += " (P1)";
            hero2 += " (P2)";
        }
        // Versus (the user, 2026-12-17): the rounds won in the record *0x4D8E1C (0x1DB120), +0x0C player one's and
        // +0x10 player two's (the HUD's win rings, 0x18ECB8), its state +0x1C (4 a round, 5 its end, 8 the match won:
        // the loser dizzy, the finisher's time, then 5 and 6 as it closes); the matches won, the HUD's "1 WIN", at
        // 0x4A76F4 and 0x4A76F8 (the winner's count goes up, the loser's back to 0). Two rounds win the match: the
        // winner named once its finishing time is over, until the next match's first round
        int wins1 = -1, wins2 = -1, rounds1 = -1, rounds2 = -1;
        uint32_t matchState = 0u;
        if (mode == 2u)
        {
            const uint32_t rounds = readU32(rdram, 0x004D8E1Cu);
            if (rounds >= 0x00100000u && rounds < 0x02000000u)
            {
                const uint32_t a = readU32(rdram, rounds + 0x0Cu), b = readU32(rdram, rounds + 0x10u);
                if (a < 10u && b < 10u)
                    rounds1 = static_cast<int>(a), rounds2 = static_cast<int>(b);
                matchState = readU32(rdram, rounds + 0x1Cu);
            }
            const uint32_t m1 = readU32(rdram, 0x004A76F4u), m2 = readU32(rdram, 0x004A76F8u);
            if (m1 < 1000u && m2 < 1000u)
                wins1 = static_cast<int>(m1), wins2 = static_cast<int>(m2);
        }
        // the rounds kept while the match record is away (on the way out of a match)
        static int lastRounds1 = -1, lastRounds2 = -1;
        if (mode != 2u || frontEnd)
            lastRounds1 = lastRounds2 = -1;
        else if (rounds1 >= 0)
            lastRounds1 = rounds1, lastRounds2 = rounds2;
        else
            rounds1 = lastRounds1, rounds2 = lastRounds2;
        static std::string versusWinner;
        if (mode != 2u || frontEnd || (rounds1 >= 0 && rounds1 < 2 && rounds2 < 2 && matchState >= 1u && matchState <= 4u))
            versusWinner.clear();
        else if (versusWinner.empty() && matchState != 8u && (rounds1 >= 2 || rounds2 >= 2) && rounds1 != rounds2)
            versusWinner = rounds1 > rounds2 ? hero1 : hero2;
        // what the player is doing, in Story and Ko-op play: the boss line, else a cutscene's line (ActivityLines: the cinematic bars up:
        // their slide callback 0x323398 writes 0x51AE9C = 1 while the bar sprite is shown, +0x70 0, and 0 once slid
        // out and hidden; or a movie playing, its player's step in the last half second), else a line of play
        static mksm_presence::BossTracker bosses;
        static const bool traceBoss = std::getenv("MKSM_TRACE_DISCORD") != nullptr;
        std::string activity;
        if (mode <= 2u && !frontEnd && !loading && !loadingScreen)
        {
            // Versus (the user, 2026-12-17): the finishers' lines, the rounds and the match's winner; no boss, play or
            // cutscene line
            const bool versus = mode == 2u;
            // the player alive: health above 0 and not at "finish him" (a boss's finishing scene of the player, before
            // the Game Over, is a cutscene with the player's health 1)
            BossRecord player;
            const bool playerAlive = readBossRecord(rdram, 1u, player) && player.health > 0 && !player.finish;
            if (traceBoss)
            {
                static int lastHealth = -1000, lastFinish = -1;
                if (player.health != lastHealth && (player.health <= 1 || lastHealth <= 1) ||
                    lastFinish != (player.finish ? 1 : 0))
                    std::fprintf(stderr, "[mksm-boss] player health %d/%d finish %d\n", player.health, player.top,
                                 player.finish ? 1 : 0);
                lastHealth = player.health, lastFinish = player.finish ? 1 : 0;
            }
            const bool cutscene = readU32(rdram, 0x0051AE9Cu) != 0u;
            static uint32_t fightRoom = 0xFFFFFFFFu;
            if (map != fightRoom)
            {
                bosses.roomChanged();
                fightRoom = map;
            }
            if (!versus)
            {
                std::vector<std::string> present;
                const std::vector<std::string> fighting = bossesFighting(rdram, cutscene, traceBoss, present);
                activity = bosses.update(area, fighting, cutscene,
                                         readU32(rdram, kInBossBattle) != 0u, playerAlive,
                                         static_cast<uint64_t>(menuClockMs()), present);
            }
            // a fatality (a multality, a brutality) being performed: the finisher's phase word 0x4AD7F4, 1 the
            // buttons' window (0x1271D0), 2 the finisher in play, 3 the cinematic one (it raises the cutscene's
            // signals too), 5 a boss's; 0 when none, set back by 0x122030 once it ended. Its line wins over the
            // boss's and the cutscene's (the user, 2026-12-17: "say the user is doing a fatality")
            static mksm_presence::ActivityLines lines;
            const uint32_t fatalityPhase = readU32(rdram, 0x004AD7F4u);
            // the phase stays 2 only while the performer plays the finisher's first move (0x122030 with 0x127AC0's
            // test of the record's move +0x24): a brutality (kind 3 at 0x5BB3C8) chains more moves after it, numbered
            // up from its first (the finisher tables, 0x1268C8: the four brutalities' first moves 0x165, 0x20D (Kung
            // Lao), 0x863, 0xA69, the mash's next M + 1; play's are elsewhere: the stance 0x1EF, 0x177..0x17B after a
            // finisher; Kung Lao's brutality, traced, plays 0x207, 0x208, 0x20D, 0x20F, 0x210 over and over). So a
            // brutality's moves cycle there (and through 0x5, 0x7, 0x9) for about 20 s: the line stays until the
            // performer's fatality meter is empty, 60 s at most;
            // not the stance the buttons' window opened in, 15 s at most; the fatality's and multality's phases cover
            // them whole
            const int64_t nowMs = menuClockMs();
            const uint32_t performer = readU32(rdram, 0x004AE26Cu);
            const uint32_t kind = readU32(rdram, 0x005BB3C8u);
            uint32_t move = 0xFFFFFFFFu;
            if (performer < 2u)
            {
                const uint32_t rec = readU32(rdram, kCharacterList + (performer + 1u) * kCharacterListStep);
                if (rec >= 0x00100000u && rec < 0x02000000u - 0x3400u)
                    move = readU32(rdram, rec + 0x24u);
            }
            static uint32_t moveAtWindow = 0xFFFFFFFFu, firstMove = 0xFFFFFFFFu, lastMove = 0xFFFFFFFFu;
            static int64_t finisherAt = -1000000, heldUntil = -1000000;
            static bool finisherHeld = false, wasWindow = false;
            // a new finisher's buttons' window ends the line held for the one before (its kind comes at phase 2)
            if (fatalityPhase == 1u && !wasWindow)
            {
                moveAtWindow = move;
                finisherHeld = false;
            }
            wasWindow = fatalityPhase == 1u;
            if (move != lastMove)
            {
                if (traceBoss && (finisherHeld || nowMs - heldUntil < 10000))
                    std::fprintf(stderr, "[mksm-boss] %.1f s finisher move 0x%X\n", nowMs / 1000.0, move);
                lastMove = move;
            }
            // the performer's fatality meter (float, state + 0x4BB8 + 0x60 p; getter 0x1DA178): a brutality drains it,
            // and ends when it is empty (the user); the finisher's banner 0x5D0E04 (0x17BDA8, with the announcer's
            // call) comes at its start
            float meter = -1.0f;
            {
                const uint32_t state = readU32(rdram, 0x004D8E70u);
                if (performer < 2u && state >= 0x00100000u && state < 0x02000000u - 0x4D00u)
                    std::memcpy(&meter, rdram + state + 0x4BB8u + 0x60u * performer, sizeof(meter));
            }
            if (traceBoss && finisherHeld)
            {
                static int64_t meterTraceAt = 0;
                if (nowMs - meterTraceAt >= 1000)
                {
                    std::fprintf(stderr, "[mksm-boss] %.1f s finisher meter %.0f banner %u\n", nowMs / 1000.0, meter,
                                 readU32(rdram, 0x005D0E04u));
                    meterTraceAt = nowMs;
                }
            }
            static int64_t finisherStart = -1000000;
            static uint32_t finisherKind = 0u;
            if (fatalityPhase >= 2u && fatalityPhase <= 5u)
            {
                if (!finisherHeld)
                {
                    firstMove = move;
                    finisherStart = nowMs;
                    finisherKind = kind;
                }
                finisherHeld = true;
                finisherAt = nowMs;
            }
            // held at least 4 s from its start (Discord takes a state held 1.5 s; a multality's phase can be short),
            // a brutality until the meter is empty
            else if (finisherHeld && fatalityPhase == 0u && nowMs - finisherStart >= 4000 &&
                     (finisherKind != 3u || meter <= 0.0f || nowMs - finisherAt >= 60000))
            {
                finisherHeld = false;
                heldUntil = nowMs;
                if (traceBoss)
                    std::fprintf(stderr, "[mksm-boss] %.1f s brutality over after %.1f s (move 0x%X)\n", nowMs / 1000.0,
                                 (nowMs - finisherAt) / 1000.0, move);
            }
            // the finisher's own list by its kind (1 fatality, 2 multality, 3 brutality), set when it starts (in the
            // buttons' window the word still holds the last one's: that window keeps the line before it)
            // Versus: its own list of fatalities (it has no brutalities), with the fighters' names, the one who won
            // the rounds performing it
            if (finisherHeld && versus)
                activity = mksm_presence::versusLine(
                    lines.line(mksm_presence::ActivityLines::VersusFatality, static_cast<uint64_t>(menuClockMs())),
                    rounds2 > rounds1 ? hero2 : hero1, rounds2 > rounds1 ? hero1 : hero2);
            else if (finisherHeld)
                activity = lines.line(finisherKind == 3u   ? mksm_presence::ActivityLines::Brutality
                                      : finisherKind == 2u ? mksm_presence::ActivityLines::Multality
                                                           : mksm_presence::ActivityLines::Fatality,
                                      static_cast<uint64_t>(menuClockMs()));
            // the player down, before the boss's finishing scene raises its flag: the level alone, no play line
            else if (versus)
                ; // the rounds and the winner on the first line
            else if (activity.empty() && !(bosses.down() && !cutscene))
                activity = lines.line(cutscene || menuClockMs() - g_movieStepAt.load() <= 500,
                                      static_cast<uint64_t>(menuClockMs()));
            if (traceBoss)
            {
                static uint32_t lastPhase = 0u;
                if (fatalityPhase != lastPhase)
                    std::fprintf(stderr, "[mksm-boss] fatality phase %u (kind %u, player %u, move 0x%X)\n", fatalityPhase,
                                 readU32(rdram, 0x005BB3C8u), performer + 1u, move);
                lastPhase = fatalityPhase;
            }
        }
        mksm_presence::store().setWatched(frontEnd || !seenFrontEnd || loading, map, area,
                                          mode <= 3u ? static_cast<mksm_presence::Mode>(mode) : mksm_presence::Mode::Story,
                                          hero1, hero2, wins1, wins2, activity, rounds1, rounds2, versusWinner);
    }

    // The two-player character select (Ko-op, Versus, Survival's Ko-op: the main menu's row 0x5CA5AC not 0 when its
    // footer 0x13AFA0 is drawn): two players there (the pads) and both players' prompts in its footer
    GuestHook g_selectFooterHook{0x0013AFA0u, 0x0013B178u, 0x27BDFF70u, "character select footer", nullptr, 0u};
    std::atomic<bool> g_inSelectFooter{false};
    std::atomic<int64_t> g_selectFooterAt{-1000000};
    void selectFooterBefore(uint8_t *rdram, R5900Context *)
    {
        if (readU32(rdram, 0x005CA5ACu) != 0u)
        {
            g_selectFooterAt = menuClockMs();
            g_inSelectFooter = true;
        }
    }
    void selectFooterAfter(uint8_t *, R5900Context *) { g_inSelectFooter = false; }
    void coopDialogFooter(bool drawing)
    {
        if (drawing)
            g_selectFooterAt = menuClockMs();
        g_inSelectFooter = drawing;
    }

    void roomTraceLoop(PS2Runtime *runtime, bool log)
    {
        bool seenFrontEnd = false; // the presence: the front end was seen once
        const auto start = std::chrono::steady_clock::now();
        uint32_t last = 0xFFFFFFFFu;
        uint32_t lastMode = 0xFFFFFFFFu;
        int lastMultiplayer = -1;
        while (true)
        {
            const uint8_t *rdram = runtime->memory().getRDRAM();
            const uint32_t map = readU32(rdram, kRoomManager + 4u);
            const uint32_t preferences = readU32(rdram, kPreferencesPointer);
            const uint32_t mode =
                preferences >= 0x00100000u && preferences < 0x02000000u ? readU32(rdram, preferences + 0x88u) : 0u;
            g_gameModeNow = mode;
            if (mode != lastMode)
            {
                lastMode = mode;
                if (log)
                    std::fprintf(stderr, "[mksm-room] game mode %u (%s)\n", mode,
                                 mode == 1u ? "Ko-op" : mode == 2u ? "Versus" : "one player");
            }
            // two players in Ko-op and Versus, and on their character select (its footer drawn in the last half second:
            // with one gamepad, the gamepad picks player 2's fighter there) and Load Game's "Player 2 Press START"
            const int64_t clock = menuClockMs();
            // (the mode word keeps the last game's mode in the front end: there it does not count, so after a Ko-op
            // game the gamepad choosing Load Game or another row takes player 1; the user, 2026-12-18)
            const bool modeInPlay = (mode == 1u || mode == 2u) && readU32(rdram, kFrontEndRunning) != 1u;
            const int multiplayer = modeInPlay || clock - g_selectFooterAt.load() < 500 ||
                                            clock - g_player2ConfirmAt.load() < 500
                                        ? 1
                                        : 0;
            if (multiplayer != lastMultiplayer)
            {
                lastMultiplayer = multiplayer;
                PSPadBackend::setMultiplayer(multiplayer != 0);
            }
            // one player in play: player 1's gamepad (the one that moved the menus) stays, and when it is gone the port
            // reads disconnected, so the game pauses with its own message (system texts 1 and 2: "Controller 1 has
            // been disconnected. Connect controller back, or assign a new one, ..."); a gamepad back, newly connected or
            // pressing, or a key, plays on (the toolkit's PS2PadBindings::Player1Pad); in a two-player mode's play both
            // players' gamepads stay, and either one gone gives its port's message (player2PadAfter; the user,
            // 2026-12-18)
            const bool inFrontEnd = readU32(rdram, kFrontEndRunning) == 1u;
            PSPadBackend::setPlayer1Lock(multiplayer == 0 ? !inFrontEnd || g_feLock.load() : !inFrontEnd);
            if (map != last)
            {
                last = map;
                ps2xTextureReplacementsScene(map);
                if (log)
                {
                    std::string name;
                    if (map < 256u)
                    {
                        const uint32_t record = readU32(rdram, kRoomTable + 4u * map);
                        if (record >= 0x00100000u && record < 0x02000000u)
                            name = guestString(rdram, readU32(rdram, record + 0x1Cu));
                    }
                    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                    std::fprintf(stderr, "[mksm-room] %7.1f s map %u (0x%02X, area %u) %s\n", seconds, map, map, map >> 5,
                                 name.empty() ? "-" : name.c_str());
                }
            }
            presenceWatch(runtime->memory().getRDRAM(), map, preferences, mode, seenFrontEnd);
            fatalityLevelRepair(runtime->memory().getRDRAM());
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    void startRoomTrace(PS2Runtime &runtime)
    {
        const char *flag = std::getenv("MKSM_TRACE_ROOM");
        const bool log = flag && std::atoi(flag) != 0;
        std::thread(roomTraceLoop, &runtime, log).detach();
        if (log)
            std::fprintf(stderr, "[mksm-room] tracing the room being played\n");
    }

    // MKSM_TRACE_DISPLAY=1: the display registers (PMODE, SMODE1, SMODE2, DISPFB1/2, DISPLAY1/2) every time they
    // change, decoded, with the time since the start ([mksm-display]); a host thread polls them every 2 ms.
    void displayTraceLoop(PS2Runtime *runtime)
    {
        const auto start = std::chrono::steady_clock::now();
        std::array<uint64_t, 7> last{};
        bool first = true;
        while (true)
        {
            const GSRegisters &gs = runtime->memory().gs();
            const std::array<uint64_t, 7> now{gs.pmode, gs.smode1, gs.smode2, gs.dispfb1, gs.display1, gs.dispfb2,
                                              gs.display2};
            if (first || now != last)
            {
                first = false;
                last = now;
                const double seconds =
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                const auto fb = [](uint64_t v, uint32_t &fbp, uint32_t &fbw, uint32_t &psm)
                { fbp = static_cast<uint32_t>(v & 0x1FFu); fbw = static_cast<uint32_t>((v >> 9) & 0x3Fu);
                  psm = static_cast<uint32_t>((v >> 15) & 0x1Fu); };
                uint32_t fbp1, fbw1, psm1, fbp2, fbw2, psm2;
                fb(now[3], fbp1, fbw1, psm1);
                fb(now[5], fbp2, fbw2, psm2);
                const auto disp = [](uint64_t v, char *out, size_t size)
                {
                    std::snprintf(out, size, "dx=%u dy=%u magh=%u magv=%u dw=%u dh=%u", static_cast<uint32_t>(v & 0xFFFu),
                                  static_cast<uint32_t>((v >> 12) & 0x7FFu), static_cast<uint32_t>((v >> 23) & 0xFu),
                                  static_cast<uint32_t>((v >> 27) & 0x3u), static_cast<uint32_t>((v >> 32) & 0xFFFu),
                                  static_cast<uint32_t>((v >> 44) & 0x7FFu));
                };
                char d1[96], d2[96];
                disp(now[4], d1, sizeof(d1));
                disp(now[6], d2, sizeof(d2));
                std::fprintf(stderr,
                             "[mksm-display] %7.2f s pmode=0x%llX cmod=%u smode2=%u | fb1 fbp=0x%X fbw=%u psm=0x%X %s | "
                             "fb2 fbp=0x%X fbw=%u psm=0x%X %s\n",
                             seconds, static_cast<unsigned long long>(now[0]), static_cast<uint32_t>((now[1] >> 13) & 3u),
                             static_cast<uint32_t>(now[2] & 3u), fbp1, fbw1, psm1, d1, fbp2, fbw2, psm2, d2);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }

    void startDisplayTrace(PS2Runtime &runtime)
    {
        const char *flag = std::getenv("MKSM_TRACE_DISPLAY");
        if (!flag || std::atoi(flag) == 0)
            return;
        std::thread(displayTraceLoop, &runtime).detach();
        std::fprintf(stderr, "[mksm-display] tracing the display registers\n");
    }

    // MKSM_TRACE_THREADS_EVERY=<s>: every <s> seconds, from a host thread, the EE threads ([mksm-threads], as the call
    // summaries print them), the IOP's progress and diagnostics ([mksm-iop]) and the display registers ([mksm-gs]):
    // what every side waits for when the game stops presenting.
    void threadWatchLoop(PS2Runtime *runtime, double every)
    {
        const auto start = std::chrono::steady_clock::now();
        uint64_t lastInstructions = 0;
        size_t lastDiagnostics = 0;
        while (true)
        {
            std::this_thread::sleep_for(std::chrono::duration<double>(every));
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            ps2_bringup::printThreads(runtime, "second", static_cast<uint32_t>(seconds));
            const ps2x::iop::DebugSnapshot iop = runtime->iopDebugSnapshot();
            std::fprintf(stderr, "[mksm-iop] t=%.0fs instructions +%llu, cycles %llu, threads %u, rpc servers %u, modules %u\n",
                         seconds, static_cast<unsigned long long>(iop.emulatorInstructions - lastInstructions),
                         static_cast<unsigned long long>(iop.emulatorCycles), iop.emulatorThreads, iop.emulatorRpcServers,
                         iop.emulatorLoadedModules);
            lastInstructions = iop.emulatorInstructions;
            for (size_t i = lastDiagnostics; i < iop.diagnostics.size(); ++i)
                std::fprintf(stderr, "[mksm-iop]   %s\n", iop.diagnostics[i].c_str());
            lastDiagnostics = iop.diagnostics.size();
            ps2_bringup::printGsDisplay(runtime);
        }
    }

    void startThreadWatch(PS2Runtime &runtime)
    {
        const char *every = std::getenv("MKSM_TRACE_THREADS_EVERY");
        if (!every || std::atof(every) <= 0.0)
            return;
        std::thread(threadWatchLoop, &runtime, std::atof(every)).detach();
        std::fprintf(stderr, "[mksm-threads] watching the threads every %s s\n", every);
    }

    // The menus have controls of their own (the launcher's Controls page, settings menu.*; patches/0097): the pad
    // reads the menu bindings while a menu was drawn in the last 250 ms. A menu is the front end's screens (rendered
    // through 0x377EB8 every frame, also the dialogs), any list the engine draws (0x1981A8: the pause menu, the
    // in-game menus) and a box of play waiting for its button (below). Both hooks do nothing else when their features are off. MKSM_TRACE_MENU=1 logs each start
    // and end of a menu stretch ([mksm-menu], with the hook that marked it).
    bool g_traceMenu = false;
    std::atomic<int64_t> g_menuLastMark{0};

    int64_t menuClockMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    std::atomic<int64_t> g_menuMarkedAt{0};

    bool menuOpen() { return menuClockMs() - g_menuMarkedAt.load() <= 250; }

    void markMenuOpen(const char *by)
    {
        PSPadBackend::markMenu();
        g_menuMarkedAt = menuClockMs();
        if (!g_traceMenu)
            return;
        const int64_t now = menuClockMs();
        const int64_t last = g_menuLastMark.exchange(now);
        if (now - last > 250)
            std::fprintf(stderr, "[mksm-menu] menu controls on (%s, screen 0x%06X)\n", by, g_lastScreen);
    }

    void menuTraceLoop()
    {
        bool on = false;
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            const bool now = menuClockMs() - g_menuLastMark.load() <= 250;
            if (on && !now)
                std::fprintf(stderr, "[mksm-menu] menu controls off\n");
            on = now;
        }
    }

    // The boxes of play (Raiden's hints, the unlock notices, the "Press = to continue" waits) are the message manager's
    // (0x5D0E20; docs/research/2026-12-13-ingame-messages-and-prompts.md): its update 0x17DE08 runs every frame of
    // play and reads the dismiss button (Cross). While its shown slot waits for the button (slot 0 active at 0x5D14F8,
    // its wait flag at 0x5D1524, not fading out: 0x5D14DC != 2), the menu controls apply, so Accept answers the box.
    // The prompts that only last while re-sent ("R2 Activate") do not wait and keep the gameplay controls.
    GuestHook g_messageUpdateHook{0x0017DE08u, 0x0017E318u, 0x27BDFFB0u, "the message manager's update", nullptr, 0u};
    constexpr uint32_t kMessageSlotActive = 0x005D14F8u;
    constexpr uint32_t kMessageSlotWaits = 0x005D1524u;
    constexpr uint32_t kMessageFade = 0x005D14DCu;

    void messageUpdateBefore(uint8_t *rdram, R5900Context *)
    {
        if (readU32(rdram, kMessageSlotActive) == 1u && readU32(rdram, kMessageSlotWaits) == 1u &&
            readU32(rdram, kMessageFade) != 2u)
        {
            markMenuOpen("message");
            menuMousePlay(rdram, true);
        }
    }

    void messageUpdateAfter(uint8_t *, R5900Context *) {}

    // The menus of play (the statue's Save Game, the Yes/No questions, the pause menu's pages, the Start menu of moves,
    // fatalities and upgrades) run in modal loops that call one menu update every frame, 0x190AC0, which reads the
    // pad through 0x190588; only those seven loops call it (docs/research/2026-12-13-ingame-messages-and-prompts.md,
    // part C). Marked as a menu while it runs.
    GuestHook g_playMenuHook{0x00190AC0u, 0x00190CF8u, 0x27BDFFB0u, "the menu update of play", nullptr, 0u};

    void playMenuBefore(uint8_t *rdram, R5900Context *)
    {
        markMenuOpen("play menu");
        g_playLinesLast = std::move(g_playLines); // the rows drawn since the last update
        g_playLines.clear();
        g_questionTextsLast = std::move(g_questionTexts);
        g_questionTexts.clear();
        g_playTabsLast = std::move(g_playTabs);
        g_playTabs.clear();
        menuMousePlay(rdram, false);
    }
    void playMenuAfter(uint8_t *, R5900Context *) {}

    // Button prompts that follow the player's controls (controls.prompts, MKSM_PROMPTS = auto, playstation, xbox or
    // keyboard): the game's text names the pad's buttons with characters its font draws as PlayStation icons ("=" Cross,
    // "|" Circle, "*" Square, "~" Triangle, "@" L1, "$" R1, "#" L2, "^" R2, "`" the right stick, "]" the left stick;
    // the arrows "{ } < >" stay, they read the same everywhere). Every box, footer and prompt fetches its string by
    // id through 0x1E7158 (docs/research/2026-12-13-ingame-messages-and-prompts.md); its result is swapped for a copy
    // in guest memory with the characters written out: on the keyboard the bound key ("Press SPACE to continue",
    // the menu bindings while a menu is open), on another gamepad than a PlayStation one the Xbox names (A, B, X, Y,
    // LB, RB, LT, RT, LS, RS). auto follows the device used last (patches/0100) and a gamepad's name; PlayStation
    // keeps the game's icons. A copy keeps its place (the game may hold the pointer) and is written again when the
    // style or the menu state changes.
    GuestHook g_textGetHook{0x001E7158u, 0x001E71B8u, 0x3C03004Du, "the game text fetch", nullptr, 0u};
    int g_promptSetting = -1; // -1 auto, else a PromptStyle
    bool g_promptIcons = false; // the prompt icons painted (MKSM_PROMPT_ICONS)
    constexpr uint32_t kPromptSlots = 128u, kPromptSlotSize = 224u;
    uint32_t g_promptBuffer = 0;
    struct PromptSlot
    {
        uint32_t source = 0;
        uint32_t key = 0xFFFFFFFFu; // the style and menu state its text was written for
    };
    std::vector<PromptSlot> g_promptSlots;
    std::unordered_map<uint32_t, uint32_t> g_promptSlotOf; // source string -> slot
    uint32_t g_promptNext = 0;
    PS2PadBindings::Map g_promptPlay, g_promptMenu;
    constexpr const char *kPromptChars = "=|*~@$#^`]";

    PromptStyle styleOf(PSPadBackend::InputDevice device, const std::string &gamepadName)
    {
        if (g_promptSetting >= 0)
            return static_cast<PromptStyle>(g_promptSetting);
        switch (device)
        {
        case PSPadBackend::InputDevice::Gamepad:
        {
            std::string name = gamepadName;
            for (char &c : name)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            // a Nintendo pad: its face buttons by position (the game's Cross is the bottom one, B on it)
            for (const char *nintendo : {"nintendo", "switch", "joy-con", "joycon", "pro controller"})
                if (name.find(nintendo) != std::string::npos)
                    return PromptStyle::Nintendo;
            // "Xbox Wireless Controller" holds the DualShock 4's own name, "Wireless Controller"
            if (name.find("xbox") != std::string::npos)
                return PromptStyle::Xbox;
            for (const char *sony : {"playstation", "dualshock", "dualsense", "ps3", "ps4", "ps5", "sony", "wireless controller"})
                if (name.find(sony) != std::string::npos)
                    return PromptStyle::PlayStation;
            return PromptStyle::Xbox;
        }
        default:
            // also before the first press; with controllers only (PS2X_INPUT_DEVICES) the last gamepad's, Xbox's
            // before any
            if (!PSPadBackend::keyboardOn())
                return styleOf(PSPadBackend::InputDevice::Gamepad,
                               gamepadName.empty() ? PSPadBackend::lastGamepadName() : gamepadName);
            return PromptStyle::Keyboard;
        }
    }

    // while the controller-disconnected box waits for a controller, its prompt steps through them, always in this
    // order, 6 s each (the user, 2026-12-18): the keyboard's key, Xbox, PlayStation, Nintendo (the south button)
    constexpr int64_t kPadBoxIconMs = 6000;

    // In a two-player mode the prompts of a menu one player opened show that player's controller (the user,
    // 2026-12-18): the Start menu (the player index the opener 0x19EC40 keeps at 0x5D20E0 + 0x6B8), the Select pause
    // (both pads open it and both drive it: its loop 0x1A9958 writes -1, nobody, where the Start menu keeps its
    // opener, 0x5D20E0 + 0x6B8; so its prompts show both players' buttons, "X/A Accept", as the two-player character
    // select's footer, its Save and Load pages too) and the statue's Save Game (script command 0x20C keeps the player
    // index at 0x5D2798 before the loop 0x1A55E0). Player n plays on port n.
    GuestHook g_pauseLoopHook{0x001A9958u, 0x001A9CD0u, 0x27BDFF50u, "the Select pause's loop", nullptr, 0u};
    GuestHook g_saveLoopHook{0x001A55E0u, 0x001A5888u, 0x27BDFF60u, "the Save Game loop", nullptr, 0u};
    std::atomic<int> g_saveOwner{-1};
    // menus both players drive in a two-player mode, open now (the Select pause, the game's debug menu inside it):
    // their prompts are both players', as the two-player footer's
    std::atomic<int> g_inPause{0};
    bool bothMenuBefore()
    {
        const uint32_t mode = g_gameModeNow.load();
        if (mode != 1u && mode != 2u)
            return false;
        ++g_inPause;
        coopDialogFooter(true);
        return true;
    }
    void bothMenuAfter(bool opened)
    {
        if (opened && --g_inPause <= 0)
        {
            g_inPause = 0;
            coopDialogFooter(false);
        }
    }
    bool g_pauseBoth = false, g_debugMenuBoth = false;
    void pauseLoopBefore(uint8_t *, R5900Context *) { g_pauseBoth = bothMenuBefore(); }
    void pauseLoopAfter(uint8_t *, R5900Context *) { bothMenuAfter(std::exchange(g_pauseBoth, false)); }

    // The game's debug menu (its loop 0x1AA220: the pause menu's debug entry, Map Select and the rest) reads its buttons
    // with 0x1D7AC8, which asks the pad manager for port 0 alone (0x2C7570(0x6B4630, 0)); the user (2026-12-18): it
    // should answer the player who opened it, or both. While 0x1D7AC8 runs the read asks for port 2, the pad manager's
    // any-port word (+0x12), as the menus' own input does when nobody owns the menu (0x190588 with *0x5D2798 == -1)
    GuestHook g_debugInputHook{0x001D7AC8u, 0x001D7CA8u, 0x27BDFFA0u, "the debug menu's input", nullptr, 0u};
    GuestHook g_debugLoopHook{0x001AA220u, 0x001AA6F8u, 0x27BDFF70u, "the debug menu's loop", nullptr, 0u};
    constexpr uint32_t kPadPressedRead = 0x002C7570u;
    PS2Runtime::RecompiledFunction g_originalPadPressedRead = nullptr;
    std::atomic<int> g_anyPortReads{0};
    void padPressedRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        if (g_padAssign && g_padBox.load() > 0 && getRegU32(ctx, 5) == g_padBoxPort - 1u)
        {
            // the controller box asking both players: its port's buttons kept from it until both chose, then its Cross
            // once (the box closes as the game made it)
            g_originalPadPressedRead(rdram, ctx, runtime);
            uint32_t buttons = 0u;
            if (PSPadBackend::assignStep() >= 2 && g_padAssignDoneAt == 0)
                g_padAssignDoneAt = menuClockMs();
            // the chosen controllers shown half a second ("Ready"), then the box's Cross
            if (g_padAssignDoneAt != 0 && menuClockMs() - g_padAssignDoneAt >= 500 && !g_padAssignClosed)
            {
                buttons = 0x40u;
                g_padAssignClosed = true;
            }
            setReturnU32(ctx, buttons);
            return;
        }
        if (g_anyPortReads.load(std::memory_order_relaxed) > 0 && getRegU32(ctx, 5) == 0u)
            ctx->r[5] = _mm_set_epi64x(0, 2);
        g_originalPadPressedRead(rdram, ctx, runtime);
    }
    void debugInputBefore(uint8_t *, R5900Context *) { ++g_anyPortReads; }
    void debugInputAfter(uint8_t *, R5900Context *) { --g_anyPortReads; }
    void debugLoopBefore(uint8_t *, R5900Context *) { g_debugMenuBoth = bothMenuBefore(); }
    void debugLoopAfter(uint8_t *, R5900Context *) { bothMenuAfter(std::exchange(g_debugMenuBoth, false)); }
    void installDebugMenuBothPads(PS2Runtime &runtime)
    {
        g_originalPadPressedRead = runtime.lookupFunction(kPadPressedRead);
        if (!g_originalPadPressedRead || !runtime.replaceFunction(kPadPressedRead, padPressedRead) ||
            !installGuestHook(runtime, g_debugInputHook, debugInputBefore, debugInputAfter))
            std::fprintf(stderr, "[mksm] the debug menu's input could not be given both pads\n");
        installGuestHook(runtime, g_debugLoopHook, debugLoopBefore, debugLoopAfter);
    }
    void saveLoopBefore(uint8_t *rdram, R5900Context *)
    {
        const uint32_t player = readU32(rdram, 0x005D2798u);
        g_saveOwner = player < 2u ? static_cast<int>(player) : -1;
    }
    void saveLoopAfter(uint8_t *, R5900Context *) { g_saveOwner = -1; }
    // Play's own owners (docs/research/2026-12-18-ko-op-prompt-owner.md), read once a frame as 0x10DB90 clears the
    // in-range mask after the characters' update: a Test Your Might running (0x5CD1F4 not 0) is the player
    // 0x5CD1DC's, who alone reads his port for it; the players standing where R2 activates something (the
    // "actionButton" condition 0x10DC08 sets bit n of 0x4A88EC for player n) own the "R2 Activate / Interact / Pick
    // up" prompts, both at once showing both icons ("^/#", player two's R2 in the L2 cell, as the two-player footer)
    GuestHook g_rangeClearHook{0x0010DB90u, 0x0010DBA0u, 0x3C02004Bu, "the R2 range mask's clear", nullptr, 0u};
    std::atomic<int> g_tymPlayer{-1};
    std::atomic<uint32_t> g_rangeMask{0};
    std::atomic<int64_t> g_playSeenAt{-1000000};
    PromptStyle promptStyle();
    void registerPromptIcons(const uint8_t *rdram, PromptStyle style, bool menu, int second, bool play);
    void rangeClearBefore(uint8_t *rdram, R5900Context *)
    {
        const uint32_t player = readU32(rdram, 0x005CD1DCu);
        g_tymPlayer = readU32(rdram, 0x005CD1F4u) != 0u && player < 2u ? static_cast<int>(player) : -1;
        g_rangeMask = readU32(rdram, 0x004A88ECu) & 3u;
        g_playSeenAt = menuClockMs();
        g_coopDialog = false; // the Ko-op saved game loaded: play
        if (g_tymPlayer.load() >= 0)
            registerPromptIcons(rdram, promptStyle(), false, -1, false); // the puck of the player testing his might
    }
    // the in-range mask of the frame just played (0 when play is not running)
    uint32_t rangeMask()
    {
        const uint32_t mode = g_gameModeNow.load();
        return (mode == 1u || mode == 2u) && menuClockMs() - g_playSeenAt.load() < 250 ? g_rangeMask.load() : 0u;
    }

    // the port whose controller the prompts show now, -1 for the device used last
    int promptOwner()
    {
        const uint32_t mode = g_gameModeNow.load();
        if (mode != 1u && mode != 2u)
            return -1;
        if (g_padBox.load() > 0)
            return static_cast<int>(g_padBoxPort) - 1; // the disconnected message: its port's controller
        if (g_inStartMenu)
            return g_startMenuOwner.load();
        if (const int owner = g_saveOwner.load(); owner >= 0)
            return owner;
        // a fatality's buttons (and the finisher after them) are the performer's (0x4AE26C) alone, while the
        // finisher's phase word 0x4AD7F4 is not 0 (the user, 2026-12-18)
        if (g_displayRuntime != nullptr)
        {
            const uint8_t *rdram = g_displayRuntime->memory().getRDRAM();
            const uint32_t performer = readU32(rdram, 0x004AE26Cu);
            if (readU32(rdram, 0x004AD7F4u) != 0u && performer < 2u)
                return static_cast<int>(performer);
        }
        if (menuClockMs() - g_playSeenAt.load() >= 250)
            return -1;
        if (const int owner = g_tymPlayer.load(); owner >= 0)
            return owner;
        const uint32_t mask = g_rangeMask.load();
        return mask == 1u ? 0 : mask == 2u ? 1 : -1;
    }

    PromptStyle promptStyle()
    {
        if (g_padBox.load() > 0 && g_promptSetting < 0 && PSPadBackend::padLost(static_cast<int>(g_padBoxPort) - 1))
        {
            static constexpr PromptStyle kRotation[] = {PromptStyle::Keyboard, PromptStyle::Xbox,
                                                        PromptStyle::PlayStation, PromptStyle::Nintendo};
            const int first = PSPadBackend::keyboardOn() ? 0 : 1; // controllers only: no keycap
            return kRotation[first + ((menuClockMs() - g_padBoxSince) / kPadBoxIconMs) % (4 - first)];
        }
        if (const int owner = g_promptSetting < 0 ? promptOwner() : -1; owner >= 0)
            return styleOf(PSPadBackend::portInputDevice(owner), PSPadBackend::portGamepadName(owner));
        return styleOf(PSPadBackend::lastInputDevice(), PSPadBackend::lastGamepadName());
    }

    // The two-player character select's footer (0x13AFA0: Ko-op, Versus and Survival's Ko-op, the main menu's row
    // 0x5CA5AC not 0) shows both players' buttons, "X/A Accept" (the user, 2026-12-17): player one's in the prompt
    // character's own cell, player two's in the cell of a character the footer does not use, of the same size (L1,
    // R1, L2: '@', '$', '#'), the footer's glyph texts written "=/@" and moved left by the second icon's width so the
    // label keeps its place. Both players on the same kind of controller: one icon, as before.
    GuestHook g_textDrawHook{0x002F5188u, 0x002F53A0u, 0x27BDFFA0u, "text draw", nullptr, 0u};
    constexpr const char *kDualFrom = "=|~", *kDualTo = "@$#";
    constexpr char kPlayDualFrom = '^', kPlayDualTo = '#'; // play's prompts for both players: R2, player two's in L2's cell
    // player two's prompt style while the two-player footer is drawn and differs from player one's, else -1
    int dualStyle(PromptStyle first)
    {
        if (!g_promptIcons || g_promptSetting >= 0 || menuClockMs() - g_selectFooterAt.load() > 300)
            return -1;
        const PSPadBackend::InputDevice device = PSPadBackend::portInputDevice(1);
        if (device == PSPadBackend::InputDevice::None)
            return -1;
        const PromptStyle second = styleOf(device, PSPadBackend::portGamepadName(1));
        // the same kind: one icon, but both players on the keyboard have their own keys (both keycaps)
        const bool ownKeys = second == PromptStyle::Keyboard && PSPadBackend::player2Keys();
        return second == first && !ownKeys ? -1 : static_cast<int>(second);
    }
    // player one's style there: what port 0 pressed last
    PromptStyle footerStyle()
    {
        return styleOf(PSPadBackend::portInputDevice(0), PSPadBackend::portGamepadName(0));
    }
    // a glyph text of the footer with the second icon: moved left by its width and the slash's (a0 the x, t0 the text)
    void textDrawBefore(uint8_t *rdram, R5900Context *ctx)
    {
        if (!g_inSelectFooter.load())
            return;
        const uint32_t text = getRegU32(ctx, 8) & 0x1FFFFFFFu;
        if (text == 0u || text + 4u >= PS2_RAM_SIZE || rdram[text + 1] != '/' || rdram[text + 3] != 0u ||
            std::strchr(kDualFrom, rdram[text]) == nullptr || std::strchr(kDualTo, rdram[text + 2]) == nullptr)
            return;
        ctx->r[4] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(getRegU32(ctx, 4))) - 30);
    }

    std::string promptKeyName(int code)
    {
        const char *name = PS2PadBindings::keyName(code);
        if (!name)
            return {};
        static const std::unordered_map<std::string, const char *> shorter = {
            {"LEFT_SHIFT", "L-SHIFT"}, {"RIGHT_SHIFT", "R-SHIFT"}, {"LEFT_CONTROL", "L-CTRL"}, {"RIGHT_CONTROL", "R-CTRL"},
            {"LEFT_ALT", "L-ALT"}, {"RIGHT_ALT", "R-ALT"}, {"BACKSPACE", "BKSP"}, {"ESCAPE", "ESC"}, {"PAGE_UP", "PG UP"},
            {"MOUSE_LEFT", "L-CLICK"}, {"MOUSE_RIGHT", "R-CLICK"}, {"MOUSE_MIDDLE", "M-CLICK"}, {"MOUSE_BACK", "MOUSE 4"},
            {"MOUSE_FORWARD", "MOUSE 5"}, {"WHEEL_UP", "WHEEL UP"}, {"WHEEL_DOWN", "WHEEL DN"},
            {"PAGE_DOWN", "PG DN"}, {"LEFT_BRACKET", "["}, {"RIGHT_BRACKET", "]"}, {"APOSTROPHE", "'"}, {"COMMA", ","},
            {"PERIOD", "."}, {"SLASH", "/"}, {"SEMICOLON", ";"}, {"MINUS", "-"}, {"EQUAL", "="}, {"GRAVE", "`"}};
        if (const auto it = shorter.find(name); it != shorter.end())
            return it->second;
        std::string text = name;
        if (text.rfind("KP_", 0) == 0)
            text = "NUM " + text.substr(3);
        for (char &c : text)
            c = c == '_' ? ' ' : c;
        return text;
    }

    // the text for one prompt character; empty keeps the character
    std::string promptFor(char c, PromptStyle style, bool menu)
    {
        using namespace PS2PadBindings;
        const button_map::Row *row = button_map::byGlyph(c); // the buttons at the PlayStation pad's places
        if (!row)
            return {};
        const int button = row->button, stick = row->stick;
        if (style == PromptStyle::Xbox)
            return row->xbox;
        if (style == PromptStyle::Nintendo)
            return row->nintendo;
        const Map &map = menu ? g_promptMenu : g_promptPlay;
        if (button >= 0)
            return map.buttons[button].keys.empty() ? std::string() : promptKeyName(map.buttons[button].keys[0]);
        // a stick: its four keys ("WASD"), or the names apart
        std::string keys[4];
        bool single = true;
        for (int i = 0; i < 4; ++i)
        {
            const Binding &b = g_promptPlay.sticks[stick + i];
            keys[i] = b.keys.empty() ? std::string() : promptKeyName(b.keys[0]);
            single = single && keys[i].size() == 1;
        }
        if (keys[0].empty() || keys[1].empty() || keys[2].empty() || keys[3].empty())
            return {};
        // up, left, down, right: as WASD reads
        return single ? keys[0] + keys[2] + keys[1] + keys[3] : keys[0] + "/" + keys[2] + "/" + keys[1] + "/" + keys[3];
    }

    // Prompt icons (patches/0101, docs/research/2026-12-13-prompt-icons.md): the glyph cells of the prompt characters
    // in the game's fonts and the button pictures of the HUD atlas are painted with Julio Cacko's Input Prompts (CC0,
    // assets/prompts): the PlayStation or Xbox buttons in colour, on the keyboard the keycap of the bound key. The cells
    // are registered as texture overlays by the textures' pack names (texture and palette hash) and composed by the GS
    // backend over the HD pack's picture or the game's own texture. A prompt character whose icon is drawn stays in
    // the text; one without (a key with no keycap picture, the sticks on the keyboard) is written out as before.
    // MKSM_PROMPT_ICONS=0 (and Classic mode) keeps the game's PS2 icons.
    struct AtlasCell
    {
        char c;
        float u0, v0, u1, v1;
    };
    // the HUD atlas's buttons (measured on the HD pack's picture, 1024x1024, one texel of margin)
    constexpr AtlasCell kHudAtlasCells[] = {{'~', 0.2236f, 0.4502f, 0.3467f, 0.5732f}, {'*', 0.3486f, 0.4502f, 0.4717f, 0.5732f},
                                            {'=', 0.2236f, 0.5752f, 0.3467f, 0.6982f}, {'|', 0.3486f, 0.5752f, 0.4717f, 0.6982f},
                                            {'@', 0.5947f, 0.8994f, 0.7998f, 0.9951f}};
    // Test Your Might's sheet (128x128, at GS 0x34D4 in Foundry Map 1; named with PS2X_HD_TRACE=2 and
    // PS2X_HD_TRACE_DIR): the Cross puck to mash, pressed (left, flatter: its icon fits smaller and lower) and up
    constexpr AtlasCell kMightCells[] = {{'=', 1.0f / 128, 107.0f / 128, 39.0f / 128, 1.0f},
                                         {'=', 41.0f / 128, 102.0f / 128, 79.0f / 128, 1.0f}};
    struct PromptPage
    {
        uint64_t tex, clut;
        uint32_t font, map; // a font: its struct and character map (the cells read from it); 0: the cells below
        const char *name;
        const AtlasCell *cells = nullptr; // a picture of buttons: its cells
        size_t cellCount = 0;
    };
    constexpr uint32_t kNormalFontMapAt = 0x0052D810u; // the normal font's character map
    constexpr uint32_t kNormalFontAt = 0x006DD130u;    // and its struct (the glyph rectangles at +0x6EFC)
    constexpr PromptPage kPromptPages[] = {
        {0xb643c293854b83a2ull, 0x942c949cc21bab48ull, 0x006CC350u, 0x0052D910u, "large font"},
        // the normal font's page (128x128 T8 at GS 0x3EE8 in play; its name found with PS2X_HD_TRACE=2): the Start
        // menu's lists of moves, the descriptions
        {0x575ba8aa7bf78534ull, 0x7820ec72ebbbb96eull, 0x006DD130u, 0x0052D810u, "normal font"},
        {0x35e49bbfbce8a47bull, 0x605e6cb56f0cfc97ull, 0u, 0u, "HUD atlas", kHudAtlasCells, std::size(kHudAtlasCells)},
        {0x4c6ef8e5955ef667ull, 0x4968ac8063fd68f3ull, 0u, 0u, "Test Your Might", kMightCells, std::size(kMightCells)},
    };
    std::filesystem::path g_promptIconDir;
    std::filesystem::path g_mightDir; // Test Your Might's pucks (mightCells)
    uint32_t g_promptIconKey = 0xFFFFFFFFu;
    struct IconPicture
    {
        uint32_t width = 0, height = 0;
        std::vector<uint8_t> rgba;
    };
    std::map<std::string, std::shared_ptr<IconPicture>> g_iconPictures; // file -> picture (null: missing)

    std::shared_ptr<IconPicture> promptIconPicture(const std::string &file)
    {
        if (const auto it = g_iconPictures.find(file); it != g_iconPictures.end())
            return it->second;
        auto picture = std::make_shared<IconPicture>();
        const std::filesystem::path path = g_promptIconDir / file;
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error) ||
            !ps2xDecodePngRgba8(path.string(), picture->rgba, picture->width, picture->height))
            picture.reset();
        else
        {
            // trimmed to what is drawn: the pack's pictures have wide transparent margins, the cells are small
            uint32_t x0 = picture->width, y0 = picture->height, x1 = 0, y1 = 0;
            for (uint32_t y = 0; y < picture->height; ++y)
                for (uint32_t x = 0; x < picture->width; ++x)
                    if (picture->rgba[(size_t(y) * picture->width + x) * 4 + 3] > 8)
                    {
                        x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x + 1), y1 = std::max(y1, y + 1);
                    }
            if (x1 > x0 && y1 > y0 && (x1 - x0 != picture->width || y1 - y0 != picture->height))
            {
                std::vector<uint8_t> trimmed(size_t(x1 - x0) * (y1 - y0) * 4);
                for (uint32_t y = y0; y < y1; ++y)
                    std::memcpy(&trimmed[size_t(y - y0) * (x1 - x0) * 4], &picture->rgba[(size_t(y) * picture->width + x0) * 4],
                                size_t(x1 - x0) * 4);
                picture->rgba.swap(trimmed);
                picture->width = x1 - x0;
                picture->height = y1 - y0;
            }
        }
        g_iconPictures[file] = picture;
        return picture;
    }

    // the keycap picture of a key (raylib's key name), "" when the pack has none
    std::string keycapFile(int code)
    {
        const char *name = PS2PadBindings::keyName(code);
        if (!name)
            return {};
        static const std::unordered_map<std::string, const char *> kNames = {
            {"SPACE", "Space"}, {"LEFT_SHIFT", "Shift"}, {"RIGHT_SHIFT", "Shift"}, {"LEFT_CONTROL", "Crtl"},
            {"RIGHT_CONTROL", "Crtl"}, {"LEFT_ALT", "Alt"}, {"RIGHT_ALT", "Alt"}, {"ENTER", "Enter"}, {"KP_ENTER", "Enter"},
            {"TAB", "Tab"}, {"ESCAPE", "Esc"}, {"BACKSPACE", "BackSpace"}, {"UP", "Up"}, {"DOWN", "Down"}, {"LEFT", "Left"},
            {"RIGHT", "Right"}, {"HOME", "Home"}, {"END", "End"}, {"PAGE_UP", "PageUp"}, {"PAGE_DOWN", "PageDown"},
            {"INSERT", "Ins"}, {"DELETE", "Del"}, {"CAPS_LOCK", "CapsLock"}, {"NUM_LOCK", "NumLock"}, {"MINUS", "Minus"},
            {"EQUAL", "Plus"}, {"SLASH", "Slash"}, {"SEMICOLON", "Semicolon"}, {"APOSTROPHE", "Quotation"},
            {"GRAVE", "Tilde"}, {"LEFT_BRACKET", "Brackets_L"}, {"RIGHT_BRACKET", "Brackets_R"}, {"PRINT_SCREEN", "PrtScrn"},
            {"KP_0", "0"}, {"KP_1", "1"}, {"KP_2", "2"}, {"KP_3", "3"}, {"KP_4", "4"}, {"KP_5", "5"}, {"KP_6", "6"},
            {"KP_7", "7"}, {"KP_8", "8"}, {"KP_9", "9"}, {"KP_MULTIPLY", "Asterisk"}, {"KP_ADD", "Plus"},
            {"KP_SUBTRACT", "Minus"}, {"KP_DIVIDE", "Slash"}};
        // MKSM 0111: the mouse's buttons and wheel (the side buttons have no icon: written out)
        static const std::unordered_map<std::string, const char *> kMouse = {
            {"MOUSE_LEFT", "T_Mouse_Left_Key_Dark"}, {"MOUSE_RIGHT", "T_Mouse_Right_Key_Dark"},
            {"MOUSE_MIDDLE", "T_Mouse_Middle_Key_Dark"}, {"WHEEL_UP", "T_Mouse_Scroll_Up_Key_Dark_Key_Dark"},
            {"WHEEL_DOWN", "T_Mouse_Scroll_Down_Key_Dark_Key_Dark"}};
        if (const auto it = kMouse.find(name); it != kMouse.end())
        {
            const std::string file = std::string("keyboard/") + it->second + ".png";
            return promptIconPicture(file) ? file : std::string();
        }
        std::string key = name;
        if (const auto it = kNames.find(key); it != kNames.end())
            key = it->second;
        else if (key.size() > 1 && key[0] == 'F' && std::isdigit(static_cast<unsigned char>(key[1])))
            ; // F1 .. F12 as they are
        else if (key.size() != 1)
            return {};
        const std::string file = "keyboard/T_" + key + "_Key_Dark.png";
        return promptIconPicture(file) ? file : std::string();
    }

    // the controller box's Cross key of a side written out when its keycap has no picture ("Num 4"), "" when it has
    // one (player 1's play Cross, player 2's own)
    std::string boxKeyText(int side)
    {
        const std::vector<int> &keys = (side == 1 ? g_promptPlayer2 : g_promptPlay).buttons[PS2PadBindings::Cross].keys;
        if (keys.empty() || !keycapFile(keys[0]).empty())
            return {};
        const char *name = PS2PadBindings::keyName(keys[0]);
        std::string text = name ? name : "?";
        if (text.rfind("KP_", 0) == 0)
            text = "Num " + text.substr(3);
        std::replace(text.begin(), text.end(), '_', ' ');
        return text;
    }

    // the icon file of a prompt character in a style, "" when it has none (the character is written out)
    // player2: the keycaps of player 2's own keys (player 1's for a button he has no key for)
    std::string promptIconFile(char c, PromptStyle style, bool menu, bool player2 = false)
    {
        if (!g_promptIcons)
            return {};
        using namespace PS2PadBindings;
        const button_map::Row *row = button_map::byGlyph(c); // Nintendo: the button at the same place
        if (!row || !row->playstationIcon)
            return {};
        const int button = row->button;
        const char *ps = row->playstationIcon, *xbox = row->xboxIcon, *nintendo = row->nintendoIcon;
        if (style == PromptStyle::Keyboard)
        {
            if (button < 0)
                return {}; // a stick: its keys written out
            const Map &two = menu ? g_promptPlayer2Menu : g_promptPlayer2;
            const Map &map = player2 && !two.buttons[button].keys.empty() ? two : menu ? g_promptMenu : g_promptPlay;
            return map.buttons[button].keys.empty() ? std::string() : keycapFile(map.buttons[button].keys[0]);
        }
        const std::string file = style == PromptStyle::Xbox       ? std::string("xbox/") + xbox + ".png"
                                 : style == PromptStyle::Nintendo ? std::string("nintendo/") + nintendo + ".png"
                                                                  : std::string("playstation/") + ps + ".png";
        return promptIconPicture(file) ? file : std::string();
    }

    // the game's text with the button characters as the prompts show them: the glyph where the font has a picture
    // of the button (painted with the controller's icons, or the game's own), the name written out where there is
    // none (a stick on the keyboard, or a character the font drawing it lacks: fontMap, its character map, 0 not
    // checked; the normal font has no stick glyphs and drew its first letter, "A", for them)
    std::string withPrompts(const std::string &text, const uint8_t *rdram = nullptr, uint32_t fontMap = 0u)
    {
        const PromptStyle style = promptStyle();
        std::string out;
        for (char c : text)
        {
            const bool glyph = !rdram || fontMap == 0u || rdram[fontMap + static_cast<uint8_t>(c)] != 0u;
            if (c == '\0' || std::strchr(kPromptChars, c) == nullptr ||
                (glyph && (style == PromptStyle::PlayStation || !promptIconFile(c, style, false).empty())))
            {
                out += c;
                continue;
            }
            std::string name = style == PromptStyle::PlayStation ? std::string() : promptFor(c, style, false);
            if (name.empty() && !glyph) // PlayStation's sticks, or a keyboard stick without keys
                if (const button_map::Row *row = button_map::byGlyph(c))
                    name = row->xbox; // LS, RS
            out += name.empty() ? std::string(1, c) : name;
        }
        return out;
    }

    GSTextureOverlay::Cell promptCell(const std::string &file, float u0, float v0, float u1, float v1)
    {
        GSTextureOverlay::Cell cell;
        cell.u0 = u0, cell.v0 = v0, cell.u1 = u1, cell.v1 = v1;
        if (const std::shared_ptr<IconPicture> picture = promptIconPicture(file))
        {
            cell.width = picture->width;
            cell.height = picture->height;
            cell.rgba = picture->rgba;
        }
        return cell;
    }

    // Test Your Might's puck (kMightCells: pressed, up), only the south button (the game takes the others too): a
    // picture of the controller's puck made after the game's own, <xbox|nintendo|keyboard>_<pressed|up>.png in
    // assets/prompts/might, Packs/prompts/might in a release (g_mightDir; the cells' proportions, 38x21 and 38x26
    // texels, transparent around; the user's pictures); the keyboard's is a blank keycap, the bound key's label (its icon's
    // letters) laid on its face (kMightFaces, flattened to its angle) so a rebound key shows; a style without its pictures has the flat
    // icon; PlayStation keeps the game's puck (its blue cross is the button). Two looks: smooth with the HD pack,
    // retro (<name>_<state>_retro.png) with the game's own textures. The game draws the cells at about 0.68 of their
    // width, so the pictures fill them stretched to the cells' proportions and show on screen about as drawn
    struct MightFace
    {
        float u0, v0, u1, v1; // the puck's top face in its cell, 0..1
    };
    // the middle of the top face of the blank pucks (Packs/prompts/might/round_*.png and key_*.png, the button's
    // symbol painted on it): [key][retro][pressed, up]
    constexpr MightFace kMightFaces[2][2][2] = {
        {{{0.30f, 0.17f, 0.70f, 0.59f}, {0.30f, 0.14f, 0.70f, 0.52f}}, {{0.30f, 0.17f, 0.70f, 0.59f}, {0.30f, 0.14f, 0.70f, 0.52f}}},
        {{{0.32f, 0.12f, 0.68f, 0.48f}, {0.30f, 0.10f, 0.70f, 0.40f}}, {{0.30f, 0.12f, 0.72f, 0.48f}, {0.30f, 0.09f, 0.70f, 0.45f}}}};
    bool g_mightRetro = false; // the game's own textures (no HD pack): the pucks' retro pictures, *_retro.png

    std::string deviceFile(int device)
    {
        if (!g_promptIcons || device < 0 || device >= static_cast<int>(std::size(kDeviceFiles)))
            return {};
        // the smooth pictures with the game's own textures too, at full detail (the user, 2026-12-19: the controllers
        // in higher quality than the texture's own size)
        const std::string file = std::string("devices/") + kDeviceFiles[device] + ".png";
        return promptIconPicture(file) ? file : std::string();
    }
    constexpr float kMightFaceTilt = 0.6f; // the face seen from above at an angle: a cap's height on it

    // a picture's height scaled by k (bilinear between rows): an upright cap laid on the puck's face
    void squashCell(GSTextureOverlay::Cell &cell, float k)
    {
        if (!cell.width || !cell.height || cell.rgba.size() < size_t(cell.width) * cell.height * 4)
            return;
        const uint32_t h = std::max(1u, static_cast<uint32_t>(std::lround(cell.height * k)));
        std::vector<uint8_t> out(size_t(cell.width) * h * 4);
        for (uint32_t y = 0; y < h; ++y)
        {
            const float sy = std::clamp((y + 0.5f) * cell.height / h - 0.5f, 0.0f, float(cell.height - 1));
            const uint32_t a = static_cast<uint32_t>(sy), b = std::min(a + 1, cell.height - 1);
            const float f = sy - float(a);
            for (uint32_t x = 0; x < cell.width; ++x)
                for (int c = 0; c < 4; ++c)
                    out[(size_t(y) * cell.width + x) * 4 + c] = static_cast<uint8_t>(std::lround(
                        cell.rgba[(size_t(a) * cell.width + x) * 4 + c] * (1.0f - f) +
                        cell.rgba[(size_t(b) * cell.width + x) * 4 + c] * f));
        }
        cell.rgba = std::move(out);
        cell.height = h;
    }

    // a picture brought to the retro pucks' pixel size: averaged down to `across` pixels wide, then each pixel made a
    // 16x16 block (the overlay's bilinear sampling keeps the blocks sharp)
    void pixelateCell(GSTextureOverlay::Cell &cell, uint32_t across)
    {
        if (!cell.width || !cell.height || cell.width <= across || cell.rgba.size() < size_t(cell.width) * cell.height * 4)
            return;
        const uint32_t w = across, h = std::max(1u, static_cast<uint32_t>(std::lround(float(cell.height) * across / cell.width)));
        std::vector<float> acc(size_t(w) * h * 5, 0.0f); // premultiplied rgb, alpha, count
        for (uint32_t y = 0; y < cell.height; ++y)
            for (uint32_t x = 0; x < cell.width; ++x)
            {
                const uint8_t *p = &cell.rgba[(size_t(y) * cell.width + x) * 4];
                float *a = &acc[(size_t(std::min(h - 1, y * h / cell.height)) * w + std::min(w - 1, x * w / cell.width)) * 5];
                const float al = p[3] / 255.0f;
                a[0] += p[0] * al, a[1] += p[1] * al, a[2] += p[2] * al, a[3] += al, a[4] += 1.0f;
            }
        constexpr uint32_t kBlock = 16;
        std::vector<uint8_t> out(size_t(w) * kBlock * h * kBlock * 4);
        for (uint32_t y = 0; y < h * kBlock; ++y)
            for (uint32_t x = 0; x < w * kBlock; ++x)
            {
                const float *a = &acc[(size_t(y / kBlock) * w + x / kBlock) * 5];
                uint8_t *d = &out[(size_t(y) * w * kBlock + x) * 4];
                for (int c = 0; c < 3; ++c)
                    d[c] = a[3] > 0.0f ? static_cast<uint8_t>(std::clamp(a[c] / a[3], 0.0f, 255.0f)) : 0;
                d[3] = a[4] > 0.0f ? static_cast<uint8_t>(std::lround(255.0f * a[3] / a[4])) : 0;
            }
        cell.rgba = std::move(out);
        cell.width = w * kBlock;
        cell.height = h * kBlock;
    }

    // a keycap icon's label alone: its light letters in white, the dark key made clear, trimmed to the letters
    // the picture cut to what it shows (alpha over 8) and a margin of `margin` times that on each side, so it fills
    // more of its cell: the sticks on the normal font's letter-sized glyphs (the user: a little bigger; the stick
    // pictures' disc is 80 of their 128 pixels, with a margin of 0.12 it shows about 1.3 times as large)
    void trimToContent(GSTextureOverlay::Cell &cell, float margin)
    {
        if (!cell.width || !cell.height || cell.rgba.size() < size_t(cell.width) * cell.height * 4)
            return;
        uint32_t x0 = cell.width, y0 = cell.height, x1 = 0, y1 = 0;
        for (uint32_t y = 0; y < cell.height; ++y)
            for (uint32_t x = 0; x < cell.width; ++x)
                if (cell.rgba[(size_t(y) * cell.width + x) * 4 + 3] > 8)
                    x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x + 1), y1 = std::max(y1, y + 1);
        if (x1 <= x0 || y1 <= y0)
            return;
        const uint32_t mx = static_cast<uint32_t>(std::lround((x1 - x0) * margin)), my = static_cast<uint32_t>(std::lround((y1 - y0) * margin));
        x0 = x0 > mx ? x0 - mx : 0u, y0 = y0 > my ? y0 - my : 0u;
        x1 = std::min(cell.width, x1 + mx), y1 = std::min(cell.height, y1 + my);
        if (x1 - x0 == cell.width && y1 - y0 == cell.height)
            return;
        std::vector<uint8_t> out(size_t(x1 - x0) * (y1 - y0) * 4);
        for (uint32_t y = y0; y < y1; ++y)
            std::memcpy(&out[size_t(y - y0) * (x1 - x0) * 4], &cell.rgba[(size_t(y) * cell.width + x0) * 4], size_t(x1 - x0) * 4);
        cell.rgba = std::move(out);
        cell.width = x1 - x0, cell.height = y1 - y0;
    }

    void labelOnly(GSTextureOverlay::Cell &cell, bool colour = false)
    {
        if (!cell.width || !cell.height || cell.rgba.size() < size_t(cell.width) * cell.height * 4)
            return;
        uint32_t x0 = cell.width, y0 = cell.height, x1 = 0, y1 = 0;
        for (uint32_t y = 0; y < cell.height; ++y)
            for (uint32_t x = 0; x < cell.width; ++x)
            {
                uint8_t *p = &cell.rgba[(size_t(y) * cell.width + x) * 4];
                // a gamepad icon's symbol (colour) keeps its colour over the icon's dark disc
                const float light = colour ? std::clamp((std::max({p[0], p[1], p[2]}) - 70.0f) / 80.0f, 0.0f, 1.0f)
                                           : std::clamp((std::max({p[0], p[1], p[2]}) - 96.0f) / 128.0f, 0.0f, 1.0f);
                if (!colour)
                    p[0] = p[1] = p[2] = 255;
                p[3] = static_cast<uint8_t>(std::lround(p[3] * light));
                if (p[3] > 8)
                    x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x + 1), y1 = std::max(y1, y + 1);
            }
        if (x1 <= x0 || y1 <= y0)
            return;
        std::vector<uint8_t> out(size_t(x1 - x0) * (y1 - y0) * 4);
        for (uint32_t y = y0; y < y1; ++y)
            std::memcpy(&out[size_t(y - y0) * (x1 - x0) * 4], &cell.rgba[(size_t(y) * cell.width + x0) * 4], size_t(x1 - x0) * 4);
        cell.rgba = std::move(out);
        cell.width = x1 - x0;
        cell.height = y1 - y0;
    }

    void mightCells(GSTextureOverlay::Set &set, PromptStyle style, bool menu, bool keys2)
    {
        // a blank puck (a round button, or a keycap for the keyboard) with the controller's own symbol painted on its
        // top face (the icon's symbol in its colour, the key's label in white), as the keyboard's cap was; the game's
        // own puck for the PlayStation without the blank pictures
        const bool key = style == PromptStyle::Keyboard;
        const std::string icon = promptIconFile('=', style, menu, keys2);
        for (size_t i = 0; i < std::size(kMightCells); ++i)
        {
            const AtlasCell &cell = kMightCells[i];
            const std::string puck = (g_mightDir / (std::string(key ? "key" : "round") + (i == 0 ? "_pressed" : "_up") +
                                                    (g_mightRetro ? "_retro.png" : ".png"))).string();
            if (!promptIconPicture(puck))
            {
                if (!icon.empty() && style != PromptStyle::PlayStation)
                    set.cells.push_back(promptCell(icon, cell.u0, cell.v0, cell.u1, cell.v1));
                continue;
            }
            set.cells.push_back(promptCell(puck, cell.u0, cell.v0, cell.u1, cell.v1));
            if (icon.empty())
                continue;
            const MightFace &f = kMightFaces[key ? 1 : 0][g_mightRetro ? 1 : 0][i];
            const float w = cell.u1 - cell.u0, h = cell.v1 - cell.v0;
            GSTextureOverlay::Cell cap = promptCell(icon, cell.u0 + f.u0 * w, cell.v0 + f.v0 * h, cell.u0 + f.u1 * w,
                                                    cell.v0 + f.v1 * h);
            labelOnly(cap, !key);
            squashCell(cap, kMightFaceTilt);
            if (g_mightRetro)
                pixelateCell(cap, 18); // the retro pucks' pixel size
            // the symbol as wide as the face (no taller than it allows) and standing on the face's bottom line: the
            // same size and place on the pressed puck and the raised one, which the game shows in turn (the user,
            // 2026-12-18: the A jumped up and down; the texture is square, so u and v share a scale)
            if (cap.width && cap.height)
            {
                const float faceW = (f.u1 - f.u0) * w, faceH = (f.v1 - f.v0) * h;
                const float scale = std::min(faceW / cap.width, faceH * 1.15f / cap.height);
                const float symW = cap.width * scale, symH = cap.height * scale;
                const float mid = cell.u0 + (f.u0 + f.u1) * 0.5f * w, bottom = cell.v0 + f.v1 * h;
                cap.u0 = mid - symW * 0.5f, cap.u1 = mid + symW * 0.5f;
                cap.v0 = bottom - symH, cap.v1 = bottom;
            }
            cap.over = true;
            set.cells.push_back(std::move(cap));
        }
    }

    // The icons of the style in use registered (again when the style or, on the keyboard, the menu state changes)
    void registerPromptIcons(const uint8_t *rdram, PromptStyle style, bool menu, int second, bool play)
    {
        if (!g_promptIcons)
            return;
        // the keycaps are player 2's own keys in a prompt he owns while he plays on the keyboard (the Start menu or
        // the statue he opened, his Test Your Might)
        const bool keys2 = !g_boxCrosses && style == PromptStyle::Keyboard && g_promptSetting < 0 && promptOwner() == 1 &&
                           PSPadBackend::player2Keys();
        const uint32_t key = static_cast<uint32_t>(style) | (menu && style == PromptStyle::Keyboard ? 0x10u : 0u) |
                             (play ? 0x20u : 0u) | static_cast<uint32_t>(second + 1) << 8 |
                             (g_boxPictures ? 0x40u : 0u) | (g_boxCrosses ? 0x80u : 0u) | (keys2 ? 0x10000u : 0u);
        if (rdram[0x0052D910u + '='] == 0u) // the fonts not loaded yet
            return;
        // The normal font has no stick glyphs: its character map gives ']' and '`' glyph 0, its "A" (Photo Mode's
        // footer read "A Move A Look"). They take the glyphs of two accented capitals, the same size (the user: both
        // sticks alike; the degree sign's small cell made one tiny), which the loop below paints with the stick icons
        // as it paints the others: I with diaeresis, in no text of the disc's five languages, and U with circumflex,
        // once (the French "Kasse-kroute"); those two letters are drawn as I and U in this font
        bool sticksMapped = false; // just now: the cells registered again, the sticks among them
        if (uint8_t *map = const_cast<uint8_t *>(rdram) + kNormalFontMapAt;
            map[']'] == 0u && map['`'] == 0u && map[0xCF] != 0u && map[0xDB] != 0u)
        {
            map[']'] = map[0xCF];
            map['`'] = map[0xDB];
            map[0xCF] = map['I'];
            map[0xDB] = map['U'];
            // and icon-sized cells (the user: bigger, both alike): the letters' are 8 and 10 texels wide, the
            // icons' 12 or 13; two free 12x13 areas at the right edge of the font's 128x128 page (no glyph's
            // rectangle reaches them), the glyphs drawn at their new size
            constexpr float kStickCells[2][4] = {{116.0f, 43.0f, 128.0f, 56.0f}, {116.0f, 56.0f, 128.0f, 69.0f}};
            for (int s = 0; s < 2; ++s)
                for (int i = 0; i < 4; ++i)
                {
                    const float uv = kStickCells[s][i] / 128.0f;
                    std::memcpy(const_cast<uint8_t *>(rdram) + kNormalFontAt + 0x6EFCu + map[s == 0 ? ']' : '`'] * 16u + i * 4u, &uv, 4);
                }
            sticksMapped = true;
        }
        if (key == g_promptIconKey && !sticksMapped)
            return;
        g_promptIconKey = key;
        for (const PromptPage &page : kPromptPages)
        {
            auto set = std::make_shared<GSTextureOverlay::Set>();
            // with the game's own textures (no HD pack) the pictures take the texture's own size, as its own glyphs
            // (the user, 2026-12-19: the classic look for every picture the port adds)
            set->texelSized = g_mightRetro;
            if (page.font)
            {
                for (const char c : std::string(kPromptChars))
                {
                    const char *dual = second >= 0 && !play ? std::strchr(kDualTo, c) : nullptr;
                    std::string file =
                        second >= 0 && play && c == kPlayDualTo ? promptIconFile(kPlayDualFrom, static_cast<PromptStyle>(second), false, true)
                        : dual ? promptIconFile(kDualFrom[dual - kDualTo], static_cast<PromptStyle>(second), true, true)
                               : promptIconFile(c, style, menu, keys2);
                    if (g_boxCrosses)
                    {
                        if (const char *at = static_cast<const char *>(std::memchr(kBoxCrossChars, c, 4)))
                            file = promptIconFile('=', boxStyleOf(static_cast<int>(at - kBoxCrossChars) + 1), false);
                        else if (c == kBoxCross2Key)
                        {
                            const std::vector<int> &keys = g_promptPlayer2.buttons[PS2PadBindings::Cross].keys;
                            file = keys.empty() ? std::string() : keycapFile(keys[0]);
                        }
                    }
                    const uint32_t glyph = rdram[page.map + static_cast<uint8_t>(c)];
                    if (file.empty() || glyph == 0u)
                        continue;
                    float r[4];
                    for (int i = 0; i < 4; ++i)
                        r[i] = readF32(rdram, page.font + 0x6EFCu + glyph * 16u + i * 4u);
                    if (page.map == kNormalFontMapAt && (c == ']' || c == '`'))
                    {
                        // the two sticks alike (the user: the circle and the letter the same size): each in the
                        // same area, the smaller of the two glyphs' sizes, in the middle of its glyph, the rest of
                        // the glyph cleared (the borrowed letters' cells differ a little)
                        float common[2] = {1.0f, 1.0f};
                        for (const char s : {']', '`'})
                            if (const uint32_t g = rdram[page.map + static_cast<uint8_t>(s)])
                                for (int i = 0; i < 2; ++i)
                                    common[i] = std::min(common[i], readF32(rdram, page.font + 0x6EFCu + g * 16u + (i + 2) * 4u) -
                                                                        readF32(rdram, page.font + 0x6EFCu + g * 16u + i * 4u));
                        GSTextureOverlay::Cell clear; // the whole glyph cleared first (a cell without a picture)
                        clear.u0 = r[0], clear.v0 = r[1], clear.u1 = r[2], clear.v1 = r[3];
                        set->cells.push_back(clear);
                        const float mu = (r[0] + r[2]) * 0.5f, mv = (r[1] + r[3]) * 0.5f;
                        GSTextureOverlay::Cell cell = promptCell(file, mu - common[0] * 0.5f, mv - common[1] * 0.5f,
                                                                 mu + common[0] * 0.5f, mv + common[1] * 0.5f);
                        trimToContent(cell, 0.06f);
                        set->cells.push_back(std::move(cell));
                        continue;
                    }
                    GSTextureOverlay::Cell cell = promptCell(file, r[0], r[1], r[2], r[3]);
                    if (page.map == kNormalFontMapAt) // a little bigger in their cells (the user: all of them)
                        trimToContent(cell, 0.06f);
                    set->cells.push_back(std::move(cell));
                }
                // the controller box's pictures (g_boxPictures), a kind per spare glyph of the large font, each in
                // the same area in the middle of its glyph (the glyphs differ in size: a picture fitted to the whole
                // of each came out larger in one than in another)
                float common[2] = {1.0f, 1.0f};
                for (int kind = 0; kind < kDeviceKinds && g_boxPictures && page.map == 0x0052D910u; ++kind)
                    if (const uint32_t glyph = rdram[page.map + static_cast<uint8_t>(kDeviceChars[kind])])
                        for (int i = 0; i < 2; ++i)
                            common[i] = std::min(common[i], readF32(rdram, page.font + 0x6EFCu + glyph * 16u + (i + 2) * 4u) -
                                                                readF32(rdram, page.font + 0x6EFCu + glyph * 16u + i * 4u));
                for (int kind = 0; kind < kDeviceKinds && g_boxPictures && page.map == 0x0052D910u; ++kind)
                {
                    const uint32_t glyph = rdram[page.map + static_cast<uint8_t>(kDeviceChars[kind])];
                    const std::string file = deviceFile(kind);
                    if (file.empty() || glyph == 0u)
                        continue;
                    float r[4];
                    for (int i = 0; i < 4; ++i)
                        r[i] = readF32(rdram, page.font + 0x6EFCu + glyph * 16u + i * 4u);
                    GSTextureOverlay::Cell clear; // the whole glyph cleared first (a cell without a picture)
                    clear.u0 = r[0], clear.v0 = r[1], clear.u1 = r[2], clear.v1 = r[3];
                    set->cells.push_back(clear);
                    const float mu = (r[0] + r[2]) * 0.5f, mv = (r[1] + r[3]) * 0.5f;
                    GSTextureOverlay::Cell cell = promptCell(file, mu - common[0] * 0.5f, mv - common[1] * 0.5f,
                                                             mu + common[0] * 0.5f, mv + common[1] * 0.5f);
                    // the glyph shows about 1.35 times taller than its texels (a 1.45:1 controller came out 1.08:1)
                    squashCell(cell, 0.74f);
                    cell.fullDetail = true; // sharp in a texel-sized set as well

                    set->cells.push_back(std::move(cell));
                }
            }
            else if (page.cells == kMightCells)
                mightCells(*set, style, menu, keys2);
            else
                for (const AtlasCell &cell : std::span(page.cells, page.cellCount))
                {
                    const std::string file = promptIconFile(cell.c, style, menu, keys2);
                    if (!file.empty())
                        set->cells.push_back(promptCell(file, cell.u0, cell.v0, cell.u1, cell.v1));
                }
            std::fprintf(stderr, "[mksm-prompts] %s: %zu icon cells (%s%s)\n", page.name, set->cells.size(),
                         style == PromptStyle::Xbox ? "xbox" : style == PromptStyle::Keyboard ? "keyboard"
                         : style == PromptStyle::Nintendo ? "nintendo" : "playstation",
                         key & 0x10u ? ", menu" : "");
            GSTextureOverlay::set(page.tex, page.clut, std::move(set));
        }
    }

    // MKSM_TRACE_PROMPT_TEXT=1: each game text fetched once per caller, with its id and the caller ([mksm-prompts])
    void textGetBefore(uint8_t *, R5900Context *ctx)
    {
        static const bool trace = std::getenv("MKSM_TRACE_PROMPT_TEXT") != nullptr;
        if (!trace)
            return;
        static std::set<uint64_t> seen;
        const uint32_t id = getRegU32(ctx, 4), from = getRegU32(ctx, 31);
        if (seen.insert((uint64_t(id) << 32) | from).second)
            std::fprintf(stderr, "[mksm-prompts] text 0x%X from 0x%X\n", id, from);
    }

    // MKSM_TRACE_FONT=1: once, the glyph cell of each prompt character in the normal and large fonts ([mksm-font]:
    // the character, the glyph index from the maps 0x52D810 / 0x52D910, its rectangle at font + 0x6EFC, u0,v0-u1,v1 normalized)
    void traceFontCells(const uint8_t *rdram)
    {
        static const bool on = [] { const char *t = std::getenv("MKSM_TRACE_FONT"); return t && std::atoi(t) != 0; }();
        static bool done = false;
        if (!on || done || rdram[0x0052D810u + '='] == 0u)
            return;
        done = true;
        static const struct { uint32_t font, map; const char *name; } kFonts[] = {
            {0x006DD130u, 0x0052D810u, "normal"}, {0x006CC350u, 0x0052D910u, "large"}};
        for (const auto &font : kFonts) // the struct's first words (where its texture's GS address is kept)
        {
            std::string words;
            for (uint32_t i = 0; i < 0x80u; i += 4u)
            {
                char w[16];
                std::snprintf(w, sizeof w, " %08x", readU32(rdram, font.font + i));
                words += w;
            }
            std::fprintf(stderr, "[mksm-font] %s struct:%s\n", font.name, words.c_str());
        }
        for (const auto &font : kFonts)
            for (const char c : std::string("=~*|#$^@`]{}<>?"))
            {
                const uint32_t glyph = rdram[font.map + static_cast<uint8_t>(c)];
                float r[4];
                for (int i = 0; i < 4; ++i)
                    r[i] = readF32(rdram, font.font + 0x6EFCu + glyph * 16u + i * 4u);
                std::fprintf(stderr, "[mksm-font] %s '%c' glyph %u rect %.2f,%.2f-%.2f,%.2f\n", font.name, c, glyph, r[0], r[1],
                             r[2], r[3]);
            }
    }

    void textGetAfter(uint8_t *rdram, R5900Context *ctx)
    {
        traceFontCells(rdram);
        int second = -1;
        PromptStyle style = promptStyle();
        if (g_inPause.load() > 0)
            g_selectFooterAt = menuClockMs(); // the pause's loop is one long call: its prompts are both players'
        if (menuClockMs() - g_selectFooterAt.load() <= 300)
        {
            style = footerStyle();
            second = dualStyle(style);
        }
        bool play = false;
        // both players stand where R2 activates something, or a Ko-op prompt of play with nobody in an R2 trigger
        // (the exits: their triggers are not the "actionButton" condition, either player takes them): player one's
        // icon and player two's (the user, 2026-12-18)
        const bool coopPlay = g_gameModeNow.load() == 1u && menuClockMs() - g_playSeenAt.load() < 250;
        if (second < 0 && g_promptIcons && g_promptSetting < 0 && promptOwner() < 0 &&
            (rangeMask() == 3u || (coopPlay && rangeMask() == 0u)))
        {
            style = footerStyle();
            const PromptStyle other = styleOf(PSPadBackend::portInputDevice(1), PSPadBackend::portGamepadName(1));
            if (other != style || (other == PromptStyle::Keyboard && PSPadBackend::player2Keys()))
            {
                second = static_cast<int>(other);
                play = true;
            }
        }
        registerPromptIcons(rdram, style, style == PromptStyle::Keyboard && menuOpen(), second, play);
        if ((style == PromptStyle::PlayStation && second < 0) || g_promptBuffer == 0u)
            return;
        const uint32_t source = getRegU32(ctx, 2) & 0x1FFFFFFFu;
        if (source == 0u || source >= PS2_RAM_SIZE)
            return;
        const char *text = reinterpret_cast<const char *>(rdram + source);
        const size_t length = strnlen(text, PS2_RAM_SIZE - source);
        if (std::strpbrk(std::string(text, length).c_str(), kPromptChars) == nullptr)
            return;
        const bool menu = style == PromptStyle::Keyboard && menuOpen();
        // the footer's glyph texts (a prompt character alone) get the second player's icon
        const bool dual = second >= 0 && g_inSelectFooter.load() && length == 1u && std::strchr(kDualFrom, text[0]) != nullptr;
        const bool playDual = play && std::strchr(std::string(text, length).c_str(), kPlayDualFrom) != nullptr;
        // a sentence of a menu both players drive (the Select pause, the debug menu: "Press X/A To Select Room"):
        // each of its buttons with player two's after it, player one's first
        const bool menuDual = second >= 0 && !dual && !play && g_inPause.load() > 0 &&
                              std::strpbrk(std::string(text, length).c_str(), kDualFrom) != nullptr;
        const uint32_t key = static_cast<uint32_t>(style) | (menu ? 0x10u : 0u) | (playDual ? 0x20u : 0u) |
                             (menuDual ? 0x40u : 0u) |
                             (dual || playDual || menuDual ? static_cast<uint32_t>(second + 1) << 8 : 0u);
        uint32_t slot;
        if (const auto it = g_promptSlotOf.find(source); it != g_promptSlotOf.end())
            slot = it->second;
        else
        {
            slot = g_promptNext;
            g_promptNext = (g_promptNext + 1u) % kPromptSlots;
            if (g_promptSlots[slot].source != 0u)
                g_promptSlotOf.erase(g_promptSlots[slot].source);
            g_promptSlots[slot] = PromptSlot{source, 0xFFFFFFFFu};
            g_promptSlotOf[source] = slot;
        }
        PromptSlot &entry = g_promptSlots[slot];
        const uint32_t address = g_promptBuffer + slot * kPromptSlotSize;
        if (entry.key != key)
        {
            std::string out;
            for (size_t i = 0; i < length; ++i)
            {
                // an icon drawn in its cell keeps the character (patches/0101)
                const std::string with = promptIconFile(text[i], style, menu).empty() ? promptFor(text[i], style, menu) : std::string();
                out += with.empty() ? std::string(1, text[i]) : with;
            }
            if (dual)
                out = std::string(1, text[0]) + "/" + kDualTo[std::strchr(kDualFrom, text[0]) - kDualFrom];
            if (playDual)
                for (size_t at = out.find(kPlayDualFrom); at != std::string::npos; at = out.find(kPlayDualFrom, at + 3u))
                    out.replace(at, 1u, std::string{kPlayDualFrom, '/', kPlayDualTo});
            if (menuDual)
                for (size_t at = out.find_first_of(kDualFrom); at != std::string::npos; at = out.find_first_of(kDualFrom, at + 3u))
                    out.replace(at, 1u, std::string{out[at], '/', kDualTo[std::strchr(kDualFrom, out[at]) - kDualFrom]});
            if (out.size() + 1u > kPromptSlotSize)
                return; // too long for a slot: the icons stay
            std::memcpy(rdram + address, out.c_str(), out.size() + 1u);
            entry.key = key;
        }
        setReturnU32(ctx, address);
    }

    // The game's sound calls (0x31C600 a plain id, 0x31AA00 a bank's variation group) read f12 (the volume) to f17:
    // 1.0, 0, 0, 0, -1.0 (no volume override), 0, as the game's own wrappers set them. Returns the handle, 0 when
    // nothing played (the sound not loaded, or the sound off during a load).
    constexpr uint32_t kSoundSystem = 0x006FA978u;
    uint32_t playGameSound(uint8_t *rdram, R5900Context *ctx, uint32_t function, std::initializer_list<uint32_t> arguments)
    {
        if (g_displayRuntime == nullptr)
            return 0u;
        const float kept[4] = {ctx->f[14], ctx->f[15], ctx->f[16], ctx->f[17]};
        ctx->f[14] = 0.0f;
        ctx->f[15] = 0.0f;
        ctx->f[16] = -1.0f;
        ctx->f[17] = 0.0f;
        const uint32_t handle = callGameFunctionF(rdram, ctx, g_displayRuntime, function, arguments, 1.0f, 0.0f);
        for (int i = 0; i < 4; ++i)
            ctx->f[14 + i] = kept[i];
        return handle;
    }

    // the slot of a loaded bank of the sound system holding a variation group (-1 none): the slots (count at +0xC,
    // 0x18 bytes each from *(+0x14)) hold the bank's header at +4 (0: nothing loaded) and its groups at +0xC (a count,
    // then records: id, takes n, cursor, n take ids)
    int soundGroupSlot(const uint8_t *rdram, uint32_t group)
    {
        const auto valid = [](uint32_t a, uint32_t size) { return a >= 0x00100000u && a + size <= PS2_RAM_SIZE; };
        const uint32_t count = readU32(rdram, kSoundSystem + 0xCu);
        const uint32_t slots = readU32(rdram, kSoundSystem + 0x14u) & 0x1FFFFFFFu;
        if (count > 64u || !valid(slots, count * 0x18u))
            return -1;
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t slot = slots + i * 0x18u;
            const uint32_t groups = readU32(rdram, slot + 0xCu) & 0x1FFFFFFFu;
            if (readU32(rdram, slot + 4u) == 0u || !valid(groups, 4u))
                continue;
            const uint32_t records = readU32(rdram, groups);
            uint32_t at = groups + 4u;
            for (uint32_t r = 0; r < records && r < 4096u && valid(at, 12u); ++r)
            {
                const uint32_t takes = readU32(rdram, at + 4u);
                if (readU32(rdram, at) == group)
                    return static_cast<int>(i);
                if (takes > 256u)
                    break;
                at += 12u + 4u * takes;
            }
        }
        return -1;
    }


    void padBoxFrame(uint8_t *rdram, R5900Context *ctx)
    {
        ++g_padBoxFrames;
        if (g_padAssign)
        {
            // each side's row of devices: while the player is asked every one he may choose (player 1: every gamepad
            // connected and the keyboard; player 2: the gamepads but player 1's, and the keyboard when player 2 has
            // keys of its own), the prompt's button cycling through their kinds; once chosen the one chosen; player
            // 2 before his turn the controller he has (the user, 2026-12-18)
            const int step = PSPadBackend::assignStep();
            const auto device = [](const std::string &name)
            {
                const PromptStyle style = styleOf(PSPadBackend::InputDevice::Gamepad, name);
                return style == PromptStyle::Xbox          ? kDeviceXbox
                       : style == PromptStyle::PlayStation ? kDevicePlayStation
                       : style == PromptStyle::Nintendo    ? kDeviceNintendo
                                                           : kDeviceKeyboard;
            };
            std::string name1, name2;
            const bool pad1 = PSPadBackend::playerGamepad(0, name1);
            const bool keys2 = PSPadBackend::player2Keys();
            for (int side = 0; side < g_padAssignPlayers; ++side)
            {
                int kinds[kBoxRowMax], kindCount = 0;
                int &count = g_boxRowCount[side];
                count = 0;
                const auto add = [&](int kind)
                {
                    if (count >= kBoxRowMax)
                        return;
                    if (std::find(kinds, kinds + kindCount, kind) == kinds + kindCount)
                        kinds[kindCount++] = kind;
                    g_boxRow[side][count++] = kind;
                };
                const bool kept = side < g_padAssignFrom || side > g_padAssignTo;
                if (kept || side < step)
                {
                    // chosen, or kept
                    // (no controller and no keys read: the empty picture, not the keyboard)
                    if (side == 0)
                        add(pad1 ? device(name1) : PSPadBackend::keyboardOn() ? kDeviceKeyboard : kDeviceNone);
                    else if (PSPadBackend::player2OnKeyboard())
                        add(kDeviceKeyboard);
                    else
                        add(PSPadBackend::playerGamepad(1, name2) ? device(name2) : keys2 ? kDeviceKeyboard : kDeviceNone);
                }
                else if (side == step)
                {
                    // asked: the gamepads he may choose (not the other player's), and the keyboard
                    const std::vector<std::string> pads = PSPadBackend::availableGamepads(side);
                    for (size_t i = 0; i < pads.size() && count < kBoxRowMax - 1; ++i)
                        add(device(pads[i]));
                    if ((side == 0 && PSPadBackend::keyboardOn()) || keys2) // not with controllers only
                        add(kDeviceKeyboard);
                    if (count == 0)
                        add(kDeviceNone);
                }
                else
                    add(PSPadBackend::playerGamepad(1, name2) ? device(name2) : keys2 ? kDeviceKeyboard : kDeviceNone);
                g_boxCurrent[side] = kinds[((menuClockMs() - g_padBoxSince) / kPadBoxIconMs) % std::max(kindCount, 1)];
            }
            g_boxPictures = g_boxCrosses = true;
            registerPromptIcons(rdram, PromptStyle::Xbox, false, -1, false); // the crosses: their own glyphs
        }
        else
            registerPromptIcons(rdram, promptStyle(), false, -1, false); // the rotating icon (promptStyle), or the controller's own
        // a controller there again (the same one, a new one or another one pressing: whichever presses Cross now plays
        // player 1, PSPadBackend::setPlayer1Choosing), the box asks to confirm (the user, 2026-12-18); the PC text only
        // (the reworded message begins "Controller "), so Classic mode and the other languages keep the game's
        {
            // the box draws a copy (strcpy 0x475074 into its text records before its loop): every copy is rewritten
            static std::string lostText;
            static std::vector<uint32_t> copies;
            if (g_padBoxFrames == 1)
            {
                lostText = guestString(rdram, g_padBoxText, 640);
                copies.assign(1, g_padBoxText);
                const std::string_view ram(reinterpret_cast<const char *>(rdram), PS2_RAM_SIZE);
                if (lostText.size() > 16u)
                    for (size_t at = ram.find(lostText); at != std::string_view::npos && copies.size() < 8u;
                         at = ram.find(lostText, at + 1))
                        if (at != g_padBoxText && ram[at + lostText.size()] == '\0')
                            copies.push_back(static_cast<uint32_t>(at));
            }
            if (lostText.rfind("Controller ", 0) == 0)
            {
                // in a two-player mode the message names the player ("Player 2's controller has been ..."; the user,
                // 2026-12-18): port n is player n's
                const uint32_t mode = g_gameModeNow.load();
                const bool two = mode == 1u || mode == 2u;
                std::string lost = lostText;
                char who[32];
                std::snprintf(who, sizeof(who), two ? "Player %u's controller" : "Controller %u", g_padBoxPort);
                if (const size_t at = lost.find(" has been"); at != std::string::npos)
                    lost.replace(0, at, who);
                // no longer than the game's text, whose copies the box keeps (the player's name is 9 letters more)
                for (const auto &[from, to] : {std::pair<const char *, const char *>{"Connect controller back", "Connect it back"},
                                               {", and press", " and press"}})
                    if (const size_t at = lost.find(from); two && at != std::string::npos)
                        lost.replace(at, std::strlen(from), to);
                if (lost.size() > lostText.size())
                    lost = lostText;
                char reconnected[112];
                std::snprintf(reconnected, sizeof(reconnected), "%s reconnected, please press = to confirm.", who);
                std::string want =
                    PSPadBackend::padLost(static_cast<int>(g_padBoxPort) - 1) ? lost : std::string(reconnected);
                if (g_padAssign && g_padAssignPlayers == 1)
                {
                    // one player: a line as the two players' (the side below says what to press; the user,
                    // 2026-12-18: the game's three lines were too large over it)
                    std::string name;
                    char line[64];
                    std::snprintf(line, sizeof(line),
                                  PSPadBackend::assignStep() >= 1       ? "Ready."
                                  : PSPadBackend::playerGamepad(0, name) ? "Controller %u reconnected."
                                                                         : "Controller %u has been disconnected.",
                                  g_padBoxPort);
                    want = line;
                }
                else if (g_padAssign)
                {
                    std::string name;
                    const int step = PSPadBackend::assignStep();
                    // no button in it: the box's prompt glyphs carry the sides' buttons
                    want = step == 0   ? "Player 1, confirm your controller."
                           : step >= 2 ? "Both players are ready."
                                       : "Player 2, confirm your controller.";
                }
                if (guestString(rdram, g_padBoxText, 640) != want)
                {
                    for (const uint32_t copy : copies)
                        for (size_t i = 0; i <= want.size(); ++i)
                            rdram[(copy + static_cast<uint32_t>(i)) & 0x01FFFFFFu] =
                                static_cast<uint8_t>(i < want.size() ? want[i] : '\0');
                    std::fprintf(stderr, "[mksm-pad] the box's text (%zu copies): %s\n", copies.size(), want.c_str());
                }
            }
        }
        if (g_padBoxFrames != 1 || !g_padBoxExtras)
            return;
        // the in-game message box's own sound, then Shao Kahn: a random take of one of his taunt groups loaded now
        // (his battle taunts, the arena's voice lines: only in Kahn's Arena), with the game's own shuffle (0x31AA00)
        constexpr uint32_t kBoxSound = 0xC3745D1Cu;
        const uint32_t sound = playGameSound(rdram, ctx, 0x0031C600u, {kSoundSystem, kBoxSound, 0u});
        static const uint32_t kKahnGroups[] = {0xFEDCADEAu, 0x56E516CAu, 0x8D3BE233u};
        std::vector<std::pair<uint32_t, int>> loaded;
        for (const uint32_t group : kKahnGroups)
            if (const int slot = soundGroupSlot(rdram, group); slot >= 0)
                loaded.emplace_back(group, slot);
        uint32_t taunt = 0u;
        if (!loaded.empty())
        {
            static uint32_t pick = static_cast<uint32_t>(menuClockMs());
            pick = pick * 1103515245u + 12345u;
            const auto &[group, slot] = loaded[(pick >> 16) % loaded.size()];
            writeU32(rdram, 0x0052C124u, 1u); // as the voice command does around its call
            taunt = playGameSound(rdram, ctx, 0x0031AA00u, {kSoundSystem, static_cast<uint32_t>(slot), group, 0u});
            writeU32(rdram, 0x0052C124u, 0u);
            std::fprintf(stderr, "[mksm-pad] Shao Kahn's taunt group 0x%08X (slot %d): %s\n", group, slot,
                         taunt ? "playing" : "not played");
        }
        std::fprintf(stderr, "[mksm-pad] the box's sound %s%s\n", sound ? "playing" : "not played (not loaded)",
                     loaded.empty() ? "; no Shao Kahn voice loaded here" : "");
    }

    void installButtonPrompts(PS2Runtime &runtime)
    {
        if (const char *classic = std::getenv("MKSM_CLASSIC"); classic && *classic == '1')
            g_padBoxExtras = false; // Classic mode: the controller-disconnected box as the game made it
        const std::string setting = mksm_settings::value("controls.prompts");
        const char *env = std::getenv("MKSM_PROMPTS");
        const std::string choice = env && *env ? env : setting;
        g_promptSetting = choice == "playstation" ? static_cast<int>(PromptStyle::PlayStation)
                        : choice == "xbox"        ? static_cast<int>(PromptStyle::Xbox)
                        : choice == "keyboard"    ? static_cast<int>(PromptStyle::Keyboard)
                        : choice == "nintendo"    ? static_cast<int>(PromptStyle::Nintendo)
                                                  : -1;
        const char *icons = std::getenv("MKSM_PROMPT_ICONS");
        g_promptIcons = GSTextureOverlay::wanted() && !(icons && std::strcmp(icons, "0") == 0);
        if (g_promptIcons)
        {
            const std::filesystem::path root = mksm_settings::path().parent_path();
            std::error_code error;
            g_promptIconDir = root / "Packs" / "prompts";
            if (!std::filesystem::is_directory(g_promptIconDir / "xbox", error))
                g_promptIconDir = root / "assets" / "prompts"; // a build from the repository
            g_mightDir = g_promptIconDir / "might"; // the user's pucks (assets/prompts/might)
            const char *pack = std::getenv("PS2X_HD_TEXTURES"); // set by findTexturePack while the pack is used
            g_mightRetro = !(pack && *pack);
            std::fprintf(stderr, "[mksm-prompts] icons from %s\n", g_promptIconDir.string().c_str());
        }
        if (g_promptSetting == static_cast<int>(PromptStyle::PlayStation) && !g_promptIcons)
            return; // the game's own icons
        g_promptPlay = PS2PadBindings::fromEnvironment();
        g_promptMenu = PS2PadBindings::menuFromEnvironment(g_promptPlay);
        g_promptPlayer2 = PS2PadBindings::player2FromEnvironment();
        g_promptPlayer2Menu = PS2PadBindings::player2Menu(g_promptPlayer2);
        g_promptBuffer = runtime.guestMalloc(kPromptSlots * kPromptSlotSize, 16u);
        if (g_promptBuffer == 0u)
        {
            std::fprintf(stderr, "[mksm] no guest memory for the button prompts\n");
            return;
        }
        g_promptSlots.assign(kPromptSlots, PromptSlot{});
        if (installGuestHook(runtime, g_textGetHook, textGetBefore, textGetAfter))
            std::fprintf(stderr, "[mksm] button prompts: %s\n", choice.empty() ? "auto" : choice.c_str());
        if (g_promptIcons && g_promptSetting < 0)
            installGuestHook(runtime, g_textDrawHook, textDrawBefore, nullptr);
        if (g_promptSetting < 0)
        {
            installGuestHook(runtime, g_pauseLoopHook, pauseLoopBefore, pauseLoopAfter);
            installGuestHook(runtime, g_saveLoopHook, saveLoopBefore, saveLoopAfter);
            installGuestHook(runtime, g_rangeClearHook, rangeClearBefore, nullptr);
        }
    }

    void installMenuControls(PS2Runtime &runtime)
    {
        const char *trace = std::getenv("MKSM_TRACE_MENU");
        g_traceMenu = trace && std::strcmp(trace, "0") != 0;
        if (!g_listDrawHook.installed)
            installGuestHook(runtime, g_listDrawHook, listDrawBefore, listDrawAfter);
        if (!g_screenRenderHook.installed)
            installGuestHook(runtime, g_screenRenderHook, screenRenderBefore, screenRenderAfter);
        installGuestHook(runtime, g_messageUpdateHook, messageUpdateBefore, messageUpdateAfter);
        installGuestHook(runtime, g_playMenuHook, playMenuBefore, playMenuAfter);
        if (g_traceMenu)
            std::thread(menuTraceLoop).detach();
    }

    // ---- The hook menu (MKSM_HOOK=1, mods.mksmhook) -----------------------------------------------------------------
    // Our own trainer menu, inspired by MKSMHook by ermaccer (github.com/ermaccer/MKSMHook; written for the US release
    // on a PCSX2 fork): its features rebuilt here for the PAL disc from its behaviour, with the PAL addresses mapped in
    // docs/research/2026-12-13-mksmhook-integration.md. None of its code is used, nor its ELF. Where the hook writes jumps into the
    // game's code, whole functions are wrapped:
    // - 0x1D7738 (the per-frame state update, its three callers the game's loops): after it, L3 (F7 on the keyboard,
    //   z_settings.cpp) opens and closes the menu, which is updated and drawn with the game's centred text (0x2F53A0)
    //   as the hook lays it out: four pages (Camera, Game, Enemy Spawner, Misc), D-pad up and down move, Cross enters,
    //   switches or adds one, Circle takes one away, Triangle goes back to the pages.
    // - 0x1EB198 (the player's control, one caller): skipped while the menu is open.
    // - 0x13CCD0 (the character select's update, reached only through the pointers at 0x573C9C and 0x4B0C5C, which the
    //   runtime resolves by address): after it, Up and Down on either pad change the character of the box under that
    //   player's cursor (struct 0x5CC8F0: +0x3C, +0x40 the cursors, +0x4C seven boxes of {state, name text, character},
    //   names at game text 1660 + character, 0 to 90).
    // - 0x36F748 (the camera manager's update, a0 the manager): with the free camera on, the current camera's virtual
    //   update is skipped and its position (+0x140) and rotation (+0x150), and the global copies the renderer reads
    //   (0x6CBDD0, 0x6CBDE0), are written from the free camera's own, steered with the pad as the hook does on a pad:
    //   the world's axes (D-pad X and Z, L1 / R1 up and down), Square / Circle, Triangle / Cross and L2 / R2 turn,
    //   Select faster. The hook's keyboard-only modes (camera-relative movement through the matrix 0x2250B8, its G and
    //   H keys) are not rebuilt.
    // Data as the hook writes it: the FOV (float 0x4F501C, 700), the update flag 0x511648 (set while the free camera
    // is on: the player and the enemies stand still), freeze characters (0x5160D4), the spawner's four enemy ids
    // (0x5160B0..BC) and amounts (0x5160C0..CC) with its spawn function 0x3082E8, the game mode through SetGameType
    // (0x166330) and the life bars' refresh 0x1EEAC0, the pause menu's Continue swapped for the debug menu as
    // MKSM_DEBUG_MENU does. The pad words are read as the game's own leaf readers do (gPxPad 0x6B4630: the pressed
    // edges of port n at +0x28 + n * 0x98, held buttons at +0x24, when bit n of +0x1C is set; the hook's bit layout,
    // L3 0x200). Each wrapped function and each game function called is checked by its first words; a feature whose
    // check fails is left out with a [mksm-hook] line.
    namespace hookmod
    {
        constexpr uint32_t kPxPad = 0x006B4630u;
        constexpr uint32_t kPadEdge = 0x002C7780u;
        constexpr uint32_t kPadRaw = 0x002C7628u;
        enum : uint16_t
        {
            kL2 = 0x0001u, kR2 = 0x0002u, kL1 = 0x0004u, kR1 = 0x0008u, kTriangle = 0x0010u, kCircle = 0x0020u,
            kCross = 0x0040u, kSquare = 0x0080u, kSelect = 0x0100u, kL3 = 0x0200u, kUp = 0x1000u, kRight = 0x2000u,
            kDown = 0x4000u, kLeft = 0x8000u
        };
        constexpr uint32_t kCameraManagerPointer = 0x004B23F0u; // GetCameraManager 0x143A68 returns it (makes it if 0)
        constexpr uint32_t kGetCameraManager = 0x00143A68u;
        constexpr uint32_t kCurrentCamera = 0x0036F848u;
        constexpr uint32_t kCameraPosition = 0x140u, kCameraRotation = 0x150u;
        constexpr uint32_t kGlobalCameraPosition = 0x006CBDD0u, kGlobalCameraRotation = 0x006CBDE0u;
        constexpr uint32_t kFov = 0x004F501Cu;
        constexpr float kFovDefault = 700.0f;
        constexpr uint32_t kUpdateFlag = 0x00511648u;
        constexpr uint32_t kFreezeCharacters = 0x005160D4u;
        constexpr uint32_t kSpawnerIds = 0x005160B0u, kSpawnerAmounts = 0x005160C0u;
        constexpr uint32_t kSpawnEnemies = 0x003082E8u;
        constexpr int32_t kLastCharacter = 90; // ids 0..90, as the hook
        constexpr uint32_t kCharacterNames = 1660u;
        constexpr uint32_t kSetGameType = 0x00166330u;
        constexpr uint32_t kRefreshLifeBars = 0x001EEAC0u;
        constexpr uint32_t kSelectScreen = 0x005CC8F0u;
        constexpr uint32_t kSelectBoxes = 7u;
        constexpr uint32_t kTextSlots = 40u, kTextSlotSize = 96u;

        GuestHook g_frameHook{0x001D7738u, 0x001D7AC8u, 0x27BDFF90u, "hook menu: the frame update", nullptr, 0u};
        GuestHook g_playerHook{0x001EB198u, 0x001EB5E0u, 0x27BDFF90u, "hook menu: the player control", nullptr, 0u};
        GuestHook g_selectHook{0x0013CCD0u, 0x0013DF90u, 0x27BDFF30u, "hook menu: the character select", nullptr, 0u};
        GuestHook g_cameraHook{0x0036F748u, 0x0036F7F8u, 0x27BDFFB0u, "hook menu: the camera update", nullptr, 0u};

        enum Item
        {
            FreeCamera, FovUp, FovDown, FovReset, UpdateFlag,
            ModeSingle, ModeVersus, ModeKoop, ModePractice,
            SpawnerId0, SpawnerId1, SpawnerId2, SpawnerId3,
            SpawnerAmount0, SpawnerAmount1, SpawnerAmount2, SpawnerAmount3,
            SpawnNow, SpawnerReset,
            DebugMenu, Freeze
        };

        struct Entry
        {
            Item item;
            const char *name;
            const char *tip;
        };

        struct Page
        {
            const char *name;
            std::vector<Entry> entries;
        };

        std::vector<Page> g_pages;
        int g_page = -1;  // -1: the list of pages
        bool g_spawnPending = false; // Spawn Enemies chosen: run after the frame update (frameAfter)
        int g_row = 0;
        bool g_open = false;
        bool g_freeCamera = false;
        bool g_cameraOn = false, g_fovOn = false, g_modeOn = false, g_spawnerOn = false, g_debugMenuOn = false;
        float g_cameraPosition[3] = {}, g_cameraRotation[3] = {};
        uint32_t g_textArea = 0;
        uint32_t g_textUsed = 0;
        PS2Runtime *g_runtime = nullptr;

        bool wordsMatch(const uint8_t *rdram, const char *feature, std::initializer_list<std::pair<uint32_t, uint32_t>> words)
        {
            for (const auto &[address, expected] : words)
                if (readU32(rdram, address) != expected)
                {
                    std::fprintf(stderr, "[mksm-hook] %s: 0x%08X holds %08X, %08X expected; left out\n", feature, address,
                                 readU32(rdram, address), expected);
                    return false;
                }
            return true;
        }

        uint16_t padWord(const uint8_t *rdram, uint32_t port, uint32_t offset)
        {
            if (port > 1u || ((rdram[kPxPad + 0x1Cu] >> port) & 1u) == 0u)
                return 0u;
            uint16_t value = 0;
            std::memcpy(&value, rdram + kPxPad + port * 0x98u + offset, sizeof(value));
            return value;
        }

        uint16_t padPressed(const uint8_t *rdram, uint32_t port) { return padWord(rdram, port, 0x28u); }
        uint16_t padHeld(const uint8_t *rdram, uint32_t port) { return padWord(rdram, port, 0x24u); }

        float readFloat(const uint8_t *rdram, uint32_t address)
        {
            float value;
            std::memcpy(&value, rdram + address, sizeof(value));
            return value;
        }

        void writeFloat(uint8_t *rdram, uint32_t address, float value) { std::memcpy(rdram + address, &value, sizeof(value)); }

        bool guestPointer(uint32_t address, uint32_t size)
        {
            return address >= 0x00100000u && address < 0x02000000u - size;
        }

        // the current camera, as 0x36F848(manager) finds it: the index at +0x18 within [+0x11C, +0x120], the cameras
        // from +0x1C; 0 when there is none
        uint32_t currentCamera(const uint8_t *rdram, uint32_t manager)
        {
            if (!guestPointer(manager, 0x200u))
                return 0u;
            const int32_t index = static_cast<int32_t>(readU32(rdram, manager + 0x18u));
            const int32_t first = static_cast<int32_t>(readU32(rdram, manager + 0x11Cu));
            const int32_t last = static_cast<int32_t>(readU32(rdram, manager + 0x120u));
            if (index < first || index > last || index - first >= 64)
                return 0u;
            const uint32_t camera = readU32(rdram, manager + 0x1Cu + static_cast<uint32_t>(index - first) * 4u);
            return guestPointer(camera, 0x200u) ? camera : 0u;
        }

        bool flagWord(const uint8_t *rdram, uint32_t address) { return readU32(rdram, address) != 0u; }

        bool toggleState(const uint8_t *rdram, Item item)
        {
            switch (item)
            {
            case FreeCamera: return g_freeCamera;
            case UpdateFlag: return flagWord(rdram, kUpdateFlag);
            case DebugMenu: return pauseEntryIsDebugMenu(rdram);
            case Freeze: return flagWord(rdram, kFreezeCharacters);
            default: return false;
            }
        }

        bool isToggle(Item item) { return item == FreeCamera || item == UpdateFlag || item == DebugMenu || item == Freeze; }
        bool isSpawnerId(Item item) { return item >= SpawnerId0 && item <= SpawnerId3; }
        bool isSpawnerAmount(Item item) { return item >= SpawnerAmount0 && item <= SpawnerAmount3; }

        uint32_t spawnerAddress(Item item)
        {
            return isSpawnerId(item) ? kSpawnerIds + 4u * (item - SpawnerId0) : kSpawnerAmounts + 4u * (item - SpawnerAmount0);
        }

        std::string characterName(uint8_t *rdram, int32_t id)
        {
            if (id == 0)
                return "None";
            std::string name = gameText(rdram, kCharacterNames + static_cast<uint32_t>(id));
            for (char &c : name)
                if (static_cast<unsigned char>(c) < 32u)
                    c = ' ';
            return name.empty() ? "?" : name;
        }

        std::string entryText(uint8_t *rdram, const Entry &entry)
        {
            char text[160];
            if (isToggle(entry.item))
                std::snprintf(text, sizeof text, "%s - %s", entry.name, toggleState(rdram, entry.item) ? "On" : "Off");
            else if (isSpawnerId(entry.item))
            {
                const int32_t id = static_cast<int32_t>(readU32(rdram, spawnerAddress(entry.item)));
                std::snprintf(text, sizeof text, "%s - %s (ID %03d)", entry.name, characterName(rdram, id).c_str(), id);
            }
            else if (isSpawnerAmount(entry.item))
                std::snprintf(text, sizeof text, "%s - %d", entry.name,
                              static_cast<int32_t>(readU32(rdram, spawnerAddress(entry.item))));
            else
                return entry.name;
            return text;
        }

        void setFreeCamera(uint8_t *rdram, bool on)
        {
            g_freeCamera = on;
            writeU32(rdram, kUpdateFlag, on ? 1u : 0u); // the player and the enemies stand still, as the hook does
            std::fprintf(stderr, "[mksm-hook] free camera %s\n", on ? "on" : "off");
        }

        void setGameMode(uint8_t *rdram, R5900Context *ctx, uint32_t mode)
        {
            callGameFunctionF(rdram, ctx, g_runtime, kSetGameType, {mode});
            callGameFunctionF(rdram, ctx, g_runtime, kRefreshLifeBars, {});
            static const char *const kNames[] = {"one player", "Ko-op", "Versus", "Practice"};
            std::fprintf(stderr, "[mksm-hook] game mode %u (%s)\n", mode, kNames[mode & 3u]);
        }

        // Cross (+1) or Circle (-1) on a row
        void activate(uint8_t *rdram, R5900Context *ctx, const Entry &entry, int step)
        {
            if (isSpawnerId(entry.item) || isSpawnerAmount(entry.item))
            {
                const uint32_t address = spawnerAddress(entry.item);
                int32_t value = static_cast<int32_t>(readU32(rdram, address)) + step;
                if (value > kLastCharacter)
                    value = 0;
                if (value < 0)
                    value = kLastCharacter;
                writeU32(rdram, address, static_cast<uint32_t>(value));
                return;
            }
            if (step < 0)
                return; // Circle only counts down
            switch (entry.item)
            {
            case FreeCamera: setFreeCamera(rdram, !g_freeCamera); break;
            case FovUp: writeFloat(rdram, kFov, readFloat(rdram, kFov) + 10.0f); break;
            case FovDown: writeFloat(rdram, kFov, readFloat(rdram, kFov) - 10.0f); break;
            case FovReset: writeFloat(rdram, kFov, kFovDefault); break;
            case UpdateFlag: writeU32(rdram, kUpdateFlag, flagWord(rdram, kUpdateFlag) ? 0u : 1u); break;
            case ModeSingle: setGameMode(rdram, ctx, 0u); break;
            case ModeKoop: setGameMode(rdram, ctx, 1u); break;
            case ModeVersus: setGameMode(rdram, ctx, 2u); break;
            case ModePractice: setGameMode(rdram, ctx, 3u); break;
            case SpawnNow:
                g_spawnPending = true; // run by the game when the frame update returns (frameAfter)
                g_open = false;        // as the hook: the menu closes
                break;
            case SpawnerReset:
                for (uint32_t i = 0; i < 4u; ++i)
                {
                    writeU32(rdram, kSpawnerIds + 4u * i, 0u);
                    writeU32(rdram, kSpawnerAmounts + 4u * i, 0u);
                }
                break;
            case DebugMenu: setPauseEntryDebugMenu(rdram, !pauseEntryIsDebugMenu(rdram)); break;
            case Freeze: writeU32(rdram, kFreezeCharacters, flagWord(rdram, kFreezeCharacters) ? 0u : 1u); break;
            default: break;
            }
        }

        int rowCount()
        {
            return g_page < 0 ? static_cast<int>(g_pages.size()) : static_cast<int>(g_pages[g_page].entries.size());
        }

        void updateMenu(uint8_t *rdram, R5900Context *ctx, uint16_t pressed)
        {
            if (pressed & kUp)
                --g_row;
            if (pressed & kDown)
                ++g_row;
            if (pressed & kTriangle)
            {
                g_page = -1;
                g_row = 0;
            }
            if (pressed & kCross)
            {
                if (g_page < 0)
                {
                    if (g_row >= 0 && g_row < rowCount())
                    {
                        g_page = g_row;
                        g_row = 0;
                    }
                }
                else if (g_row >= 0 && g_row < rowCount())
                    activate(rdram, ctx, g_pages[g_page].entries[g_row], +1);
            }
            if ((pressed & kCircle) && g_page >= 0 && g_row >= 0 && g_row < rowCount())
                activate(rdram, ctx, g_pages[g_page].entries[g_row], -1);
            const int count = rowCount();
            if (g_row >= count)
                g_row = 0;
            if (g_row < 0)
                g_row = count > 0 ? count - 1 : 0;
        }

        void drawText(uint8_t *rdram, R5900Context *ctx, int32_t x, int32_t y, uint32_t colour, uint32_t font,
                      const std::string &text)
        {
            if (g_textArea == 0u || g_textUsed >= kTextSlots)
                return;
            const uint32_t address = g_textArea + g_textUsed++ * kTextSlotSize;
            const size_t length = std::min<size_t>(text.size(), kTextSlotSize - 1u);
            std::memcpy(rdram + address, text.data(), length);
            rdram[address + length] = 0;
            callGameFunctionF(rdram, ctx, g_runtime, kDrawCenteredText,
                              {static_cast<uint32_t>(x), static_cast<uint32_t>(y), colour, font, address});
        }

        // the hook's layout: rows at 320 x 110 + 22 each, a shadow 5 pixels down and right, the selected row red, the
        // selected row's tip at y 395, the credit at the bottom
        void drawMenu(uint8_t *rdram, R5900Context *ctx)
        {
            constexpr uint32_t kShadow = 0xFFFFFFFFu, kNormal = 0x000000FFu, kSelected = 0xFF0000FFu;
            g_textUsed = 0;
            const int count = rowCount();
            for (int i = 0; i < count; ++i)
            {
                std::string text;
                const char *tip = nullptr;
                if (g_page < 0)
                    text = g_pages[i].name;
                else
                {
                    const Entry &entry = g_pages[g_page].entries[i];
                    text = entryText(rdram, entry);
                    tip = entry.tip;
                }
                if (i == g_row)
                {
                    // the row's tip, else how the menu is worked, with the controller's button icons
                    const std::string line =
                        withPrompts(tip && *tip ? tip : g_page < 0 ? "{/} Navigate   = Open" : "{/} Navigate   = Select   ~ Back");
                    drawText(rdram, ctx, 323, 398, kShadow, 1u, line);
                    drawText(rdram, ctx, 320, 395, kNormal, 1u, line);
                }
                drawText(rdram, ctx, 325, 115 + i * 22, kShadow, 2u, text);
                drawText(rdram, ctx, 320, 110 + i * 22, i == g_row ? kSelected : kNormal, 2u, text);
            }
            drawText(rdram, ctx, 320, 425, kNormal, 1u, "Hook menu - inspired by MKSMHook by ermaccer");
        }

        void noBefore(uint8_t *, R5900Context *) {}

        void frameAfter(uint8_t *rdram, R5900Context *ctx)
        {
            const uint16_t pressed = padPressed(rdram, 0u);
            if (pressed & kL3)
            {
                g_open = !g_open;
                std::fprintf(stderr, "[mksm-hook] menu %s\n", g_open ? "opened" : "closed");
            }
            // the camera as the game left it, the free camera's start
            if (g_cameraOn && !g_freeCamera)
                if (const uint32_t camera = currentCamera(rdram, readU32(rdram, kCameraManagerPointer)))
                    for (uint32_t i = 0; i < 3u; ++i)
                    {
                        g_cameraPosition[i] = readFloat(rdram, camera + kCameraPosition + 4u * i);
                        g_cameraRotation[i] = readFloat(rdram, camera + kCameraRotation + 4u * i);
                    }
            if (g_open)
            {
                markMenuOpen("mksmhook"); // the menu controls (W and S move too, Esc goes back)
                if (!(pressed & kL3))
                    updateMenu(rdram, ctx, pressed);
                if (g_open)
                    drawMenu(rdram, ctx);
            }
            // The spawner as guest code: the frame update has returned (pc at its return address), so the spawner is
            // entered as if called from there and returns to the frame update's caller (which keeps no result of it).
            // Called from host code it never came back: it loads the enemies' files and waits for them, and a wait
            // cannot let the other threads run inside a host call.
            if (g_spawnPending)
            {
                g_spawnPending = false;
                ctx->r[31] = _mm_set_epi64x(0, static_cast<int64_t>(static_cast<int32_t>(ctx->pc)));
                ctx->pc = kSpawnEnemies;
                std::fprintf(stderr, "[mksm-hook] spawning enemies\n");
            }
        }

        // the player's control, skipped while the menu is open (a fresh call only; a resumed one runs on)
        void playerControl(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == g_playerHook.address && g_open)
            {
                ctx->pc = getRegU32(ctx, 31);
                return;
            }
            g_playerHook.original(rdram, ctx, runtime);
        }

        // the free camera steered with the held buttons, as the hook's pad controls (25 units a frame, 50 with Select)
        void steerFreeCamera(const uint8_t *rdram)
        {
            const uint16_t held = padHeld(rdram, 0u);
            const float speed = (held & kSelect) ? 50.0f : 25.0f;
            if (held & kUp) g_cameraPosition[2] += speed;
            if (held & kDown) g_cameraPosition[2] -= speed;
            if (held & kLeft) g_cameraPosition[0] -= speed;
            if (held & kRight) g_cameraPosition[0] += speed;
            if (held & kL1) g_cameraPosition[1] += speed;
            if (held & kR1) g_cameraPosition[1] -= speed;
            if (held & kSquare) g_cameraRotation[1] -= speed;
            if (held & kCircle) g_cameraRotation[1] += speed;
            if (held & kTriangle) g_cameraRotation[0] += speed;
            if (held & kCross) g_cameraRotation[0] -= speed;
            if (held & kL2) g_cameraRotation[2] -= speed;
            if (held & kR2) g_cameraRotation[2] += speed;
        }

        void cameraUpdate(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc != g_cameraHook.address || !g_freeCamera)
            {
                g_cameraHook.original(rdram, ctx, runtime);
                return;
            }
            if (const uint32_t camera = currentCamera(rdram, getRegU32(ctx, 4)))
            {
                if (!g_open)
                    steerFreeCamera(rdram);
                for (uint32_t i = 0; i < 3u; ++i)
                {
                    writeFloat(rdram, camera + kCameraPosition + 4u * i, g_cameraPosition[i]);
                    writeFloat(rdram, camera + kCameraRotation + 4u * i, g_cameraRotation[i]);
                    writeFloat(rdram, kGlobalCameraPosition + 4u * i, g_cameraPosition[i]);
                    writeFloat(rdram, kGlobalCameraRotation + 4u * i, g_cameraRotation[i]);
                }
            }
            ctx->pc = getRegU32(ctx, 31);
        }

        // Up and Down on either pad change the character of the box under that player's cursor; the second pad only
        // on Versus' select (the main menu's row 0x5CA5AC is 2, Versus Mode: the select reads it; the game mode word is
        // set only after the select), the one where two players pick: elsewhere (one player, Ko-op, whose second player
        // joins in play, Survival) the second port can see the first pad's presses (player 2's hidden box changed with
        // player 1's)
        void selectAfter(uint8_t *rdram, R5900Context *)
        {
            const uint32_t ports = readU32(rdram, 0x005CA5ACu) == 2u ? 2u : 1u;
            for (uint32_t port = 0; port < ports; ++port)
            {
                const uint16_t pressed = padPressed(rdram, port);
                if ((pressed & (kUp | kDown)) == 0u)
                    continue;
                const uint32_t cursor = readU32(rdram, kSelectScreen + (port == 0u ? 0x3Cu : 0x40u));
                if (cursor >= kSelectBoxes)
                    continue;
                const uint32_t box = kSelectScreen + 0x4Cu + cursor * 12u;
                int32_t character = static_cast<int32_t>(readU32(rdram, box + 8u));
                if (pressed & kUp)
                    --character;
                if (pressed & kDown)
                    ++character;
                if (character < 0)
                    character = kLastCharacter;
                if (character > kLastCharacter)
                    character = 0;
                writeU32(rdram, box + 4u, kCharacterNames + static_cast<uint32_t>(character));
                writeU32(rdram, box + 8u, static_cast<uint32_t>(character));
                std::fprintf(stderr, "[mksm-hook] select: player %u's box %u is character %d (%s)\n", port + 1u, cursor,
                             character, characterName(rdram, character).c_str());
            }
        }

        void buildPages()
        {
            g_pages.clear();
            Page camera{"Camera", {}};
            if (g_cameraOn)
                camera.entries.push_back({FreeCamera, "Free Camera",
                                          "{}<>@$ Move   *|~=#^ Turn"});
            if (g_fovOn)
            {
                camera.entries.push_back({FovUp, "Increase FOV", "Only works in free camera."});
                camera.entries.push_back({FovDown, "Decrease FOV", "Only works in free camera."});
                camera.entries.push_back({FovReset, "Reset FOV", "Only works in free camera."});
            }
            camera.entries.push_back({UpdateFlag, "Update Flag", "Freezes player and entities while in free camera."});
            g_pages.push_back(camera);
            if (g_modeOn)
            {
                const char *tip = "Open and close the Start menu to refresh the life bars.";
                g_pages.push_back({"Game",
                                   {{ModeSingle, "Set Single Player Mode", tip},
                                    {ModeVersus, "Set Versus Mode", tip},
                                    {ModeKoop, "Set Ko-op Mode", tip},
                                    {ModePractice, "Set Practice Mode", tip}}});
            }
            if (g_spawnerOn)
            {
                Page spawner{"Enemy Spawner", {}};
                static const char *const kIds[] = {"Enemy 1", "Enemy 2", "Enemy 3", "Enemy 4"};
                static const char *const kAmounts[] = {"Enemy 1 Amount", "Enemy 2 Amount", "Enemy 3 Amount", "Enemy 4 Amount"};
                for (int i = 0; i < 4; ++i)
                {
                    spawner.entries.push_back({static_cast<Item>(SpawnerId0 + i), kIds[i], "= Next   | Previous"});
                    spawner.entries.push_back({static_cast<Item>(SpawnerAmount0 + i), kAmounts[i], "= More   | Fewer"});
                }
                spawner.entries.push_back({SpawnNow, "Spawn Enemies", ""});
                spawner.entries.push_back({SpawnerReset, "Reset Values", ""});
                g_pages.push_back(spawner);
            }
            Page misc{"Misc.", {}};
            if (g_debugMenuOn)
                misc.entries.push_back({DebugMenu, "Debug Menu", "Swaps the Continue option of the pause menu."});
            misc.entries.push_back({Freeze, "Freeze Characters", ""});
            g_pages.push_back(misc);
        }

        void install(PS2Runtime &runtime)
        {
            const char *flag = std::getenv("MKSM_HOOK");
            if (!flag || std::strcmp(flag, "1") != 0)
                return;
            g_runtime = &runtime;
            uint8_t *rdram = runtime.memory().getRDRAM();
            // the pad words as the game's readers find them (edge, held)
            if (!wordsMatch(rdram, "the pad reads (all features)",
                            {{kPadEdge, 0x0000182Du}, {kPadEdge + 0x1Cu, 0x9082001Cu}, {kPadEdge + 0x30u, 0x24020098u},
                             {kPadEdge + 0x3Cu, 0x94430028u}, {kPadRaw + 0x1Cu, 0x9082001Cu}, {kPadRaw + 0x3Cu, 0x94430024u}}) ||
                !wordsMatch(rdram, "the centred text (all features)", {{kDrawCenteredText, 0x27BDFF50u}}))
                return;
            g_textArea = runtime.guestMalloc(kTextSlots * kTextSlotSize, 16u);
            if (g_textArea == 0u)
            {
                std::fprintf(stderr, "[mksm-hook] no guest memory for the menu's text; hook menu off\n");
                return;
            }
            if (!wordsMatch(rdram, "the frame update (the menu)", {{g_frameHook.address, g_frameHook.firstWord}}) ||
                !installGuestHook(runtime, g_frameHook, noBefore, frameAfter))
            {
                std::fprintf(stderr, "[mksm-hook] the menu could not be installed; hook menu off\n");
                return;
            }
            if (!wordsMatch(rdram, "the player control (blocked while the menu is open)",
                            {{g_playerHook.address, g_playerHook.firstWord}}) ||
                !installGuestHook(runtime, g_playerHook, playerControl))
                std::fprintf(stderr, "[mksm-hook] the player is not held while the menu is open\n");
            // the camera manager's update (its first words, the call of the current camera, the virtual update and the
            // global copies), the manager's pointer in GetCameraManager and the current camera's reads
            g_cameraOn = wordsMatch(rdram, "the free camera",
                                    {{g_cameraHook.address, g_cameraHook.firstWord},
                                     {g_cameraHook.address + 0x10u, 0x0C0DBE12u}, // jal 0x36F848
                                     {g_cameraHook.address + 0x34u, 0x0060F809u}, // jalr v1
                                     {g_cameraHook.address + 0x40u, 0x26250140u}, // addiu a1, s1, 0x140
                                     {g_cameraHook.address + 0x58u, 0x2610BD50u}, // addiu s0, s0, -0x42B0 (0x6CBD50)
                                     {g_cameraHook.address + 0x60u, 0x26250150u}, // addiu a1, s1, 0x150
                                     {kGetCameraManager + 0x04u, 0x3C03004Bu}, {kGetCameraManager + 0x0Cu, 0x8C6223F0u},
                                     {kCurrentCamera, 0x8C830018u}, {kCurrentCamera + 0x04u, 0x8C85011Cu},
                                     {kCurrentCamera + 0x14u, 0x8C820120u}, {kCurrentCamera + 0x30u, 0x8C62001Cu}}) &&
                         installGuestHook(runtime, g_cameraHook, cameraUpdate);
            g_fovOn = readFloat(rdram, kFov) == kFovDefault;
            if (!g_fovOn)
                std::fprintf(stderr, "[mksm-hook] the FOV at 0x%08X is not 700; its rows are left out\n", kFov);
            g_modeOn = wordsMatch(rdram, "the game mode",
                                  {{kSetGameType, 0x27BDFFE0u}, {kRefreshLifeBars, 0x27BDFFD0u},
                                   {kRefreshLifeBars + 0x10u, 0x0C0599BEu}}) && // jal 0x1666F8, the game type
                       runtime.lookupFunction(kSetGameType) && runtime.lookupFunction(kRefreshLifeBars);
            g_spawnerOn = wordsMatch(rdram, "the enemy spawner", {{kSpawnEnemies, 0x27BDFEA0u}}) &&
                          runtime.lookupFunction(kSpawnEnemies);
            g_debugMenuOn = pauseEntryKnown(runtime);
            if (!g_debugMenuOn)
                std::fprintf(stderr, "[mksm-hook] the pause menu entry at 0x%06X is not the expected one; no Debug Menu row\n",
                             kPauseMenuEntry);
            if (!wordsMatch(rdram, "the NPC select", {{g_selectHook.address, g_selectHook.firstWord},
                                                       {0x00573C9Cu, g_selectHook.address},
                                                       {0x004B0C5Cu, g_selectHook.address}}) ||
                !installGuestHook(runtime, g_selectHook, noBefore, selectAfter))
                std::fprintf(stderr, "[mksm-hook] no NPC select on the character select\n");
            buildPages();
            std::fprintf(stderr, "[mksm-hook] hook menu (inspired by MKSMHook by ermaccer): L3 opens it; "
                                 "free camera %s, game mode %s, spawner %s, debug menu %s\n",
                         g_cameraOn ? "on" : "off", g_modeOn ? "on" : "off", g_spawnerOn ? "on" : "off",
                         g_debugMenuOn ? "on" : "off");
        }
    }

    // The Enhanced Camera (docs/research/2026-12-17-enhanced-camera.md): the rooms' follow cameras (the rail camera,
    // vtable 0x575090, and the fixed-position one, 0x575310) aim at the character and are rebuilt every frame; the
    // right stick only adds this frame's turning rate to their angles in 0x14C468(cam, rot[2]) (rot in radians, the
    // rates ramped by 0.02 a frame, so the view swings back once the stick is let go). Camera Hold
    // (enhancements.camera_hold) adds up what the stick turns instead, clamped, and gives that to the game's angles
    // every frame: the camera stays turned until Recenter Camera (L3, the key below Esc: controls.camera_recenter)
    // eases it back, the room switches to another camera, or the camera cuts (cam+0x1F4). The game's own smoothing
    // and walls are untouched (only the angles change, not the eye). Camera Speed (enhancements.camera_speed) scales
    // the turn; Camera Smoothing (enhancements.camera_smoothing) softens the follow cameras' target and eye lerps,
    // 0x36DFB8 / 0x36DFF0 (t in $f12, a0 the camera): t becomes 1 - (1 - t)^(1/s). MKSM_TRACE_CAMERA=1 logs the
    // hold ([mksm-camera]).
    namespace enhancedcam
    {
        constexpr uint32_t kVtableField = 0x2D4u, kCutFlag = 0x1F4u;
        constexpr uint32_t kRailVtable = 0x00575090u, kFixedVtable = 0x00575310u;
        constexpr float kHoldGain = 0.05f;     // of the game's per-frame turn: about 53 degrees a second, full stick
        constexpr float kHoldYawMax = 0.70f;   // radians, 40 degrees
        constexpr float kHoldPitchMax = 0.30f; // 17 degrees
        constexpr float kRecenterEase = 0.85f; // of the hold kept a frame while recentering
        GuestHook g_stickHook{0x0014C468u, 0x0014C860u, 0x27BDFF90u, "the camera's right stick", nullptr, 0u};
        GuestHook g_targetLerpHook{0x0036DFB8u, 0x0036DFF0u, 0x27BDFFE0u, "the camera target's lerp", nullptr, 0u};
        GuestHook g_eyeLerpHook{0x0036DFF0u, 0x0036E028u, 0x27BDFFE0u, "the camera eye's lerp", nullptr, 0u};
        std::atomic<bool> g_hold{false};
        std::atomic<float> g_speed{1.0f};
        std::atomic<int> g_smoothing{0};
        bool g_trace = false;
        uint32_t g_cam = 0, g_rot = 0, g_lastCam = 0;
        float g_before[2] = {0.0f, 0.0f};
        float g_holdPitch = 0.0f, g_holdYaw = 0.0f;
        bool g_recentering = false;

        bool followCamera(const uint8_t *rdram, uint32_t cam)
        {
            cam &= 0x1FFFFFFFu;
            if (cam < 0x00100000u || cam >= PS2_RAM_SIZE - 0x400u)
                return false;
            const uint32_t vtable = readU32(rdram, cam + kVtableField);
            return vtable == kRailVtable || vtable == kFixedVtable;
        }

        float readF(const uint8_t *rdram, uint32_t address)
        {
            float value;
            std::memcpy(&value, rdram + (address & 0x1FFFFFFFu), sizeof(value));
            return value;
        }
        void writeF(uint8_t *rdram, uint32_t address, float value)
        {
            std::memcpy(rdram + (address & 0x1FFFFFFFu), &value, sizeof(value));
        }

        void stickBefore(uint8_t *rdram, R5900Context *ctx)
        {
            g_cam = getRegU32(ctx, 4);
            g_rot = getRegU32(ctx, 5) & 0x1FFFFFFFu;
            if (g_rot == 0u || g_rot >= PS2_RAM_SIZE - 8u)
            {
                g_rot = 0u;
                return;
            }
            g_before[0] = readF(rdram, g_rot);
            g_before[1] = readF(rdram, g_rot + 4u);
        }

        void stickAfter(uint8_t *rdram, R5900Context *)
        {
            if (g_rot == 0u)
                return;
            const float speed = g_speed.load(std::memory_order_relaxed);
            const float turnPitch = readF(rdram, g_rot) - g_before[0], turnYaw = readF(rdram, g_rot + 4u) - g_before[1];
            const bool cut = followCamera(rdram, g_cam) && readU32(rdram, (g_cam & 0x1FFFFFFFu) + kCutFlag) != 0u;
            if (!g_hold.load(std::memory_order_relaxed))
            {
                g_holdPitch = g_holdYaw = 0.0f;
                if (speed != 1.0f)
                {
                    writeF(rdram, g_rot, g_before[0] + turnPitch * speed);
                    writeF(rdram, g_rot + 4u, g_before[1] + turnYaw * speed);
                }
                return;
            }
            if (g_cam != g_lastCam || cut)
            {
                if (g_trace && (g_holdPitch != 0.0f || g_holdYaw != 0.0f))
                    std::fprintf(stderr, "[mksm-camera] hold cleared (%s)\n", cut ? "a cut" : "another camera");
                g_holdPitch = g_holdYaw = 0.0f;
                g_recentering = false;
                g_lastCam = g_cam;
            }
            if (hookmod::padPressed(rdram, 0u) & hookmod::kL3)
            {
                g_recentering = true;
                if (g_trace)
                    std::fprintf(stderr, "[mksm-camera] recenter (pitch %.3f, yaw %.3f)\n", g_holdPitch, g_holdYaw);
            }
            if (turnPitch != 0.0f || turnYaw != 0.0f)
                g_recentering = false; // the stick takes over
            if (g_recentering)
            {
                g_holdPitch *= kRecenterEase, g_holdYaw *= kRecenterEase;
                if (std::fabs(g_holdPitch) < 0.002f && std::fabs(g_holdYaw) < 0.002f)
                    g_holdPitch = g_holdYaw = 0.0f, g_recentering = false;
            }
            g_holdPitch = std::clamp(g_holdPitch + turnPitch * kHoldGain * speed, -kHoldPitchMax, kHoldPitchMax);
            g_holdYaw = std::clamp(g_holdYaw + turnYaw * kHoldGain * speed, -kHoldYawMax, kHoldYawMax);
            writeF(rdram, g_rot, g_before[0] + g_holdPitch);
            writeF(rdram, g_rot + 4u, g_before[1] + g_holdYaw);
            static int traceFrames = 0;
            if (g_trace && (turnPitch != 0.0f || turnYaw != 0.0f) && ++traceFrames % 15 == 0)
                std::fprintf(stderr, "[mksm-camera] cam %08X turn %.3f %.3f hold %.3f %.3f\n", g_cam, turnPitch, turnYaw,
                             g_holdPitch, g_holdYaw);
        }

        void lerpBefore(uint8_t *rdram, R5900Context *ctx)
        {
            const int smoothing = g_smoothing.load(std::memory_order_relaxed);
            if (smoothing <= 0 || !followCamera(rdram, getRegU32(ctx, 4)))
                return;
            const float t = ctx->f[12];
            if (t > 0.0f && t < 1.0f)
            {
                ctx->f[12] = 1.0f - std::pow(1.0f - t, smoothing == 1 ? 1.0f / 1.6f : 1.0f / 2.5f);
                static int traced = 0;
                if (g_trace && traced < 4 && ++traced)
                    std::fprintf(stderr, "[mksm-camera] smoothing: lerp %.3f -> %.3f\n", t, ctx->f[12]);
            }
        }
        void noAfter(uint8_t *, R5900Context *) {}

        float parseSpeed(const char *text)
        {
            const float value = text && *text ? static_cast<float>(std::atof(text)) : 1.0f;
            return value >= 0.25f && value <= 4.0f ? value : 1.0f;
        }

        void install(PS2Runtime &runtime)
        {
            const char *hold = std::getenv("MKSM_CAMERA_HOLD");
            g_hold = hold && *hold == '1'; // unset: the default, 0
            g_speed = parseSpeed(std::getenv("MKSM_CAMERA_SPEED"));
            const char *smoothing = std::getenv("MKSM_CAMERA_SMOOTHING");
            g_smoothing = smoothing ? std::clamp(std::atoi(smoothing), 0, 2) : 0;
            const char *trace = std::getenv("MKSM_TRACE_CAMERA");
            g_trace = trace && *trace == '1';
            if (!installGuestHook(runtime, g_stickHook, stickBefore, stickAfter) ||
                !installGuestHook(runtime, g_targetLerpHook, lerpBefore, noAfter) ||
                !installGuestHook(runtime, g_eyeLerpHook, lerpBefore, noAfter))
            {
                std::fprintf(stderr, "[mksm] the camera enhancements are left out\n");
                return;
            }
            std::fprintf(stderr, "[mksm] camera: hold %s, speed %.2f, smoothing %d\n", g_hold.load() ? "on" : "off",
                         g_speed.load(), g_smoothing.load());
        }
    }

    // The difficulties (docs/QOL.md): the new game's "Select Difficulty" popup offers Normal, Hard and Immortal, all
    // three shown at once. The game has three levels, 0 Easy, 1 Normal, 2 Hard (the setter 0x1DB300 writes the live
    // state's +0xD4 and the tuning globals 0x682B94..0x682C10 for each); its popup lists Normal and Hard (Easy is left
    // out on purpose, the user: the game is meant for Normal or Hard): its builder 0x131218 gives the list builder
    // 0x3771B8 the row table 0x4AEEA0 (16-byte rows {0, text id, 0, 0}: 368 Normal, 369 Hard, ended by the id -1) with a
    // count of 2 and 2 rows shown (t2), and on Cross its input 0x1306B0 calls the setter with the row + 1. The builder's
    // call is given a table of our own (Normal, Hard and the port string Immortal), a count of 3 and 3 rows shown (the
    // game's box holds them above its footer), and the setter's call from the popup gets the level of the chosen row: Immortal is Hard
    // (2) with the port's own rules on top (`g_immortal`): the heroes take 1.6 times the damage (ApplyDamage 0x285298:
    // a0 the victim's record, a1 the amount; a hero's record is *0x6829A8 or *0x6829AC), health pickups heal a fifth
    // (their SetHealth 0x287070 from 0x1B77C8) and experience comes at 0.35 (the setter 0x174B80's increases, the kill
    // and combo bank 0x1743F0). Immortal travels with the save as a marker at the state's +0x80 (a save slot is the
    // live state `*0x4D8E70` byte for byte; +0x04..+0x84 is the slot label's buffer, which nothing reads and whose
    // label ends before +0x20), written before each save (0x1D2618, 0x1D2B20) and read when a load sets the level
    // again; the game itself plays such a save as Hard. MKSM_DIFFICULTIES=0 (and Classic mode) keeps the game's two
    // rows and its rules. MKSM_TRACE_DIFFICULTY=1 logs the choices and the scaled amounts (`[mksm-difficulty]`).
    namespace difficulty
    {
        constexpr uint32_t kRowTable = 0x004AEEA0u;
        constexpr uint32_t kTextNormal = 368u, kTextHard = 369u;
        constexpr uint32_t kPopupStart = 0x001306B0u, kPopupEnd = 0x00130F70u; // the popup's input
        GuestHook g_builderHook{0x00131218u, 0x001312E8u, 0x27BDFFB0u, "the difficulty popup's builder", nullptr, 0u};
        GuestHook g_listHook{0x003771B8u, 0x00377548u, 0x27BDFF30u, "the list builder", nullptr, 0u};
        GuestHook g_setterHook{0x001DB300u, 0x001DB3C0u, 0x3C02004Eu, "the difficulty setter", nullptr, 0u};
        constexpr uint32_t kRows = 3u, kImmortalRow = 2u;
        constexpr int kLevels[kRows] = {1, 2, 2}; // the game's level of each row
        uint32_t g_table = 0u;   // our row table in guest memory
        bool g_building = false; // inside the popup's builder
        uint32_t g_popup = 0u;   // the builder's popup
        GuestHook g_damageHook{0x00285298u, 0x00285510u, 0x27BDFFC0u, "ApplyDamage", nullptr, 0u};
        GuestHook g_setHealthHook{0x00287070u, 0x00287340u, 0x27BDFFB0u, "SetHealth", nullptr, 0u};
        GuestHook g_setXpHook{0x00174B80u, 0x00174BD0u, 0x27BDFFD0u, "the experience setter", nullptr, 0u};
        GuestHook g_killBankHook{0x001743F0u, 0x001744F0u, 0x27BDFFA0u, "the kill and combo experience", nullptr, 0u};
        GuestHook g_saveHook2{0x001D2B20u, 0x001D3000u, 0x27BDFF00u, "the second game save", nullptr, 0u};
        constexpr uint32_t kStatePointer = 0x004D8E70u;
        constexpr uint32_t kHero1 = 0x006829A8u, kHero2 = 0x006829ACu; // the heroes' records
        constexpr uint32_t kHealth = 0x398u, kGameType = 0x88u, kMarker = 0x80u, kXp = 0x4BA4u, kPlayerStride = 0x60u;
        constexpr uint32_t kImmortalMark = 0x4C4D4D49u; // "IMML"
        constexpr uint32_t kPickupStart = 0x001B77C8u, kPickupEnd = 0x001B78D0u;
        constexpr float kDamageScale = 1.6f, kHealScale = 0.2f, kXpScale = 0.35f;
        std::atomic<bool> g_immortal{false};
        bool g_trace = false;
        uint32_t g_xpBefore[2] = {0u, 0u};

        uint32_t liveState(const uint8_t *rdram)
        {
            const uint32_t state = readU32(rdram, kStatePointer) & 0x1FFFFFFFu;
            return state >= 0x00100000u && state < PS2_RAM_SIZE - 0x5430u ? state : 0u;
        }
        // Immortal's rules apply: chosen, and not in Versus (the state's game type 2)
        bool rulesOn(const uint8_t *rdram)
        {
            if (!g_immortal.load(std::memory_order_relaxed))
                return false;
            const uint32_t state = liveState(rdram);
            return state != 0u && readU32(rdram, state + kGameType) != 2u;
        }
        bool isHero(const uint8_t *rdram, uint32_t record)
        {
            record &= 0x1FFFFFFFu;
            return record != 0u && (record == (readU32(rdram, kHero1) & 0x1FFFFFFFu) ||
                                    record == (readU32(rdram, kHero2) & 0x1FFFFFFFu));
        }
        int scaled(int amount, float scale)
        {
            const int value = static_cast<int>(std::lround(static_cast<double>(amount) * scale));
            return amount > 0 ? std::max(value, 1) : value;
        }
        void setArg(R5900Context *ctx, int reg, int value)
        {
            ctx->r[reg] = _mm_set_epi64x(0, static_cast<int64_t>(value));
        }

        void builderBefore(uint8_t *, R5900Context *ctx)
        {
            g_building = true;
            g_popup = getRegU32(ctx, 4);
        }
        // the title stays where the game puts it (the list's y less the title's offset, +0x40, 35): the rows are moved
        // up between it and the footer, the offset made smaller by as much
        constexpr uint32_t kListY = 0xCDu, kTitleOffset = 0x23u, kRowsUp = 5u;
        void builderAfter(uint8_t *rdram, R5900Context *)
        {
            g_building = false;
            const uint32_t list = readU32(rdram, (g_popup & 0x1FFFFFFFu) + 0xCu) & 0x1FFFFFFFu;
            if (list != 0u && list < PS2_RAM_SIZE - 0x50u && readU32(rdram, list + 8u) == kRows &&
                readU32(rdram, list + 0x38u) == kListY - kRowsUp && readU32(rdram, list + 0x40u) == kTitleOffset)
                writeU32(rdram, list + 0x40u, kTitleOffset - kRowsUp);
        }
        uint32_t g_survivalTable = 0u; // Survival Mode's dialog: One Player, Ko-op (in place of No, Yes)
        constexpr uint32_t kNoYesTable = 0x004AEED0u;
        void listBefore(uint8_t *rdram, R5900Context *ctx)
        {
            if (g_survivalDialog && g_survivalTable != 0u && getRegU32(ctx, 6) == kNoYesTable)
            {
                writeU32(rdram, g_survivalTable + 4u, g_portTextBase + kPortSurvivalOnePlayer);
                writeU32(rdram, g_survivalTable + 20u, g_portTextBase + kPortSurvivalKoop);
                ctx->r[6] = _mm_set_epi64x(0, static_cast<int64_t>(g_survivalTable));
                return;
            }
            if (!g_building || getRegU32(ctx, 6) != kRowTable)
                return;
            const uint32_t count = getRegU32(ctx, 5) & 0x1FFFFFFFu;
            if (count == 0u || count >= PS2_RAM_SIZE - 4u || readU32(rdram, count) != 2u)
                return;
            writeU32(rdram, count, kRows);
            ctx->r[6] = _mm_set_epi64x(0, static_cast<int64_t>(g_table));
            // all three rows shown at once (the builder's argument in t2, the list's +0x2C; the game shows 2)
            if (getRegU32(ctx, 10) == 2u)
                ctx->r[10] = _mm_set_epi64x(0, static_cast<int64_t>(kRows));
            // the rows a little higher, halfway between the title and the footer (t0: the list's x and y)
            const uint32_t position = getRegU32(ctx, 8) & 0x1FFFFFFFu;
            if (position != 0u && position < PS2_RAM_SIZE - 8u && readU32(rdram, position + 4u) == kListY)
                writeU32(rdram, position + 4u, kListY - kRowsUp);
        }
        void setterBefore(uint8_t *rdram, R5900Context *ctx)
        {
            const uint32_t ra = getRegU32(ctx, 31);
            const int value = static_cast<int32_t>(getRegU32(ctx, 4));
            if (ra > kPopupStart && ra < kPopupEnd)
            {
                const int row = value - 1; // the game passes the row + 1
                if (row >= 0 && row < static_cast<int>(kRows))
                {
                    g_immortal = row == static_cast<int>(kImmortalRow);
                    ctx->r[4] = _mm_set_epi64x(0, kLevels[row]);
                    if (g_trace)
                        std::fprintf(stderr, "[mksm-difficulty] chosen row %d: level %d%s\n", row, kLevels[row],
                                     row == static_cast<int>(kImmortalRow) ? ", Immortal" : "");
                    return;
                }
            }
            // any other caller (a loaded game, the special starts): Immortal when the state carries the marker
            const uint32_t state = liveState(rdram);
            g_immortal = value == 2 && state != 0u && readU32(rdram, state + kMarker) == kImmortalMark;
            if (g_trace)
                std::fprintf(stderr, "[mksm-difficulty] level %d set from 0x%08X%s\n", value, ra,
                             g_immortal.load() ? ", Immortal" : "");
        }
        void noAfter(uint8_t *, R5900Context *) {}

        // before a save: the marker in the state, which the save copies whole
        void markState(uint8_t *rdram)
        {
            if (g_table == 0u) // the game's own difficulties (MKSM_DIFFICULTIES=0): its save left alone
                return;
            if (const uint32_t state = liveState(rdram))
                writeU32(rdram, state + kMarker, g_immortal.load() ? kImmortalMark : 0u);
        }
        void saveBefore(uint8_t *rdram, R5900Context *) { difficultyBeforeSave(rdram); }

        void damageBefore(uint8_t *rdram, R5900Context *ctx)
        {
            const int amount = static_cast<int32_t>(getRegU32(ctx, 5));
            if (amount == 0 || !rulesOn(rdram) || !isHero(rdram, getRegU32(ctx, 4)))
                return;
            // a negative amount heals (an animation's event)
            const int changed = amount > 0 ? scaled(amount, kDamageScale) : scaled(amount, kHealScale);
            setArg(ctx, 5, changed);
            if (g_trace)
                std::fprintf(stderr, "[mksm-difficulty] hero damage %d -> %d\n", amount, changed);
        }
        void setHealthBefore(uint8_t *rdram, R5900Context *ctx)
        {
            const uint32_t ra = getRegU32(ctx, 31);
            if (ra <= kPickupStart || ra >= kPickupEnd || !rulesOn(rdram))
                return;
            const uint32_t record = getRegU32(ctx, 4) & 0x1FFFFFFFu;
            if (!isHero(rdram, record) || record >= PS2_RAM_SIZE - 0x400u)
                return;
            const int before = static_cast<int32_t>(readU32(rdram, record + kHealth));
            const int value = static_cast<int32_t>(getRegU32(ctx, 5));
            if (value <= before)
                return;
            setArg(ctx, 5, before + scaled(value - before, kHealScale));
            if (g_trace)
                std::fprintf(stderr, "[mksm-difficulty] pickup heal %d -> %d\n", value - before,
                             scaled(value - before, kHealScale));
        }
        uint32_t xpAddress(uint32_t state, int player) { return state + kXp + static_cast<uint32_t>(player - 1) * kPlayerStride; }
        void setXpBefore(uint8_t *rdram, R5900Context *ctx)
        {
            const int player = static_cast<int32_t>(getRegU32(ctx, 4));
            const uint32_t state = liveState(rdram);
            if (player < 1 || player > 2 || state == 0u || !rulesOn(rdram))
                return;
            const int before = static_cast<int32_t>(readU32(rdram, xpAddress(state, player)));
            const int value = static_cast<int32_t>(getRegU32(ctx, 5));
            if (value <= before) // spending in the shop
                return;
            setArg(ctx, 5, before + scaled(value - before, kXpScale));
            if (g_trace)
                std::fprintf(stderr, "[mksm-difficulty] experience +%d -> +%d\n", value - before,
                             scaled(value - before, kXpScale));
        }
        void killBankBefore(uint8_t *rdram, R5900Context *)
        {
            if (const uint32_t state = liveState(rdram))
                for (int player = 1; player <= 2; ++player)
                    g_xpBefore[player - 1] = readU32(rdram, xpAddress(state, player));
        }
        void killBankAfter(uint8_t *rdram, R5900Context *)
        {
            const uint32_t state = liveState(rdram);
            if (state == 0u || !rulesOn(rdram))
                return;
            for (int player = 1; player <= 2; ++player)
            {
                const int before = static_cast<int32_t>(g_xpBefore[player - 1]);
                const int after = static_cast<int32_t>(readU32(rdram, xpAddress(state, player)));
                if (after <= before)
                    continue;
                writeU32(rdram, xpAddress(state, player), static_cast<uint32_t>(before + scaled(after - before, kXpScale)));
                if (g_trace)
                    std::fprintf(stderr, "[mksm-difficulty] kill experience +%d -> +%d\n", after - before,
                                 scaled(after - before, kXpScale));
            }
        }

        // the port strings' ids are known once the game text is loaded: the Immortal row's id then
        void textLoaded(uint8_t *rdram)
        {
            if (g_table != 0u && g_portTextBase != 0u)
                writeU32(rdram, g_table + kImmortalRow * 16u + 4u, g_portTextBase + kPortDifficultyImmortal);
        }

        void install(PS2Runtime &runtime)
        {
            if (const char *setting = std::getenv("MKSM_DIFFICULTIES"); setting && std::strcmp(setting, "0") == 0)
                return;
            const char *trace = std::getenv("MKSM_TRACE_DIFFICULTY");
            g_trace = trace && *trace == '1';
            uint8_t *rdram = runtime.memory().getRDRAM();
            if (readU32(rdram, kRowTable + 4u) != kTextNormal || readU32(rdram, kRowTable + 0x14u) != kTextHard ||
                readU32(rdram, kRowTable + 0x24u) != 0xFFFFFFFFu)
            {
                std::fprintf(stderr, "[mksm] the difficulty popup's rows are not as expected; two difficulties\n");
                return;
            }
            g_table = runtime.guestMalloc((kRows + 1u) * 16u, 16u);
            if (g_table == 0u)
            {
                std::fprintf(stderr, "[mksm] no guest memory for the difficulty rows\n");
                return;
            }
            const uint32_t texts[kRows + 1u] = {kTextNormal, kTextHard, kTextHard, 0xFFFFFFFFu};
            for (uint32_t i = 0; i <= kRows; ++i)
            {
                std::memset(rdram + g_table + i * 16u, 0, 16u);
                writeU32(rdram, g_table + i * 16u + 4u, texts[i]);
            }
            textLoaded(rdram);
            if (!installGuestHook(runtime, g_builderHook, builderBefore, builderAfter) ||
                !installGuestHook(runtime, g_listHook, listBefore, noAfter) ||
                !installGuestHook(runtime, g_setterHook, setterBefore, noAfter))
            {
                std::fprintf(stderr, "[mksm] the difficulty rows are left out\n");
                return;
            }
            if (!installGuestHook(runtime, g_damageHook, damageBefore, noAfter) ||
                !installGuestHook(runtime, g_setHealthHook, setHealthBefore, noAfter) ||
                !installGuestHook(runtime, g_setXpHook, setXpBefore, noAfter) ||
                !installGuestHook(runtime, g_killBankHook, killBankBefore, killBankAfter) ||
                !installGuestHook(runtime, g_saveHook2, saveBefore, noAfter))
                std::fprintf(stderr, "[mksm] Immortal's rules are not all installed\n");
            std::fprintf(stderr, "[mksm] difficulties: Normal, Hard and Immortal\n");
        }
    }

    // Survival Mode's unlock (docs/QOL.md; the user, 2026-12-18): unlocked for good once a saved game has both beaten
    // Shao Kahn and opened the Foundry's Survival portal (entering it is not needed). The game records neither as such:
    // the ending (0x1D3710, after `finalvictory` 0x1DDB68) sets the words 0x5D85B4 (Kung Lao finished), 0x5D85B8 (Liu
    // Kang) or 0x5D85BC (Scorpion or Sub-Zero), and the portal is the trigger `_d_exit02` (name CRC 0xBF0B9329) that
    // Foundry Map 1 (room 64) enables when the last of its hidden hits lands, through the `activatetrigger` handler
    // 0x364650 (a1+8: {enable, name CRC, index}); nothing of the portal is saved. Both go to the game's unlock block
    // 0x5D8580 (0x40 bytes saved once per file, at its offset 4, like the unlockables, so deleting a saved game keeps
    // them): bit 382 the portal opened, bit 383 Survival unlocked (the word +0x2C's top bits, past the game's own,
    // which end at 371; the original game ignores them). The unlock is checked when the portal opens and before each
    // save. MKSM_SURVIVAL=0 (and Classic mode) leaves the save as it is.
    namespace survival
    {
        constexpr uint32_t kUnlockWord = 0x005D85ACu; // bits 352..383 of the unlock block
        constexpr uint32_t kPortalBit = 1u << 30, kUnlockedBit = 1u << 31;
        constexpr uint32_t kStoryDone[3] = {0x005D85B4u, 0x005D85B8u, 0x005D85BCu};
        constexpr uint32_t kCurrentRoom = 0x005E32C4u, kFoundryMap1 = 64u, kPortalTrigger = 0xBF0B9329u;
        GuestHook g_triggerHook{0x00364650u, 0x003647A0u, 0x27BDFFA0u, "the activatetrigger command", nullptr, 0u};
        bool g_on = false;

        bool shaoKahnBeaten(const uint8_t *rdram)
        {
            for (uint32_t address : kStoryDone)
                if (readU32(rdram, address) != 0u)
                    return true;
            return false;
        }
        bool unlocked(const uint8_t *rdram) { return g_on && (readU32(rdram, kUnlockWord) & kUnlockedBit) != 0u; }
        // the unlock, once both are there
        void check(uint8_t *rdram)
        {
            const uint32_t word = readU32(rdram, kUnlockWord);
            if ((word & kUnlockedBit) || !(word & kPortalBit) || !shaoKahnBeaten(rdram))
                return;
            writeU32(rdram, kUnlockWord, word | kUnlockedBit);
            std::fprintf(stderr, "[mksm-survival] Survival Mode unlocked (Shao Kahn beaten, the portal opened)\n");
        }
        void triggerBefore(uint8_t *rdram, R5900Context *ctx)
        {
            const uint32_t args = readU32(rdram, (getRegU32(ctx, 5) & 0x1FFFFFFFu) + 8u) & 0x1FFFFFFFu;
            if (args == 0u || args >= PS2_RAM_SIZE - 12u || readU32(rdram, kCurrentRoom) != kFoundryMap1 ||
                readU32(rdram, args) == 0u || readU32(rdram, args + 4u) != kPortalTrigger)
                return;
            const uint32_t word = readU32(rdram, kUnlockWord);
            if (!(word & kPortalBit))
            {
                writeU32(rdram, kUnlockWord, word | kPortalBit);
                std::fprintf(stderr, "[mksm-survival] the Survival portal opened (Shao Kahn %s)\n",
                             shaoKahnBeaten(rdram) ? "beaten" : "not beaten yet");
            }
            check(rdram);
        }
        void noAfter(uint8_t *, R5900Context *) {}

        // MKSM_SURVIVAL_TEST=1, a test switch (not for players): 5 s after Foundry Map 1 starts, the game's own
        // activatetrigger command opens the portal (`_d_exit_fx`, the green effect, and `_d_exit02`, its exit), as the
        // last barrel of the chain does, so the unlock is seen without the axe the chain needs. The triggers are found
        // in the map trigger manager (0x738D70, 0x110 bytes each, the count at +0xD480) by their name's CRC.
        GuestHook g_testFrameHook{0x001D7738u, 0x001D7AC8u, 0x27BDFF90u, "the frame update (Survival test)", nullptr, 0u};
        PS2Runtime *g_runtime = nullptr;
        int g_testFrames = 0;
        bool g_testDone = false;
        constexpr uint32_t kTriggers = 0x00738D70u, kTriggerSize = 0x110u, kTriggerCount = 0xD480u;
        constexpr uint32_t kActivateTrigger = 0x00364650u, kExitEffect = 0x818F7EBCu;

        // a trigger by its name (or its name's CRC) in the record or in the object at its +0xC; -1 if none
        int findTrigger(const uint8_t *rdram, const char *name, uint32_t crc)
        {
            const uint32_t count = readU32(rdram, kTriggers + kTriggerCount);
            const size_t length = std::strlen(name);
            auto holds = [&](uint32_t base, uint32_t size, uint32_t &where) {
                for (uint32_t offset = 0; offset + 4u <= size; offset += 4u)
                    if (readU32(rdram, base + offset) == crc ||
                        (offset + length < size && std::memcmp(rdram + base + offset, name, length + 1u) == 0))
                    {
                        where = offset;
                        return true;
                    }
                return false;
            };
            for (uint32_t i = 0; i < count && i < 0x400u; ++i)
            {
                const uint32_t record = kTriggers + i * kTriggerSize;
                uint32_t where = 0;
                if (holds(record, kTriggerSize, where))
                {
                    std::fprintf(stderr, "[mksm-survival] trigger %s: index %u (at +0x%X)\n", name, i, where);
                    return static_cast<int>(i);
                }
                const uint32_t object = readU32(rdram, record + 0xCu) & 0x1FFFFFFFu;
                if (object >= 0x00100000u && object < PS2_RAM_SIZE - 0x200u && holds(object, 0x200u, where))
                {
                    std::fprintf(stderr, "[mksm-survival] trigger %s: index %u (at +0xC -> +0x%X)\n", name, i, where);
                    return static_cast<int>(i);
                }
            }
            std::fprintf(stderr, "[mksm-survival] trigger %s not found among %u; record 0:", name, count);
            for (uint32_t offset = 0; offset < kTriggerSize; offset += 4u)
                std::fprintf(stderr, " %08X", readU32(rdram, kTriggers + offset));
            const uint32_t object = readU32(rdram, kTriggers + 0xCu) & 0x1FFFFFFFu;
            if (object >= 0x00100000u && object < PS2_RAM_SIZE - 0x100u)
            {
                std::fprintf(stderr, "; its object:");
                for (uint32_t offset = 0; offset < 0x100u; offset += 4u)
                    std::fprintf(stderr, " %08X", readU32(rdram, object + offset));
            }
            std::fprintf(stderr, "\n");
            return -1;
        }

        void testFrameAfter(uint8_t *rdram, R5900Context *ctx)
        {
            if (g_testDone)
                return;
            if (readU32(rdram, kCurrentRoom) != kFoundryMap1)
            {
                g_testFrames = 0;
                return;
            }
            if (++g_testFrames < 300)
                return;
            g_testDone = true;
            // the command's arguments below the stack: a1 -> {.., .., args}, args = {1, CRC, index}; a0 +4 = 0 (enable
            // only, the trigger's events are not run at once)
            const uint32_t area = (getRegU32(ctx, 29) - 0x400u) & ~0xFu;
            struct Named { const char *name; uint32_t crc; };
            for (const Named &trigger : {Named{"_d_exit_fx", kExitEffect}, Named{"_d_exit02", kPortalTrigger}})
            {
                const uint32_t crc = trigger.crc;
                const int index = findTrigger(rdram, trigger.name, crc);
                if (index < 0)
                    continue;
                for (uint32_t i = 0; i < 0x50u; i += 4u)
                    writeU32(rdram, area + i, 0u);
                writeU32(rdram, area + 0x08u, area + 0x20u);
                writeU32(rdram, area + 0x20u, 1u);
                writeU32(rdram, area + 0x24u, crc);
                writeU32(rdram, area + 0x28u, static_cast<uint32_t>(index));
                callGameFunctionF(rdram, ctx, g_runtime, kActivateTrigger, {area + 0x40u, area});
            }
            std::fprintf(stderr, "[mksm-survival] test: the portal's triggers activated (MKSM_SURVIVAL_TEST=1)\n");
        }

        // The session (docs/QOL.md): the main menu's dialog arms it and presses the game's Single Player or Ko-op; the
        // game's character select and difficulty popup follow, and its start callback (0x131028 one player, 0x12FDF0
        // Ko-op: the first room 96, entry 1) is redirected to Survival 2 (room 161, entry 0, the arenas' own entry).
        // The arenas' scripts chain the nine levels (161, 162, 163, 164, 165, 166, 187, 191, 190) with their "Level N"
        // banners; each arena's heroes are upgraded by the game's own "upgrade all" (0x1BB130: every skill at its top
        // rank from the table 0x4CC738, health tier 4 and full health, fatality level 3 and a full meter); the last
        // arena's exit (loadmap 65 from room 190, back to Foundry Map 1) ends the session: the request is dropped and
        // the game goes back to the front end as the pause menu's Exit Game does (flow events 6, 7, 2(3)).
        GuestHook g_startOneHook{0x00131028u, 0x001310C8u, 0x27BDFFE0u, "the one-player game start", nullptr, 0u};
        GuestHook g_startKoopHook{0x0012FDF0u, 0x0012FED8u, 0x27BDFFC0u, "the Ko-op game start", nullptr, 0u};
        GuestHook g_heroSetupHook{0x001E2EC0u, 0x001E3488u, 0x27BDFF10u, "the heroes' setup in a room", nullptr, 0u};
        GuestHook g_loadmapHook{0x001E66E8u, 0x001E69D0u, 0x27BDFFC0u, "the loadmap command", nullptr, 0u};
        // the front end's screen stack draw, called by its frame 0x1299E0 after the portraits: the row put back there
        GuestHook g_screenStackDrawHook{0x00378170u, 0x00378240u, 0x27BDFFD0u, "the screen stack's draw", nullptr, 0u};
        constexpr uint32_t kNextRoom = 0x00642AB0u, kEntryPoint = 0x004D8EF8u;
        constexpr uint32_t kPendingRoom = 0x004D8EF4u, kRoomRequest = 0x004D8EECu;
        constexpr uint32_t kFirstArena = 161u, kLastArena = 190u;
        constexpr const auto &kArenas = mksm_presence::kSurvivalRooms; // the nine levels, the presence's list too
        bool g_session = false;
        bool isArena(uint32_t room)
        {
            return std::find(std::begin(kArenas), std::end(kArenas), room) != std::end(kArenas);
        }
        void startAfter(uint8_t *rdram, R5900Context *)
        {
            if (!g_survivalArmed)
                return;
            g_survivalArmed = false;
            g_survivalSelect = false;
            g_session = true;
            writeU32(rdram, kCurrentRoom, kFirstArena);
            writeU32(rdram, kNextRoom, kFirstArena);
            writeU32(rdram, kEntryPoint, 0u);
            std::fprintf(stderr, "[mksm-survival] session started: Survival 2 (room %u)\n", kFirstArena);
        }
        // MKSM_SPAWN_AT_ENTRY=1, a test switch: the first room a saved game loads places the hero at the room's entry
        // point, as a room change does, not at the saved position (the hero setup reads *0x4B100C, set while a saved game
        // loads): a slot whose room was edited (save tests) then starts in the room, not in a void
        bool g_spawnAtEntry = false;
        void heroSetupBefore(uint8_t *rdram, R5900Context *)
        {
            if (!g_spawnAtEntry || readU32(rdram, 0x004B100Cu) == 0u)
                return;
            g_spawnAtEntry = false;
            writeU32(rdram, 0x004B100Cu, 0u);
            std::fprintf(stderr, "[mksm-survival] test: the saved game's hero placed at room %u's entry point %u\n",
                         readU32(rdram, kCurrentRoom), readU32(rdram, kEntryPoint));
        }
        void heroSetupAfter(uint8_t *rdram, R5900Context *ctx)
        {
            if (!g_session)
                return;
            const uint32_t room = readU32(rdram, kCurrentRoom);
            if (!isArena(room))
            {
                g_session = false;
                std::fprintf(stderr, "[mksm-survival] session left (room %u)\n", room);
                return;
            }
            callGameFunctionF(rdram, ctx, g_runtime, 0x001BB130u, {}); // the game's "upgrade all"
            const auto level = std::find(std::begin(kArenas), std::end(kArenas), room) - std::begin(kArenas) + 1;
            std::fprintf(stderr, "[mksm-survival] level %d (room %u): the heroes upgraded\n", static_cast<int>(level), room);
        }
        void loadmapAfter(uint8_t *rdram, R5900Context *ctx)
        {
            if (!g_session || readU32(rdram, kCurrentRoom) != kLastArena || readU32(rdram, kRoomRequest) != 1u ||
                isArena(readU32(rdram, kPendingRoom)))
                return;
            writeU32(rdram, kRoomRequest, 0u); // not back to the Foundry
            g_session = false;
            callGameFunctionF(rdram, ctx, g_runtime, 0x0037AB40u, {0x005E12C8u, 6u, 0u});
            callGameFunctionF(rdram, ctx, g_runtime, 0x0037AB40u, {0x005E12C8u, 7u, 0u});
            callGameFunctionF(rdram, ctx, g_runtime, 0x0037AB40u, {0x005E12C8u, 2u, 3u});
            std::fprintf(stderr, "[mksm-survival] the ninth arena cleared: back to the main menu\n");
        }

        void install(PS2Runtime &runtime)
        {
            if (const char *setting = std::getenv("MKSM_SURVIVAL"); setting && std::strcmp(setting, "0") == 0)
                return;
            g_runtime = &runtime;
            if (const char *spawn = std::getenv("MKSM_SPAWN_AT_ENTRY"); spawn && std::strcmp(spawn, "1") == 0)
                g_spawnAtEntry = true;
            if (const char *test = std::getenv("MKSM_SURVIVAL_TEST"); test && std::strcmp(test, "1") == 0)
                if (!installGuestHook(runtime, g_testFrameHook, noAfter, testFrameAfter))
                    std::fprintf(stderr, "[mksm-survival] the test hook could not be installed\n");
            g_on = installGuestHook(runtime, g_triggerHook, triggerBefore, noAfter);
            // the session's hooks, and the dialog's words (the list hook, installed by the difficulties too)
            g_on = g_on && installGuestHook(runtime, g_startOneHook, noAfter, startAfter) &&
                   installGuestHook(runtime, g_startKoopHook, noAfter, startAfter) &&
                   installGuestHook(runtime, g_heroSetupHook, heroSetupBefore, heroSetupAfter) &&
                   installGuestHook(runtime, g_loadmapHook, noAfter, loadmapAfter) &&
                   installGuestHook(runtime, g_screenStackDrawHook, survivalRowBack, noAfter);
            if (g_on && !difficulty::g_listHook.installed)
                g_on = installGuestHook(runtime, difficulty::g_listHook, difficulty::listBefore, noAfter);
            if (g_on)
            {
                difficulty::g_survivalTable = runtime.guestMalloc(48u, 16u);
                if (difficulty::g_survivalTable != 0u)
                {
                    uint8_t *ram = runtime.memory().getRDRAM();
                    std::memset(ram + difficulty::g_survivalTable, 0, 48u);
                    writeU32(ram, difficulty::g_survivalTable + 32u, 0xFFFFFFFFu);
                }
            }
            g_survivalRowOn = g_on; // the main menu's row (with the Continue row's hooks)
            if (g_on)
            {
                const uint8_t *rdram = runtime.memory().getRDRAM();
                std::fprintf(stderr, "[mksm-survival] unlock watched (now: portal %s, Shao Kahn %s, %s)\n",
                             (readU32(rdram, kUnlockWord) & kPortalBit) ? "opened" : "not opened",
                             shaoKahnBeaten(rdram) ? "beaten" : "not beaten", unlocked(rdram) ? "unlocked" : "locked");
            }
        }
    }

    // Photo Mode (game.photo_mode, MKSM_PHOTO_MODE; the research in the private notes, photo-mode.md): a row of the
    // Select pause menu after PC Settings (not in Versus). The pause is the game sitting in the modal loop 0x1A9958,
    // which each frame reads the menu's input (0x190AC0), draws the panels and then the frozen scene again
    // (0x19ACB0 -> 0x2F4900, the scene's view rebuilt from the camera globals 0x6CBDD0 / 0x6CBDE0 and the FOV 0x4F501C),
    // and loops until its exit flag. The row has Continue's handler (0x1AA9C0, only the exit flag), hooked: on Photo
    // Mode's row it sets photo instead, and the loop runs on with:
    // - 0x190AC0 not run: the pad is read (0x2C6B40, as the menu's input does) and steers a free camera; Triangle,
    //   Circle or Select (Esc) go back to the pause menu, the camera and the FOV as they were;
    // - 0x19ACB0 with its panels marked not shown (+0xC) for the call: the scene alone, the menu kept as it was;
    // - 0x30FC40 (the 2D sprite pool: the HUD, the menu's boxes) not run.
    // Cross saves the next picture presented as a PNG in Pictures\WuShi Recomp (MKSM_PHOTO_DIR names another folder):
    // the runtime's ps2_picture_shots::requestPhoto, a few frames after the controls' text is hidden, so it is not in
    // the photo. Square hides the text. MKSM_TRACE_PHOTO=1 logs it ([mksm-photo]).
    namespace photomode
    {
        constexpr uint32_t kMenuInputEnd = 0x00190CF8u;
        constexpr uint32_t kPollPad = 0x002C6B40u;
        constexpr uint32_t kPauseManager = 0x005D20E0u;
        constexpr uint32_t kPanels = 0x674u, kPanelCount = 8u, kPanelShown = 0x0Cu;
        constexpr uint32_t kViewMatrix = 0x00661060u;
        constexpr uint32_t kEye = 0x006CBDD0u, kAngles = 0x006CBDE0u, kFov = 0x004F501Cu;
        constexpr float kTurn = 4096.0f;              // the angles' units a turn
        constexpr float kMoveSpeed = 6.0f;            // units a frame, the stick full
        constexpr float kTurnSpeed = 14.0f;           // 4096ths a frame (about 74 degrees a second)
        // The limited ranges, as Super Smash Bros.' photo mode keeps its camera (the user, 2026-12-19): the camera
        // stays near the game's own, which the room was built to be seen from, so the void outside it never shows. In
        // the frame of the game's camera (its heading on the ground, its side, the height): ahead and aside as far as
        // the range, back only a little (the room's cameras sit near its walls), down only a little (the floor) and
        // up half the range; the view within a cone around where the game's camera looked. Unlimited: no bound, the
        // view turns all around
        constexpr float kRanges[] = {400.0f, 800.0f, 1600.0f}; // ahead and aside
        constexpr float kBackLimit = 150.0f, kDownLimit = 150.0f; // behind the game's camera, below it
        constexpr int kRangeUnlimited = 3;
        constexpr float kYawLimit = kTurn * 45.0f / 360.0f;   // either side of the starting heading
        constexpr float kPitchLimit = kTurn * 30.0f / 360.0f; // up or down from the starting pitch
        constexpr float kPitchMax = kTurn * 0.24f;            // never straight up or down (86 degrees)
        constexpr float kFocalMin = 320.0f / 1.0f;    // 90 degrees wide (320 / tan 45)
        constexpr float kFocalMax = 320.0f / 0.1763f; // 20 degrees wide (320 / tan 10)
        constexpr int kShotDelay = 3;                 // frames without the text before the photo is asked for
        constexpr int kToastFrames = 120;

        GuestHook g_rowHook{kPauseContinueHandler, 0x001AA9D8u, 0x3C03005Du, "the pause menu's Continue handler", nullptr, 0u};
        GuestHook g_inputHook{0x00190AC0u, kMenuInputEnd, 0x27BDFFB0u, "the pause menu's input", nullptr, 0u};
        GuestHook g_panelsHook{0x0019ACB0u, 0x0019ADF0u, 0x27BDFF90u, "the pause menu's panels", nullptr, 0u};
        GuestHook g_spritesHook{0x0030FC40u, 0x0030FC98u, 0x27BDFFE0u, "the 2D sprites' queue", nullptr, 0u};

        bool g_on = false;
        bool g_trace = false;
        bool g_photo = false;    // the free camera over the paused scene
        bool g_hint = true;      // the controls' text shown
        float g_eye[3] = {}, g_angles[3] = {}, g_fov = 0.0f;
        float g_startEye[3] = {}, g_startAngles[3] = {}, g_startFov = 0.0f;
        float g_startAhead[2] = {0.0f, 1.0f}, g_startSide[2] = {1.0f, 0.0f}; // the game camera's heading and side (x, z)
        uint32_t g_hidden = 0;   // the panels marked not shown for the call (bits)
        int g_shotDelay = -1;    // frames until the photo is asked for, -1 none
        uint64_t g_shotAsked = 0; // the photo status's count when it was asked for, 0 none waiting
        int g_toast = 0;         // frames the result stays
        bool g_toastOk = false;
        uint16_t g_lastHeld = 0; // the buttons held the frame before (the pad's own edges last more than a frame)
        int g_cursorBack = 0;    // frames the pause list's cursor is put back on the row after leaving
        std::filesystem::path g_folder;

        // The options, a small panel in the top left corner while the camera stays free (the user: the D-pad works the
        // panel, the sticks the camera), kept while the game runs: the colour filter and its intensity, the vignette (the
        // runtime's ps2_picture_filter: the native renderer filters the world alone, before the game's text, which is
        // the font's pages; paraLLEl-GS the whole picture), the tilt, the quality (High: the native renderer at twice
        // its resolution, paraLLEl-GS at its 2x; the photos have the pixels), the camera's range, Reset Camera and
        // Reset Defaults (Cross on them; on the other rows Cross takes the photo). The panel is the game's: its font,
        // its colours, the button glyphs as its prompts show them (the user: it belongs in the game).
        enum OptionRow { RowFilter, RowIntensity, RowVignette, RowTilt, RowQuality, RowRange, RowSpeed, RowResetCamera, RowReset, RowCount };
        struct Options
        {
            int filter = ps2_picture_filter::None;
            int intensity = 10; // tenths
            int vignette = 0;   // tenths
            int quality = 0;    // 0 Standard, 1 High
            int range = 1;      // kRanges, kRangeUnlimited
            int speed = 3;      // kSpeeds: the camera's moving, turning and zooming, 100%
        };
        Options g_options;
        int g_row = 0;
        constexpr float kTiltMax = 45.0f; // degrees either way
        constexpr int kSpeeds[] = {25, 50, 75, 100, 150, 200, 300}; // per cent (the user: a speed for the player to set)
        float speedFactor() { return static_cast<float>(kSpeeds[std::clamp(g_options.speed, 0, static_cast<int>(std::size(kSpeeds)) - 1)]) / 100.0f; }

        bool rowWanted(const uint8_t *rdram)
        {
            if (!g_on)
                return false;
            const uint32_t state = readU32(rdram, 0x004D8E70u) & 0x1FFFFFFFu; // the game state (0x1DA828)
            return !(state >= 0x00100000u && state < PS2_RAM_SIZE - 0x100u && readU32(rdram, state + 0x88u) == 2u);
        }

        std::filesystem::path photoFolder()
        {
            if (const char *dir = std::getenv("MKSM_PHOTO_DIR"); dir && *dir)
                return std::filesystem::path(dir);
            PWSTR pictures = nullptr;
            std::filesystem::path folder;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pictures)) && pictures)
                folder = std::filesystem::path(pictures) / L"WuShi Recomp";
            CoTaskMemFree(pictures);
            if (folder.empty())
                folder = mksm_settings::path().parent_path() / L"Photos";
            return folder;
        }

        std::string nextPhotoPath()
        {
            std::error_code error;
            std::filesystem::create_directories(g_folder, error);
            const std::time_t now = std::time(nullptr);
            std::tm local{};
            localtime_s(&local, &now);
            char stamp[64];
            std::strftime(stamp, sizeof stamp, "WuShi Recomp %Y-%m-%d %H-%M-%S", &local);
            std::filesystem::path path = g_folder / (std::string(stamp) + ".png");
            for (int n = 2; std::filesystem::exists(path, error) && n < 100; ++n)
                path = g_folder / (std::string(stamp) + " (" + std::to_string(n) + ").png");
            return path.string();
        }

        void readCamera(const uint8_t *rdram, float eye[3], float angles[3], float &fov)
        {
            for (uint32_t i = 0; i < 3u; ++i)
            {
                eye[i] = hookmod::readFloat(rdram, kEye + 4u * i);
                angles[i] = hookmod::readFloat(rdram, kAngles + 4u * i);
            }
            fov = hookmod::readFloat(rdram, kFov);
        }

        void writeCamera(uint8_t *rdram, const float eye[3], const float angles[3], float fov)
        {
            for (uint32_t i = 0; i < 3u; ++i)
            {
                hookmod::writeFloat(rdram, kEye + 4u * i, eye[i]);
                hookmod::writeFloat(rdram, kAngles + 4u * i, angles[i]);
            }
            hookmod::writeFloat(rdram, kFov, fov);
        }

        // the filter and the quality while the camera is free, the game's own otherwise
        void applyLook()
        {
            ps2_picture_filter::Settings filter;
            if (g_photo)
            {
                filter.mode = g_options.filter;
                filter.intensity = static_cast<float>(g_options.intensity) / 10.0f;
                filter.vignette = static_cast<float>(g_options.vignette) / 10.0f;
            }
            ps2_picture_filter::set(filter);
        }

        void applyQuality()
        {
            const bool high = g_photo && g_options.quality == 1;
            if (high == (ps2_picture_shots::pictureScale() == 2u))
                return;
            ps2_picture_shots::setPictureScale(high ? 2u : 1u); // the native renderer
            if (high && g_displayRuntime)                       // paraLLEl-GS: its 2x, with the samples it needs
                g_displayRuntime->gs().setPictureSettings(
                    static_cast<uint32_t>(std::max(4, std::atoi(mksm_settings::value("display.supersampling").c_str()))), true);
            else
                mksm_live::applyPicture();
            if (g_trace)
                std::fprintf(stderr, "[mksm-photo] quality %s\n", high ? "high" : "standard");
        }

        float tiltDegrees() { return g_angles[2] * 360.0f / kTurn; }

        // a value stepped within first .. last, past an end to the other (the user: no start and no end)
        int wrapStep(int value, int step, int first, int last)
        {
            const int count = last - first + 1;
            return first + ((value - first + step) % count + count) % count;
        }

        void changeOption(int row, int step)
        {
            switch (row)
            {
            case RowFilter: g_options.filter = wrapStep(g_options.filter, step, 0, ps2_picture_filter::ModeCount - 1); break;
            case RowIntensity: g_options.intensity = wrapStep(g_options.intensity, step, 1, 10); break;
            case RowVignette: g_options.vignette = wrapStep(g_options.vignette, step, 0, 10); break;
            case RowTilt:
            {
                const int steps = static_cast<int>(kTiltMax / 5.0f); // 5 degrees a step
                const int tilt = wrapStep(static_cast<int>(std::lround(tiltDegrees() / 5.0f)), step, -steps, steps);
                g_angles[2] = static_cast<float>(tilt) * 5.0f * kTurn / 360.0f;
                break;
            }
            case RowQuality: g_options.quality = wrapStep(g_options.quality, step, 0, 1); break;
            case RowRange: g_options.range = wrapStep(g_options.range, step, 0, kRangeUnlimited); break;
            case RowSpeed: g_options.speed = wrapStep(g_options.speed, step, 0, static_cast<int>(std::size(kSpeeds)) - 1); break;
            default: break;
            }
            applyLook();
            applyQuality();
        }

        void resetOptions()
        {
            g_options = Options{};
            g_angles[2] = 0.0f;
            applyLook();
            applyQuality();
        }

        // an angle in (-half a turn, half a turn]: the game's sine and cosine are good only near that range (a heading
        // turned on past it flipped the view and the stick's directions, the user's report of 2026-12-19)
        float wrapAngle(float angle)
        {
            angle = std::fmod(angle, kTurn);
            if (angle > kTurn * 0.5f)
                angle -= kTurn;
            else if (angle <= -kTurn * 0.5f)
                angle += kTurn;
            return angle;
        }

        void viewAxes(const uint8_t *rdram, float forward[3], float right[3]);

        void enter(uint8_t *rdram)
        {
            readCamera(rdram, g_startEye, g_startAngles, g_startFov);
            std::memcpy(g_eye, g_startEye, sizeof g_eye);
            std::memcpy(g_angles, g_startAngles, sizeof g_angles);
            g_angles[1] = wrapAngle(g_angles[1]);
            g_fov = g_startFov > 1.0f ? g_startFov : 700.0f;
            {
                float forward[3], right[3]; // the frame drawn last was drawn from the game's camera
                viewAxes(rdram, forward, right);
                const float fl = std::sqrt(forward[0] * forward[0] + forward[2] * forward[2]);
                const float rl = std::sqrt(right[0] * right[0] + right[2] * right[2]);
                if (fl > 1e-4f && rl > 1e-4f)
                {
                    g_startAhead[0] = forward[0] / fl, g_startAhead[1] = forward[2] / fl;
                    g_startSide[0] = right[0] / rl, g_startSide[1] = right[2] / rl;
                }
            }
            g_photo = true;
            g_hint = true;
            g_shotDelay = -1;
            g_shotAsked = 0;
            g_toast = 0;
            g_lastHeld = 0xFFFFu; // the press that chose the row counts only once let go
            applyLook();
            applyQuality();
            if (g_trace)
                std::fprintf(stderr, "[mksm-photo] on: eye %.1f %.1f %.1f, angles %.1f %.1f %.1f, focal %.1f\n", g_eye[0],
                             g_eye[1], g_eye[2], g_angles[0], g_angles[1], g_angles[2], g_fov);
        }

        void leave(uint8_t *rdram)
        {
            writeCamera(rdram, g_startEye, g_startAngles, g_startFov);
            g_photo = false;
            g_shotDelay = -1;
            g_cursorBack = 2;
            applyLook();
            applyQuality();
            if (g_trace)
                std::fprintf(stderr, "[mksm-photo] off\n");
        }

        // a stick's axis from its byte (128 the middle), with the game's dead zone (30), -1 .. 1
        float axis(uint8_t value)
        {
            const float v = static_cast<float>(value) - 128.0f;
            if (std::fabs(v) < 30.0f)
                return 0.0f;
            return std::clamp((v - std::copysign(30.0f, v)) / 97.0f, -1.0f, 1.0f);
        }

        // the sticks of a port (0x2C7840's bytes: the left stick at +0x0E, +0x0F, the right at +0x10, +0x11 of the
        // port's block), zero when the port has no pad
        std::array<float, 4> sticks(const uint8_t *rdram, uint32_t port)
        {
            if (((rdram[hookmod::kPxPad + 0x1Cu] >> port) & 1u) == 0u)
                return {};
            const uint8_t *block = rdram + hookmod::kPxPad + port * 0x98u + 0x24u;
            return {axis(block[0x0E]), axis(block[0x0F]), axis(block[0x10]), axis(block[0x11])};
        }

        // the camera's axes from the view matrix the last frame was drawn with: forward and right in the world
        void viewAxes(const uint8_t *rdram, float forward[3], float right[3])
        {
            float m[16];
            for (uint32_t i = 0; i < 16u; ++i)
                m[i] = hookmod::readFloat(rdram, kViewMatrix + 4u * i);
            // the translation in the last row: points are rows (p * M), the camera's axes are the columns
            const bool rows = std::fabs(m[12]) + std::fabs(m[13]) + std::fabs(m[14]) >=
                              std::fabs(m[3]) + std::fabs(m[7]) + std::fabs(m[11]);
            for (int i = 0; i < 3; ++i)
            {
                forward[i] = rows ? m[i * 4 + 2] : m[8 + i];
                right[i] = rows ? m[i * 4 + 0] : m[i];
            }
        }

        void steer(uint8_t *rdram)
        {
            const float speed = speedFactor(); // the panel's Camera Speed
            const float move = kMoveSpeed * speed, turn = kTurnSpeed * speed, zoom = std::pow(1.02f, speed);
            std::array<float, 4> stick = sticks(rdram, 0u);
            if (stick == std::array<float, 4>{})
                stick = sticks(rdram, 1u);
            const uint16_t held = hookmod::padHeld(rdram, 0u) | hookmod::padHeld(rdram, 1u);
            float forward[3], right[3];
            viewAxes(rdram, forward, right);
            // as a first-person camera: the left stick along the view (up and down with it) and to its side, L1 and R1
            // straight down and up
            const float fl = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
            float rx = right[0], rz = right[2];
            const float rl = std::sqrt(rx * rx + rz * rz);
            if (fl > 1e-4f && rl > 1e-4f)
            {
                rx /= rl, rz /= rl;
                const float ahead = -stick[1] * move / fl, aside = stick[0] * move;
                for (int i = 0; i < 3; ++i)
                    g_eye[i] += forward[i] * ahead;
                g_eye[0] += rx * aside;
                g_eye[2] += rz * aside;
            }
            if (held & hookmod::kR1)
                g_eye[1] -= move;
            if (held & hookmod::kL1)
                g_eye[1] += move;
            const bool unlimited = g_options.range >= kRangeUnlimited;
            if (!unlimited) // within the box around the game's camera (the height: y grows downward)
            {
                const float range = kRanges[std::clamp(g_options.range, 0, 2)];
                const float dx = g_eye[0] - g_startEye[0], dz = g_eye[2] - g_startEye[2];
                const float ahead = std::clamp(dx * g_startAhead[0] + dz * g_startAhead[1], -kBackLimit, range);
                const float side = std::clamp(dx * g_startSide[0] + dz * g_startSide[1], -range, range);
                g_eye[0] = g_startEye[0] + g_startAhead[0] * ahead + g_startSide[0] * side;
                g_eye[2] = g_startEye[2] + g_startAhead[1] * ahead + g_startSide[1] * side;
                g_eye[1] = std::clamp(g_eye[1], g_startEye[1] - range * 0.5f, g_startEye[1] + kDownLimit);
            }
            // the right stick turns, up looks up (the tilt is the panel's); the heading kept in half a turn either way
            float yaw = wrapAngle(g_angles[1] + stick[2] * turn - g_startAngles[1]);
            float pitch = g_angles[0] - stick[3] * turn;
            if (!unlimited)
            {
                yaw = std::clamp(yaw, -kYawLimit, kYawLimit);
                pitch = std::clamp(pitch, g_startAngles[0] - kPitchLimit, g_startAngles[0] + kPitchLimit);
            }
            g_angles[1] = wrapAngle(g_startAngles[1] + yaw);
            g_angles[0] = std::clamp(pitch, -kPitchMax, kPitchMax);
            if (g_trace)
            {
                static int frames = 0;
                if (stick != std::array<float, 4>{} && ++frames % 10 == 0)
                    std::fprintf(stderr, "[mksm-photo] eye %.1f %.1f %.1f angles %.1f %.1f, forward %.3f %.3f %.3f, stick %.2f %.2f %.2f %.2f\n",
                                 g_eye[0], g_eye[1], g_eye[2], g_angles[0], g_angles[1], forward[0], forward[1], forward[2],
                                 stick[0], stick[1], stick[2], stick[3]);
            }
            // L2 and R2 zoom out and in
            if (held & hookmod::kR2)
                g_fov = std::min(g_fov * zoom, kFocalMax);
            if (held & hookmod::kL2)
                g_fov = std::max(g_fov / zoom, kFocalMin);
        }

        // the camera as it was when Photo Mode started, the tilt kept (an option)
        void resetCamera()
        {
            const float tilt = g_angles[2];
            std::memcpy(g_eye, g_startEye, sizeof g_eye);
            std::memcpy(g_angles, g_startAngles, sizeof g_angles);
            g_angles[2] = tilt;
            g_fov = g_startFov;
        }

        // the menu's input, not run while the camera is free
        void menuInput(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc != g_inputHook.address || !g_photo)
            {
                g_inputHook.original(rdram, ctx, runtime);
                return;
            }
            callGameFunctionF(rdram, ctx, runtime, kPollPad, {hookmod::kPxPad});
            const uint16_t held = hookmod::padHeld(rdram, 0u) | hookmod::padHeld(rdram, 1u);
            const uint16_t pressed = held & ~g_lastHeld;
            g_lastHeld = held;
            const bool busy = g_shotDelay >= 0 || g_shotAsked != 0u; // a photo on its way
            if (pressed & (hookmod::kTriangle | hookmod::kCircle | hookmod::kSelect))
                leave(rdram);
            else
            {
                steer(rdram);
                if (!busy)
                {
                    // the panel: the D-pad moves and changes (and shows it, if hidden)
                    const uint16_t dpad = hookmod::kUp | hookmod::kDown | hookmod::kLeft | hookmod::kRight;
                    if (pressed & dpad)
                        g_hint = true;
                    if (pressed & hookmod::kUp)
                        g_row = (g_row + RowCount - 1) % RowCount;
                    if (pressed & hookmod::kDown)
                        g_row = (g_row + 1) % RowCount;
                    if ((pressed & (hookmod::kLeft | hookmod::kRight)) && g_row < RowResetCamera)
                        changeOption(g_row, (pressed & hookmod::kRight) ? 1 : -1);
                    if (pressed & hookmod::kSquare)
                        g_hint = !g_hint;
                    if (pressed & hookmod::kCross)
                    {
                        if (g_row == RowResetCamera)
                            resetCamera();
                        else if (g_row == RowReset)
                            resetOptions();
                        else
                            g_shotDelay = kShotDelay;
                    }
                }
                writeCamera(rdram, g_eye, g_angles, g_fov);
            }
            ctx->pc = getRegU32(ctx, 31);
        }

        std::string optionValue(uint8_t *rdram, int row)
        {
            const auto port = [&](uint32_t id) { return gameText(rdram, g_portTextBase + id); };
            const auto tenths = [](int value) { return std::to_string(value * 10) + "%"; };
            switch (row)
            {
            case RowFilter: return port(kPortPhotoFilterNone + static_cast<uint32_t>(g_options.filter));
            case RowIntensity: return tenths(g_options.intensity);
            case RowVignette: return g_options.vignette == 0 ? gameText(rdram, kTextOff) : tenths(g_options.vignette);
            case RowTilt:
            {
                const int tilt = static_cast<int>(std::lround(tiltDegrees()));
                return (tilt > 0 ? "+" : "") + std::to_string(tilt);
            }
            case RowQuality: return port(g_options.quality == 1 ? kPortPhotoQualityHigh : kPortPhotoQualityStandard);
            case RowRange: return port(kPortPhotoRangeShort + static_cast<uint32_t>(std::clamp(g_options.range, 0, kRangeUnlimited)));
            case RowSpeed: return std::to_string(static_cast<int>(std::lround(speedFactor() * 100.0f))) + "%";
            default: return {};
            }
        }

        // The game's colours for its centred text (0x2F53A0): a negative argument is the colour negated, alpha, red,
        // green, blue, 0x80 full (alpha 0x7F: 0x80 would be the sign)
        constexpr uint32_t kWhite = 0x7F484848u, kHighlight = 0x7F807010u, kTitle = 0x7F806828u,
                           kShadow = 0x60000000u, kMarker = 0x01000000u;
        constexpr uint32_t kFont = 1u;
        constexpr uint32_t kNormalFontMap = 0x0052D810u; // its character map (kPromptPages' "normal font")
        enum class Align { Left, Centre, Right };

        void drawString(uint8_t *rdram, R5900Context *ctx, float x, float y, const std::string &text, Align align,
                        uint32_t colour, bool shadow = true)
        {
            const uint32_t string = labelString(rdram, text);
            if (string == 0u)
                return;
            float centre = x;
            if (align != Align::Centre)
            {
                const float width = static_cast<float>(static_cast<int32_t>(
                    callGameFunctionF(rdram, ctx, g_displayRuntime, kFontMeasure, {string, kFont})));
                centre = align == Align::Left ? x + width * 0.5f : x - width * 0.5f;
            }
            const auto draw = [&](float dx, float dy, uint32_t c)
            {
                callGameFunctionF(rdram, ctx, g_displayRuntime, kDrawCenteredText,
                                  {static_cast<uint32_t>(std::lround(centre + dx)), static_cast<uint32_t>(std::lround(y + dy)),
                                   static_cast<uint32_t>(-static_cast<int32_t>(c)), kFont, string});
            };
            if (shadow)
                draw(2.0f, 2.0f, kShadow);
            draw(0.0f, 0.0f, colour);
        }

        // the panel in the top left corner: its title, the rows (the label at the left, the value at the right, the
        // highlighted row in the game's yellow), Reset Camera and Reset Defaults a little apart
        void drawPanel(uint8_t *rdram, R5900Context *ctx)
        {
            constexpr float kLeft = 28.0f, kRight = 262.0f, kTop = 34.0f, kLine = 17.0f;
            const auto port = [&](uint32_t id) { return gameText(rdram, g_portTextBase + id); };
            static const uint32_t kLabels[RowCount] = {kPortPhotoFilter,  kPortPhotoIntensity, kPortPhotoVignette,
                                                       kPortPhotoTilt,    kPortPhotoQuality,   kPortPhotoRange,
                                                       kPortPhotoSpeed,   kPortPhotoResetCamera, kPortPhotoReset};
            drawString(rdram, ctx, kLeft, kTop, port(kPortPhotoOptions), Align::Left, kTitle);
            for (int row = 0; row < RowCount; ++row)
            {
                const float y = kTop + 22.0f + kLine * static_cast<float>(row) + (row >= RowResetCamera ? 6.0f : 0.0f);
                const uint32_t colour = row == g_row ? kHighlight : kWhite;
                drawString(rdram, ctx, kLeft, y, port(kLabels[row]), Align::Left, colour);
                const std::string value = row >= RowResetCamera ? (row == g_row ? withPrompts("=") : std::string())
                                                                : optionValue(rdram, row);
                if (!value.empty())
                    drawString(rdram, ctx, kRight, y, value, Align::Right, colour);
            }
        }

        // what Photo Mode draws over the scene, in the game's font: the panel, the controls at the bottom, the note at
        // the top; none of it while a photo is on its way, only the faint dot that tells the renderer where the world
        // ends (the filter is put on what is drawn before the font's first draw)
        void drawText(uint8_t *rdram, R5900Context *ctx)
        {
            if (g_portTextBase == 0u || g_displayRuntime == nullptr)
                return;
            drawString(rdram, ctx, 4.0f, 4.0f, ".", Align::Left, kMarker, false);
            const bool taking = g_shotDelay >= 0 ||
                                (g_shotAsked != 0u && ps2_picture_shots::photoStatus().taken < g_shotAsked);
            if (taking)
                return;
            const auto port = [&](uint32_t id) { return gameText(rdram, g_portTextBase + id); };
            if (g_hint)
            {
                drawPanel(rdram, ctx);
                drawString(rdram, ctx, 320.0f, 404.0f, withPrompts(port(kPortPhotoControlsMove), rdram, kNormalFontMap), Align::Centre, kWhite);
                drawString(rdram, ctx, 320.0f, 424.0f, withPrompts(port(kPortPhotoControlsTake), rdram, kNormalFontMap), Align::Centre, kWhite);
            }
            const float noteX = g_hint ? 452.0f : 320.0f;
            if (g_shotAsked != 0u)
                drawString(rdram, ctx, noteX, 40.0f, port(kPortPhotoSaving), Align::Centre, kTitle);
            else if (g_toast > 0)
                drawString(rdram, ctx, noteX, 40.0f, port(g_toastOk ? kPortPhotoSaved : kPortPhotoFailed), Align::Centre,
                           kTitle);
        }

        void panelsBefore(uint8_t *rdram, R5900Context *ctx)
        {
            g_hidden = 0;
            if (g_cursorBack > 0 && !g_photo)
            {
                --g_cursorBack; // the menu back on Photo Mode's row
                if (g_pausePhotoRow != ~0u && (readU32(rdram, kPauseListRows) & 0x1FFFFFFFu) == kPauseRowBuffer)
                    writeU32(rdram, kPauseListCursor, g_pausePhotoRow);
            }
            if (!g_photo || (getRegU32(ctx, 4) & 0x1FFFFFFFu) != kPauseManager)
                return;
            for (uint32_t i = 0; i < kPanelCount; ++i)
            {
                const uint32_t panel = readU32(rdram, kPauseManager + kPanels + 4u * i) & 0x1FFFFFFFu;
                if (panel >= 0x00100000u && panel < PS2_RAM_SIZE - 0x60u && readU32(rdram, panel + kPanelShown) == 1u)
                {
                    writeU32(rdram, panel + kPanelShown, 0u);
                    g_hidden |= 1u << i;
                }
            }
            writeCamera(rdram, g_eye, g_angles, g_fov);
            // the photo: the next picture presented (the text is not drawn for a few frames before), the note once it
            // is written
            if (g_shotDelay > 0)
                --g_shotDelay;
            else if (g_shotDelay == 0)
            {
                g_shotDelay = -1;
                g_shotAsked = ps2_picture_shots::photoStatus().requested + 1u;
                const std::string path = nextPhotoPath();
                ps2_picture_shots::requestPhoto(path);
                if (g_trace)
                    std::fprintf(stderr, "[mksm-photo] asked for %s\n", path.c_str());
            }
            if (g_shotAsked != 0u)
            {
                const ps2_picture_shots::PhotoStatus status = ps2_picture_shots::photoStatus();
                if (status.finished >= g_shotAsked)
                {
                    g_shotAsked = 0u;
                    g_toast = kToastFrames;
                    g_toastOk = status.ok;
                    std::fprintf(stderr, "[mksm-photo] %s %s\n", status.ok ? "saved" : "could not save", status.path.c_str());
                }
            }
            else if (g_toast > 0)
                --g_toast;
            drawText(rdram, ctx);
        }

        void panelsAfter(uint8_t *rdram, R5900Context *)
        {
            for (uint32_t i = 0; i < kPanelCount; ++i)
                if (g_hidden & (1u << i))
                {
                    const uint32_t panel = readU32(rdram, kPauseManager + kPanels + 4u * i) & 0x1FFFFFFFu;
                    if (panel >= 0x00100000u && panel < PS2_RAM_SIZE - 0x60u)
                        writeU32(rdram, panel + kPanelShown, 1u);
                }
            g_hidden = 0;
        }

        // the 2D sprites (the HUD, the menu's boxes), not queued while the camera is free
        void sprites(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == g_spritesHook.address && g_photo)
            {
                ctx->pc = getRegU32(ctx, 31);
                return;
            }
            g_spritesHook.original(rdram, ctx, runtime);
        }

        // Continue's handler: on Photo Mode's row the free camera instead of closing the menu
        void continueRow(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (ctx->pc == g_rowHook.address && g_pausePhotoRow != ~0u &&
                (readU32(rdram, kPauseListRows) & 0x1FFFFFFFu) == kPauseRowBuffer &&
                readU32(rdram, kPauseListCursor) == g_pausePhotoRow &&
                readU32(rdram, kPauseRowBuffer + g_pausePhotoRow * 8u + 4u) == kPauseContinueHandler)
            {
                enter(rdram);
                ctx->pc = getRegU32(ctx, 31);
                return;
            }
            g_rowHook.original(rdram, ctx, runtime);
        }

        void install(PS2Runtime &runtime)
        {
            if (const char *setting = std::getenv("MKSM_PHOTO_MODE"); setting && std::strcmp(setting, "0") == 0)
                return;
            if (!g_pauseRows)
            {
                std::fprintf(stderr, "[mksm-photo] no PC rows in the pause menu (MKSM_PC_OPTIONS=0): no Photo Mode\n");
                return;
            }
            g_trace = std::getenv("MKSM_TRACE_PHOTO") && std::strcmp(std::getenv("MKSM_TRACE_PHOTO"), "1") == 0;
            if (!installGuestHook(runtime, g_rowHook, continueRow) || !installGuestHook(runtime, g_inputHook, menuInput) ||
                !installGuestHook(runtime, g_panelsHook, panelsBefore, panelsAfter) ||
                !installGuestHook(runtime, g_spritesHook, sprites))
            {
                std::fprintf(stderr, "[mksm-photo] the hooks could not be installed: no Photo Mode\n");
                return;
            }
            g_folder = photoFolder();
            // the font's pages end the world: the renderer filters what is drawn before them
            ps2_picture_filter::setUiTextures({kPromptPages[0].tex, kPromptPages[1].tex});
            g_on = true;
            std::fprintf(stderr, "[mksm-photo] Photo Mode in the pause menu, photos to %s\n", g_folder.string().c_str());
        }
    }

    // Subtitles (game.subtitles, MKSM_SUBTITLES=en|fr|it|de|es, off by default and in Classic mode;
    // docs/research/2026-12-18-voices-and-subtitles.md). The disc has no text for its spoken lines: a subtitle pack,
    // Packs/subtitles/<language>.txt, gives it, one line per voice file: "<id> <seconds> = <text>", the id the game's
    // hash of the line's sound name (the same in every language), the seconds its length; "#" lines are comments
    // (the file's name, for whoever edits it). Every streamed sound starts in 0x31A108 (a1: its definition, the hash
    // at +0, +0x15 zero for a stream); a line of the pack starts its subtitle, drawn after the frame update
    // (0x1D7738) at the bottom of the picture in the game's font, in two lines at most, for its length and half a
    // second more, or until the next line. MKSM_TRACE_SUBTITLES=1 logs each streamed sound and its line
    // ([mksm-subtitles]).
    namespace subtitles
    {
        GuestHook g_streamHook{0x0031A108u, 0x0031AA00u, 0x27BDFF30u, "the sound worker (subtitles)", nullptr, 0u};
        GuestHook g_frameHook{0x001D7738u, 0x001D7AC8u, 0x27BDFF90u, "the frame update (subtitles)", nullptr, 0u};
        // the message manager's band (Raiden's tutorial and hints) writes what its voice says: no subtitle over it
        GuestHook g_bandHook{0x00196AA0u, 0x001973D8u, 0x27BDFF30u, "the message band (subtitles)", nullptr, 0u};
        int g_bandFrames = 0; // frames since the band was last built
        // a cue: its text from `start` seconds after the stream starts, for `seconds` (a cutscene's track holds several)
        struct Cue
        {
            float start = 0.0f, seconds = 0.0f;
            std::string text;
        };
        std::unordered_map<uint32_t, std::vector<Cue>> g_lines;
        size_t g_cueCount = 0;
        bool g_trace = false;
        const std::vector<Cue> *g_playing = nullptr; // the cues of the stream started last
        uint32_t g_playingId = 0u;
        // the pack is read again when it is saved (a second at most), so its times can be tuned while the game runs
        std::filesystem::path g_file;
        std::filesystem::file_time_type g_fileTime{};
        int g_checkFrames = 0;
        int g_elapsed = 0;                           // frames since it started
        const Cue *g_shownCue = nullptr;
        std::vector<std::string> g_wrapped; // the shown cue in lines, made once per cue

        std::filesystem::path packFile(const std::string &language)
        {
            const std::filesystem::path game = PS2Runtime::getIoPaths().elfDirectory;
            std::error_code error;
            for (const std::filesystem::path &candidate : {game / "Packs" / "subtitles", game.parent_path() / "Packs" / "subtitles"})
                if (std::filesystem::is_directory(candidate, error))
                    return candidate / (language + ".txt");
            return game.parent_path() / "Packs" / "subtitles" / (language + ".txt");
        }

        size_t load(const std::filesystem::path &file)
        {
            g_lines.clear();
            g_cueCount = 0;
            std::error_code error;
            g_fileTime = std::filesystem::last_write_time(file, error);
            std::ifstream in(file, std::ios::binary);
            std::string line;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.empty() || line[0] == '#')
                    continue;
                const size_t equals = line.find(" = ");
                if (equals == std::string::npos)
                    continue;
                std::istringstream head(line.substr(0, equals));
                std::string id, start;
                Cue entry;
                if (!(head >> id >> entry.seconds))
                    continue;
                if (head >> start && start.size() > 1u && start[0] == '@')
                    entry.start = std::strtof(start.c_str() + 1, nullptr);
                // UTF-8 into the game's Latin-1, as a text pack's values (the fonts draw the disc's accented letters)
                entry.text = decodePackValue(line.substr(equals + 3), file.filename().string() + " " + id,
                                             [](const std::string &message) { std::fprintf(stderr, "%s\n", message.c_str()); });
                if (entry.text.empty())
                    continue;
                std::vector<Cue> &cues = g_lines[static_cast<uint32_t>(std::strtoul(id.c_str(), nullptr, 16))];
                cues.push_back(std::move(entry));
                std::sort(cues.begin(), cues.end(), [](const Cue &a, const Cue &b) { return a.start < b.start; });
                ++g_cueCount;
            }
            return g_cueCount;
        }

        void streamBefore(uint8_t *rdram, R5900Context *ctx)
        {
            const uint32_t def = getRegU32(ctx, 5) & 0x1FFFFFFFu;
            if (def < 0x00100000u || def >= PS2_RAM_SIZE - 0x20u)
                return;
            const uint32_t id = readU32(rdram, def);
            if (rdram[def + 0x15u] != 0u)
                return;
            const auto line = g_lines.find(id);
            if (g_trace)
                std::fprintf(stderr, "[mksm-subtitles] stream %08X (file %u)%s%s%s\n", id, readU32(rdram, def + 4u),
                             line != g_lines.end() ? ": " : "", line != g_lines.end() ? line->second.front().text.c_str() : "",
                             line != g_lines.end() && line->second.size() > 1u ? " ..." : "");
            if (line == g_lines.end())
                return;
            g_playing = &line->second;
            g_playingId = id;
            g_elapsed = 0;
            g_shownCue = nullptr;
        }

        // the text in lines no wider than the box (words kept whole), at most two: the end of a longer one is lost
        std::vector<std::string> wrap(uint8_t *rdram, R5900Context *ctx, const std::string &text, float width)
        {
            std::vector<std::string> lines;
            std::string current;
            std::istringstream words(text);
            std::string word;
            const auto fits = [&](const std::string &candidate) {
                const uint32_t string = labelString(rdram, candidate);
                return string != 0u && static_cast<float>(static_cast<int32_t>(callGameFunctionF(
                                           rdram, ctx, g_displayRuntime, kFontMeasure, {string, photomode::kFont}))) <= width;
            };
            while (words >> word)
            {
                const std::string candidate = current.empty() ? word : current + " " + word;
                if (current.empty() || (candidate.size() < kLabelTextSlotSize - 1u && fits(candidate)))
                    current = candidate;
                else
                {
                    lines.push_back(current);
                    current = word;
                }
            }
            if (!current.empty())
                lines.push_back(current);
            if (lines.size() > 2u)
                lines.resize(2u);
            return lines;
        }

        void bandBefore(uint8_t *, R5900Context *) { g_bandFrames = 0; }

        void frameAfter(uint8_t *rdram, R5900Context *ctx)
        {
            if (g_bandFrames < 1000)
                ++g_bandFrames;
            if (++g_checkFrames >= 60)
            {
                g_checkFrames = 0;
                std::error_code error;
                const auto time = std::filesystem::last_write_time(g_file, error);
                if (!error && time != g_fileTime)
                {
                    load(g_file);
                    const auto again = g_lines.find(g_playingId);
                    g_playing = g_playing != nullptr && again != g_lines.end() ? &again->second : nullptr;
                    g_shownCue = nullptr;
                    std::fprintf(stderr, "[mksm-subtitles] %zu cues read again from %s\n", g_cueCount,
                                 g_file.string().c_str());
                }
            }
            if (g_playing == nullptr || g_displayRuntime == nullptr)
                return;
            // the cue of this moment: the last one started, while it lasts (the pack's times: from the voice heard)
            const float now = static_cast<float>(g_elapsed++) / 60.0f;
            const Cue *cue = nullptr;
            bool later = false;
            for (const Cue &candidate : *g_playing)
                if (candidate.start <= now)
                    cue = &candidate;
                else
                    later = true;
            if (cue != nullptr && now >= cue->start + cue->seconds)
                cue = nullptr;
            if (cue == nullptr)
            {
                if (!later)
                    g_playing = nullptr; // every cue shown
                return;
            }
            if (g_bandFrames < 3)
                return;
            if (cue != g_shownCue)
            {
                g_wrapped = wrap(rdram, ctx, cue->text, 560.0f);
                g_shownCue = cue;
            }
            const std::vector<std::string> &lines = g_wrapped;
            constexpr float kBottom = 422.0f, kLine = 18.0f;
            for (size_t i = 0; i < lines.size(); ++i)
                photomode::drawString(rdram, ctx, 320.0f, kBottom - kLine * static_cast<float>(lines.size() - 1u - i), lines[i],
                                      photomode::Align::Centre, photomode::kWhite);
        }

        void install(PS2Runtime &runtime)
        {
            // set aside for now (the user, 2026-12-18): the setting is not read; MKSM_SUBTITLES_TEST=1 (a test
            // switch) lets MKSM_SUBTITLES work for the work on it
            const char *test = std::getenv("MKSM_SUBTITLES_TEST");
            if (!test || std::strcmp(test, "1") != 0)
                return;
            const char *language = std::getenv("MKSM_SUBTITLES");
            if (!language || !*language || std::strcmp(language, "off") == 0 || std::strcmp(language, "0") == 0)
                return;
            g_trace = std::getenv("MKSM_TRACE_SUBTITLES") && std::strcmp(std::getenv("MKSM_TRACE_SUBTITLES"), "1") == 0;
            const std::filesystem::path file = packFile(language);
            g_file = file;
            if (load(file) == 0u)
            {
                std::fprintf(stderr, "[mksm-subtitles] no subtitles: %s holds no lines\n", file.string().c_str());
                return;
            }
            if (!installGuestHook(runtime, g_streamHook, streamBefore, nullptr) ||
                !installGuestHook(runtime, g_frameHook, nullptr, frameAfter) ||
                !installGuestHook(runtime, g_bandHook, bandBefore, nullptr))
            {
                std::fprintf(stderr, "[mksm-subtitles] the hooks could not be installed: no subtitles\n");
                return;
            }
            std::fprintf(stderr, "[mksm-subtitles] %zu cues of %zu sounds from %s\n", g_cueCount, g_lines.size(),
                         file.string().c_str());
        }
    }

    void survivalSessionOver() { survival::g_session = false; }
    void difficultyTextLoaded(uint8_t *rdram) { difficulty::textLoaded(rdram); }
    void difficultyBeforeSave(uint8_t *rdram)
    {
        difficulty::markState(rdram);
        if (survival::g_on)
            survival::check(rdram); // Shao Kahn beaten since the portal: unlocked with this save
    }
    void setCameraHold(bool on) { enhancedcam::g_hold = on; }
    void setCameraSpeed(const std::string &value) { enhancedcam::g_speed = enhancedcam::parseSpeed(value.c_str()); }
    void setCameraSmoothing(const std::string &value) { enhancedcam::g_smoothing = std::clamp(std::atoi(value.c_str()), 0, 2); }

    void applyMksmOverrides(PS2Runtime &runtime)
    {
        // The VU1 programs translated ahead of time (vu1_runtime.cpp, MKSM_VU1).
        ps2xInstallVuTranslation(runtime); // the VU1 and the VU0 microprograms (MKSM_VU1, MKSM_VU0)
        mksmInstallGsDump(runtime);
        // The runtime logs through stdout, which is block-buffered when redirected to a file; without this the end
        // of logs/run.log is lost when scripts/run.cmd stops the game.
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        // The window title: the port's name alone (patches/0023, 0079; the frame rate is in MKSM_FRAME_INFO's panel).
        ps2_frame_counter::titleName() = "WuShi Recomp";
        ps2_frame_counter::plainTitle() = true;
        // The window draws once per vertical blank of the game, with vertical sync (patches/0080): no game frame shown
        // twice or skipped against raylib's 60 Hz timer, no tearing; display.framerate raises the limit to 120 or the
        // monitor's refresh rate. MKSM_PACING=timer keeps the timer.
        mksm_live::applyFramerate(mksm_settings::value("display.framerate"));
        // the HD textures of a pack (found by z_settings.cpp), on unless display.textures is classic
        ps2xSetTextureReplacements(mksm_settings::value("display.textures") != "classic");
        // The runtime's own guest allocations (SIF command packets, GS upload packets...) go below the ELF, which
        // loads at 0x100000: the heap SetupHeap names is the one the game's own malloc manages (patches/0020).
        runtime.setPrivateGuestHeap(0x000A0000u, 0x00100000u);
        // The runtime's guest pools (0x31000 bytes) and the stacks of guest invocations (20 of 16 KB) go below that
        // heap too (patches/0071): at 0x1F00000-0x1FE0000 they cut 960 KB off the heap the game asks for (up to its
        // main stack at 0x1FF0000), and a cutscene's 434 KB stream buffer did not fit (Wasteland Map 10 stayed black).
        // Nothing of the game lives below 0x100000; the first 128 KB stay unused: the runtime's EE kernel words are there
        // (the syscall table mirror at 0x11F80, the probe words at 0x2F0) and a pool on top of them would clobber them.
        if (!runtime.setRuntimeGuestArea(0x00020000u, 0x00054000u, 0x000A0000u))
            std::fprintf(stderr, "[mksm] the runtime guest area was refused\n");
        configureDiscImage();
        configureDisplay(runtime);
        mksmInstallSettingsMenu(); // the PC settings menu over the picture (z_settings_menu.cpp)
        startWindowPlacement();
        startVolume();
        configureVideoMode(runtime);
        configureDebugMenu(runtime);
        replaceSbrk(runtime);
        installMovieSkip(runtime);
        installScorpionUnfiltered(runtime);
        installBossBarWatch(runtime);
        installFatalityLevelLimit(runtime);
        installDebugMenuBothPads(runtime);
        installFighterAngleGuard(runtime);
        installBootMessageSkip(runtime);
        installTestClock(runtime);
        installGameText(runtime);
        installVoiceLanguage(runtime);
        installSaveDeletion(runtime);
        installPcOptionRows(runtime);
        installFontLabels(runtime);
        installFontLines(runtime);
        installWide2d(runtime);
        installMenuControls(runtime);
        installSaveBackdrop(runtime);
        installButtonPrompts(runtime);
        installGuestHook(runtime, g_selectFooterHook, selectFooterBefore, selectFooterAfter);
        installUnlockAll(runtime);
        installProgressive(runtime);
        hookmod::install(runtime); // the hook menu (MKSM_HOOK=1), inspired by MKSMHook
        enhancedcam::install(runtime); // Camera Hold, Speed and Smoothing
        difficulty::install(runtime);  // Normal, Hard and Immortal
        survival::install(runtime);    // Survival Mode's unlock
        photomode::install(runtime);   // Photo Mode in the pause menu (after the PC rows)
        subtitles::install(runtime);   // the subtitles of the spoken lines (a pack in Packs/subtitles)
        installSpu2Trace(runtime);
        installSyncVTrace(runtime);
        installStall(runtime);
        installAdxRefillLockHook(runtime);
        installThreadTrace(runtime);
        installNodeLoopGuard(runtime);
        installScenery(runtime);
        ps2_bringup::setCodeRange(kGameCodeStart, kGameCodeEnd);
        ps2_bringup::install(runtime); // PS2X_TRACE_CALLS, PS2X_TRACE_WATCH, PS2X_PROFILE
        startDisplayTrace(runtime);
        mksm_presence::startDiscordPresence(); // Discord's Rich Presence (z_discord_presence.cpp), fed by the room watcher
        startRoomTrace(runtime);
        startThreadWatch(runtime);
        std::fprintf(stderr, "[mksm] overrides applied: MKSM (SLES-53524)\n");
    }
}

// The settings menu's live changes (settings_live.h); called on the window's thread.
namespace mksm_live
{
    bool applyAspect(const std::string &setting)
    {
        const float aspect = aspectOfSetting(setting.c_str());
        if (aspect < 0.0f || !g_displayRuntime)
            return false;
        g_displayRuntime->setDisplayAspect(aspect); // the aspect loop brings the 3D view in step
        return true;
    }

    void applyFilter(const std::string &setting) { ps2SetHostSmoothScaling(setting != "nearest"); }

    void applyDeinterlace(const std::string &setting)
    {
        if (g_displayRuntime)
            g_displayRuntime->gs().setFieldBlending(setting != "0");
    }

    // The window's frame-rate limit (patches/0080). 60: one window frame per vertical blank of the game, with
    // vertical sync. 120 or 240 (any number above 60): at most that many a second, with vertical sync up to the
    // monitor's refresh rate and without above it. monitor: every refresh of the monitor. The game runs at its own 60
    // frames a second in all of them. uncapped: as many as the host draws, without vertical sync (a measure of the
    // renderer). MKSM_PACING=timer keeps raylib's 60 Hz timer, without sync.
    void applyFramerate(const std::string &setting)
    {
        const char *pacing = std::getenv("MKSM_PACING");
        if (pacing && std::string(pacing) == "timer")
        {
            ps2HostFrameCap() = 60;
            ps2HostVsync() = false;
            ps2HostPaceToGame() = false;
            return;
        }
        if (setting == "uncapped")
        {
            ps2HostFrameCap() = 0;
            ps2HostVsync() = false;
            ps2HostPaceToGame() = false;
            return;
        }
        const int cap = std::atoi(setting.c_str());
        const bool monitor = setting == "monitor", capped = cap > 60;
        ps2HostFrameCap() = capped ? cap : 0;
        ps2HostVsync() = true;
        ps2HostPaceToGame() = !capped && !monitor;
    }

    // the GPU backend changes its super-sampling rate and progressive scanout while running (patches/0077)
    void applyPicture()
    {
        if (!g_displayRuntime)
            return;
        const int samples = std::atoi(mksm_settings::value("display.supersampling").c_str());
        const bool highResolution = mksm_settings::value("display.resolution") == "2";
        g_displayRuntime->gs().setPictureSettings(static_cast<uint32_t>(std::max(samples, 1)), highResolution);
        // the native renderer's resolution: "native" (the monitor's) or <width>x<height>
        unsigned width = 0, height = 0;
        if (std::sscanf(mksm_settings::value("display.screen_resolution").c_str(), "%ux%u", &width, &height) != 2)
            width = height = 0;
        NativeGSSetResolution(width, height);
    }


    void holdGamePad(bool hold)
    {
        if (hold)
            ps2_stubs::setPadOverrideState(0xFFFFu, 0x80, 0x80, 0x80, 0x80);
        else
            releasePad();
    }
}

PS2_REGISTER_GAME_OVERRIDE("Mortal Kombat: Shaolin Monks (SLES-53524)", "SLES_535.24", 0x0011C038u, 0u, applyMksmOverrides)
