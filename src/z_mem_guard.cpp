// The wide overwrite's trap, on by default until its writer is caught (the user, 2026-12-20; MKSM_MEM_GUARD=0 off): the freezes of 2026-12-13, 2026-12-18 and 2026-12-19 began when the CRI file
// system's server thread (0x415990) called the callback at 0x75C0D8, a slot only ever cleared by the game, and found a
// heap pointer there; the same pointer filled 0x75C0DC, the room manager's map word 0x5E32C4 and the preferences' mode
// word: something wrote one value over a wide range of memory, during a room's load.
// The guard sets x64 hardware data breakpoints (the debug registers DR0..DR2 of every thread of the process, threads
// started later included) on the slot, its argument and the map word, and a vectored exception handler logs each write
// as it happens, in the writing thread: its name, the value, and its stack, each frame named by the generated function
// that holds it (sub_<guest address>+offset, from the runtime's table of generated functions, so it works without
// debug symbols) ([mksm-guard] lines). Only foreign values are logged (BAD); MKSM_MEM_GUARD=1 also logs the ordinary
// writes (the game's clears of the slot, the map numbers), a handful per run. When the slot takes a value other than zero, the run of that value around the slot is measured and
// the guest memory saved to logs\memguard-rdram.bin (32 MB, never committed). No thread spins: the cost is nil.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOGDI
#define NOGDI
#endif
#ifndef NOUSER
#define NOUSER
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace mksm_memguard
{
    namespace
    {
        constexpr uint32_t kSlot = 0x0075C0D8u;     // the CRI server's callback, cleared at init
        constexpr uint32_t kSlotArg = 0x0075C0DCu;  // its argument
        constexpr uint32_t kMapWord = 0x005E32C4u;  // the room manager's map number
        constexpr uint32_t kRamSize = 0x02000000u;
        constexpr uint32_t kWatched[3] = {kSlot, kSlotArg, kMapWord};

        const uint8_t *g_rdram = nullptr;
        std::string g_dumpPath;
        std::vector<std::pair<uintptr_t, uint32_t>> g_functions; // host entry, guest address; sorted by host entry
        std::atomic<int> g_reports{0};
        std::atomic<bool> g_badSlot{false};
        bool g_verbose = false;
        std::mutex g_logLock;
        ULONGLONG g_startTick = 0;

        uint32_t word(uint32_t address)
        {
            uint32_t value;
            std::memcpy(&value, g_rdram + address, 4);
            return value;
        }

        // the generated function holding a host address: the nearest entry below it (a guess outside the game's code)
        std::string name(uint64_t rip)
        {
            char text[64];
            auto it = std::upper_bound(g_functions.begin(), g_functions.end(), std::make_pair(uintptr_t(rip), UINT32_MAX));
            HMODULE module = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(rip), &module);
            const uint64_t offset = module ? rip - reinterpret_cast<uint64_t>(module) : rip;
            if (it != g_functions.begin() && rip - std::prev(it)->first < 0x40000u)
            {
                --it;
                std::snprintf(text, sizeof(text), "sub_%08X+0x%llX(@0x%llX)", it->second,
                              static_cast<unsigned long long>(rip - it->first), static_cast<unsigned long long>(offset));
            }
            else
                std::snprintf(text, sizeof(text), "@0x%llX", static_cast<unsigned long long>(offset));
            return text;
        }

        std::string stackOf(CONTEXT context)
        {
            std::string line;
            for (int i = 0; i < 14 && context.Rip != 0; ++i)
            {
                line += " <- " + name(context.Rip);
                DWORD64 imageBase = 0;
                PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr);
                if (!function)
                {
                    context.Rip = *reinterpret_cast<const DWORD64 *>(context.Rsp);
                    context.Rsp += 8;
                }
                else
                {
                    void *handlerData = nullptr;
                    DWORD64 establisher = 0;
                    RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, function, &context, &handlerData,
                                     &establisher, nullptr);
                }
            }
            return line;
        }

        std::wstring threadName()
        {
            std::wstring result = L"-";
            PWSTR description = nullptr;
            if (SUCCEEDED(GetThreadDescription(GetCurrentThread(), &description)) && description)
            {
                if (*description)
                    result = description;
                LocalFree(description);
            }
            return result;
        }

        LONG CALLBACK onException(EXCEPTION_POINTERS *info)
        {
            if (info->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP)
                return EXCEPTION_CONTINUE_SEARCH;
            CONTEXT *context = info->ContextRecord;
            const DWORD64 hits = context->Dr6 & 0x7u;
            if (hits == 0u)
                return EXCEPTION_CONTINUE_SEARCH;
            context->Dr6 = 0;
            for (int i = 0; i < 3; ++i)
            {
                if (!(hits & (1u << i)))
                    continue;
                const uint32_t address = kWatched[i];
                const uint32_t value = word(address);
                bool bad = false;
                if (address == kMapWord)
                    bad = value >= 0x400u;
                else
                    bad = value != 0u;
                // the map word's ordinary changes: logged, without the stack after the first few
                const int n = g_reports.fetch_add(1);
                if (!bad && (!g_verbose || n >= 40))
                    continue;
                std::lock_guard<std::mutex> lock(g_logLock);
                std::fprintf(stderr, "[mksm-guard] %s0x%08X written: 0x%08X by thread %lu %ls at %.1f s:%s\n",
                             bad ? "BAD " : "", address, value, GetCurrentThreadId(), threadName().c_str(),
                             (GetTickCount64() - g_startTick) / 1000.0, (bad || n < 12) ? stackOf(*context).c_str() : "");
                std::fflush(stderr);
                if (bad && address != kMapWord)
                    g_badSlot = true;
            }
            return EXCEPTION_CONTINUE_EXECUTION;
        }

        // DR0..DR2 on the watched words, writes of 4 bytes (R/W = 01, LEN = 11), locally enabled
        bool arm(DWORD id)
        {
            HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, id);
            if (!thread)
                return false;
            bool done = false;
            if (SuspendThread(thread) != static_cast<DWORD>(-1))
            {
                CONTEXT context{};
                context.ContextFlags = CONTEXT_DEBUG_REGISTERS;
                if (GetThreadContext(thread, &context))
                {
                    context.Dr0 = reinterpret_cast<DWORD64>(g_rdram + kWatched[0]);
                    context.Dr1 = reinterpret_cast<DWORD64>(g_rdram + kWatched[1]);
                    context.Dr2 = reinterpret_cast<DWORD64>(g_rdram + kWatched[2]);
                    DWORD64 dr7 = context.Dr7 & ~0xFFF0003Full;
                    for (int i = 0; i < 3; ++i)
                        dr7 |= (1ull << (i * 2)) | (0xDull << (16 + i * 4)); // L<i>, R/W 01, LEN 11
                    context.Dr7 = dr7;
                    done = SetThreadContext(thread, &context) != FALSE;
                }
                ResumeThread(thread);
            }
            CloseHandle(thread);
            return done;
        }

        void report()
        {
            const uint32_t value = word(kSlot);
            uint32_t low = kSlot, high = kSlot;
            for (uint32_t a = kSlot, gap = 0; a >= 4u && gap <= 4u; a -= 4u)
            {
                if (word(a) == value) { low = a; gap = 0; } else ++gap;
            }
            for (uint32_t a = kSlot, gap = 0; a + 4u < kRamSize && gap <= 4u; a += 4u)
            {
                if (word(a) == value) { high = a; gap = 0; } else ++gap;
            }
            uint32_t count = 0;
            for (uint32_t a = 0; a < kRamSize; a += 4u)
                count += word(a) == value ? 1u : 0u;
            std::lock_guard<std::mutex> lock(g_logLock);
            std::fprintf(stderr, "[mksm-guard] the value 0x%08X runs from 0x%08X to 0x%08X around the slot; %u words of RAM hold it\n",
                         value, low, high, count);
            if (!g_dumpPath.empty())
            {
                if (FILE *file = std::fopen(g_dumpPath.c_str(), "wb"))
                {
                    std::fwrite(g_rdram, 1, kRamSize, file);
                    std::fclose(file);
                    std::fprintf(stderr, "[mksm-guard] guest memory saved to %s\n", g_dumpPath.c_str());
                }
            }
            std::fflush(stderr);
        }
    }

    // table: the runtime's generated functions, one per 4 bytes of guest code from base (count slots)
    void start(const uint8_t *rdram, const char *dumpPath, const void *const *table, uint32_t base, uint32_t count,
               bool verbose)
    {
        if (!rdram)
            return;
        g_rdram = rdram;
        g_startTick = GetTickCount64();
        g_verbose = verbose;
        g_dumpPath = dumpPath ? dumpPath : "";
        if (table)
        {
            std::vector<std::pair<uintptr_t, uint32_t>> all;
            for (uint32_t i = 0; i < count; ++i)
            {
                if (table[i] && (i == 0 || table[i] != table[i - 1]))
                    all.emplace_back(reinterpret_cast<uintptr_t>(table[i]), base + i * 4u);
            }
            // a function's resume entries hold its own pointer: keep its lowest guest address
            std::sort(all.begin(), all.end());
            for (const auto &entry : all)
            {
                if (g_functions.empty() || g_functions.back().first != entry.first)
                    g_functions.push_back(entry);
            }
        }
        AddVectoredExceptionHandler(1, onException);
        std::thread([] {
            SetThreadDescription(GetCurrentThread(), L"MemGuard");
            const DWORD self = GetCurrentThreadId();
            const DWORD pid = GetCurrentProcessId();
            std::set<DWORD> armed;
            bool reported = false;
            for (;;)
            {
                HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
                if (snapshot != INVALID_HANDLE_VALUE)
                {
                    THREADENTRY32 entry{};
                    entry.dwSize = sizeof(entry);
                    for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry))
                    {
                        if (entry.th32OwnerProcessID == pid && entry.th32ThreadID != self &&
                            !armed.count(entry.th32ThreadID) && arm(entry.th32ThreadID))
                            armed.insert(entry.th32ThreadID);
                    }
                    CloseHandle(snapshot);
                }
                if (g_badSlot && !reported)
                {
                    Sleep(500); // let the writer finish its run
                    report();
                    reported = true;
                }
                Sleep(50);
            }
        }).detach();
        std::fprintf(stderr, "[mksm-guard] hardware breakpoints on 0x%08X, 0x%08X and 0x%08X (MKSM_MEM_GUARD=0 turns them off), %zu functions named\n",
                     kSlot, kSlotArg, kMapWord, g_functions.size());
    }
}
