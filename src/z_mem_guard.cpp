// MKSM_MEM_GUARD=1, a diagnostic: the freeze of 2026-12-18 (and of a run on 2026-12-13) began when the CRI file
// system's server thread (0x415990) called the callback at 0x75C0D8, a slot only ever cleared by the game, and found a
// heap pointer there; the same pointer filled 0x75C0DC, the room manager's map word and the preferences' mode word:
// something wrote one value over a wide range of memory. A host thread here polls the slot without pause; the moment
// it changes, it walks the stack of every other thread of the process (one at a time, suspended, with the unwind tables
// only, as the host profiler does), prints them with names ([mksm-guard] lines; the recompiled functions are named
// sub_<guest address>), then measures the run of the written value around the slot and saves the guest memory to
// logs\memguard-rdram.bin (32 MB, never committed). One report per process. It keeps one core busy.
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
#include <dbghelp.h>
#include <tlhelp32.h>
#include <immintrin.h>
#pragma comment(lib, "dbghelp.lib")

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace mksm_memguard
{
    namespace
    {
        constexpr uint32_t kSlot = 0x0075C0D8u;     // the CRI server's callback and its argument, cleared at init
        constexpr uint32_t kRamSize = 0x02000000u;

        struct ThreadStack
        {
            DWORD id = 0;
            std::wstring name;
            std::vector<uint64_t> frames;
        };

        uint32_t word(const uint8_t *rdram, uint32_t address)
        {
            uint32_t value;
            std::memcpy(&value, rdram + address, 4);
            return value;
        }

        ThreadStack walk(DWORD id)
        {
            ThreadStack stack;
            stack.id = id;
            HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION,
                                       FALSE, id);
            if (!thread)
                return stack;
            PWSTR description = nullptr;
            if (SUCCEEDED(GetThreadDescription(thread, &description)) && description)
            {
                stack.name = description;
                LocalFree(description);
            }
            if (SuspendThread(thread) != static_cast<DWORD>(-1))
            {
                CONTEXT context{};
                context.ContextFlags = CONTEXT_FULL;
                if (GetThreadContext(thread, &context))
                {
                    while (stack.frames.size() < 16 && context.Rip != 0)
                    {
                        stack.frames.push_back(context.Rip);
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
                }
                ResumeThread(thread);
            }
            CloseHandle(thread);
            return stack;
        }

        std::string symbol(HANDLE process, uint64_t address)
        {
            alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 256];
            auto *info = reinterpret_cast<SYMBOL_INFO *>(buffer);
            info->SizeOfStruct = sizeof(SYMBOL_INFO);
            info->MaxNameLen = 255;
            DWORD64 displacement = 0;
            char text[320];
            if (SymFromAddr(process, address, &displacement, info))
                std::snprintf(text, sizeof(text), "%s+0x%llX", info->Name, static_cast<unsigned long long>(displacement));
            else
                std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(address));
            return text;
        }

        void report(const uint8_t *rdram, const char *dumpPath)
        {
            const uint32_t value = word(rdram, kSlot);
            // the other threads first, while the writer may still be writing
            std::vector<ThreadStack> stacks;
            const DWORD self = GetCurrentThreadId();
            const DWORD pid = GetCurrentProcessId();
            HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            if (snapshot != INVALID_HANDLE_VALUE)
            {
                THREADENTRY32 entry{};
                entry.dwSize = sizeof(entry);
                for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry))
                {
                    if (entry.th32OwnerProcessID == pid && entry.th32ThreadID != self)
                        stacks.push_back(walk(entry.th32ThreadID));
                }
                CloseHandle(snapshot);
            }
            HANDLE process = GetCurrentProcess();
            SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
            SymInitialize(process, nullptr, TRUE);
            std::fprintf(stderr, "[mksm-guard] 0x%08X changed to 0x%08X (next word 0x%08X); the threads:\n", kSlot, value,
                         word(rdram, kSlot + 4u));
            for (const ThreadStack &stack : stacks)
            {
                if (stack.frames.empty())
                    continue;
                std::string line;
                for (uint64_t frame : stack.frames)
                    line += " <- " + symbol(process, frame);
                std::fprintf(stderr, "[mksm-guard] thread %lu %ls:%s\n", static_cast<unsigned long>(stack.id),
                             stack.name.empty() ? L"-" : stack.name.c_str(), line.c_str());
            }
            // the run of the value around the slot (words equal to it, allowing gaps of up to 4 other words)
            uint32_t low = kSlot, high = kSlot;
            for (uint32_t a = kSlot, gap = 0; a >= 4u && gap <= 4u; a -= 4u)
            {
                if (word(rdram, a) == value) { low = a; gap = 0; } else ++gap;
            }
            for (uint32_t a = kSlot, gap = 0; a + 4u < kRamSize && gap <= 4u; a += 4u)
            {
                if (word(rdram, a) == value) { high = a; gap = 0; } else ++gap;
            }
            uint32_t count = 0;
            for (uint32_t a = 0; a < kRamSize; a += 4u)
                count += word(rdram, a) == value ? 1u : 0u;
            std::fprintf(stderr, "[mksm-guard] the value runs from 0x%08X to 0x%08X around the slot; %u words of RAM hold it\n",
                         low, high, count);
            if (dumpPath && *dumpPath)
            {
                if (FILE *file = std::fopen(dumpPath, "wb"))
                {
                    std::fwrite(rdram, 1, kRamSize, file);
                    std::fclose(file);
                    std::fprintf(stderr, "[mksm-guard] guest memory saved to %s\n", dumpPath);
                }
            }
            std::fflush(stderr);
        }
    }

    void start(const uint8_t *rdram, const char *dumpPath)
    {
        if (!rdram)
            return;
        const std::string path = dumpPath ? dumpPath : "";
        std::thread([rdram, path] {
            SetThreadDescription(GetCurrentThread(), L"MemGuard");
            const volatile uint32_t *slot = reinterpret_cast<const volatile uint32_t *>(rdram + kSlot);
            while (slot[0] == 0u && slot[1] == 0u)
            {
                for (int i = 0; i < 16; ++i)
                    _mm_pause();
            }
            report(rdram, path.c_str());
        }).detach();
        std::fprintf(stderr, "[mksm-guard] watching 0x%08X (MKSM_MEM_GUARD=1)\n", kSlot);
    }
}
