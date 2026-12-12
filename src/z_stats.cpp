// The sampler of host_stats.h (MKSM_FRAME_INFO's panel): the game process's CPU, RAM and GPU use, twice a second.
#include "host_stats.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// without the GDI and USER parts, whose names (Rectangle, DrawText, CloseWindow...) clash with raylib's in the files
// built in the same unity batch after this one (main.cpp, ps2_debug_panel.cpp)
#ifndef NOGDI
#define NOGDI
#endif
#ifndef NOUSER
#define NOUSER
#endif
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <tlhelp32.h>
#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "psapi.lib")
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace host_stats
{
    namespace
    {
        std::mutex g_mutex;
        Snapshot g_latest;

#ifdef _WIN32
        uint64_t fileTime(const FILETIME &t) { return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; }

        // the threads named by the port, in the panel's order; the rest of the process is "other"
        const char *const kNamed[] = {"GameThread", "GsThread", "Vif1Thread", "IopThread", "WindowThread", "HdTextureLoader"};
        const char *const kShort[] = {"game", "gs", "vif1", "iop", "window", "hd load"};

        std::string threadName(HANDLE thread)
        {
            PWSTR wide = nullptr;
            std::string name;
            if (SUCCEEDED(GetThreadDescription(thread, &wide)) && wide)
            {
                for (const wchar_t *p = wide; *p; ++p)
                    name.push_back(*p < 128 ? char(*p) : '?');
                LocalFree(wide);
            }
            return name;
        }

        struct Gpu
        {
            PDH_HQUERY query = nullptr;
            PDH_HCOUNTER engines = nullptr, memory = nullptr;
            bool ok = false;

            void open()
            {
                if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS)
                    return;
                const std::wstring pid = std::to_wstring(GetCurrentProcessId());
                const std::wstring e = L"\\GPU Engine(pid_" + pid + L"_*)\\Utilization Percentage";
                const std::wstring m = L"\\GPU Process Memory(pid_" + pid + L"_*)\\Dedicated Usage";
                ok = PdhAddEnglishCounterW(query, e.c_str(), 0, &engines) == ERROR_SUCCESS;
                if (PdhAddEnglishCounterW(query, m.c_str(), 0, &memory) != ERROR_SUCCESS)
                    memory = nullptr;
                PdhCollectQueryData(query);
            }

            // the instances of a counter, formatted
            template <typename F>
            static void each(PDH_HCOUNTER counter, DWORD format, F &&f)
            {
                DWORD bytes = 0, count = 0;
                if (PdhGetFormattedCounterArrayW(counter, format, &bytes, &count, nullptr) != PDH_MORE_DATA || !bytes)
                    return;
                std::vector<uint8_t> buffer(bytes);
                auto *items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W *>(buffer.data());
                if (PdhGetFormattedCounterArrayW(counter, format, &bytes, &count, items) != ERROR_SUCCESS)
                    return;
                for (DWORD i = 0; i < count; ++i)
                    if (items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA || items[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA)
                        f(items[i].szName, items[i].FmtValue);
            }

            void sample(Snapshot &s)
            {
                if (!ok || PdhCollectQueryData(query) != ERROR_SUCCESS)
                    return;
                std::map<std::wstring, double> byType; // engtype_3D, engtype_Copy, ...
                each(engines, PDH_FMT_DOUBLE, [&](const wchar_t *name, const PDH_FMT_COUNTERVALUE &v) {
                    const wchar_t *type = std::wcsstr(name, L"engtype_");
                    byType[type ? type + 8 : L"?"] += v.doubleValue;
                });
                s.gpuKnown = true;
                s.gpu = s.gpu3d = 0.0f;
                for (const auto &t : byType)
                {
                    s.gpu = std::max(s.gpu, float(t.second));
                    if (t.first == L"3D")
                        s.gpu3d = float(t.second);
                }
                s.gpu = std::min(s.gpu, 100.0f);
                s.gpu3d = std::min(s.gpu3d, 100.0f);
                s.vram = 0;
                if (memory)
                    each(memory, PDH_FMT_LARGE, [&](const wchar_t *, const PDH_FMT_COUNTERVALUE &v) {
                        s.vram += uint64_t(v.largeValue);
                    });
            }
        };

        void loop()
        {
            Snapshot s;
            SYSTEM_INFO info{};
            GetSystemInfo(&info);
            s.processors = std::max<DWORD>(1, info.dwNumberOfProcessors);
            Gpu gpu;
            gpu.open();
            const DWORD self = GetCurrentProcessId();
            uint64_t lastWall = 0, lastProcess = 0, lastIdle = 0, lastSystem = 0;
            std::map<DWORD, uint64_t> lastThread; // thread id -> its CPU time
            std::map<DWORD, std::string> names;
            for (;;)
            {
                FILETIME now{}, created{}, exited{}, kernel{}, user{}, idle{}, sysKernel{}, sysUser{};
                GetSystemTimeAsFileTime(&now);
                const uint64_t wall = fileTime(now);
                GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
                const uint64_t process = fileTime(kernel) + fileTime(user);
                GetSystemTimes(&idle, &sysKernel, &sysUser);
                const uint64_t sysIdle = fileTime(idle), sysAll = fileTime(sysKernel) + fileTime(sysUser);
                const double elapsed = double(wall - lastWall); // 100 ns
                const bool first = lastWall == 0;

                // the threads, by the names the port gives them
                float named[std::size(kNamed)] = {};
                float threadsTotal = 0.0f;
                std::map<DWORD, uint64_t> seen;
                HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
                if (snapshot != INVALID_HANDLE_VALUE)
                {
                    THREADENTRY32 entry{};
                    entry.dwSize = sizeof entry;
                    for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry))
                    {
                        if (entry.th32OwnerProcessID != self)
                            continue;
                        HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID);
                        if (!thread)
                            continue;
                        FILETIME c{}, e{}, k{}, u{};
                        if (GetThreadTimes(thread, &c, &e, &k, &u))
                        {
                            const uint64_t t = fileTime(k) + fileTime(u);
                            seen[entry.th32ThreadID] = t;
                            auto name = names.find(entry.th32ThreadID);
                            if (name == names.end() || name->second.empty())
                                name = names.insert_or_assign(entry.th32ThreadID, threadName(thread)).first;
                            const auto last = lastThread.find(entry.th32ThreadID);
                            if (!first && last != lastThread.end() && elapsed > 0.0)
                            {
                                const float percent = float(double(t - last->second) / elapsed * 100.0);
                                threadsTotal += percent;
                                for (size_t i = 0; i < std::size(kNamed); ++i)
                                    if (name->second == kNamed[i])
                                        named[i] += percent;
                            }
                        }
                        CloseHandle(thread);
                    }
                    CloseHandle(snapshot);
                }
                lastThread.swap(seen);

                PROCESS_MEMORY_COUNTERS_EX memory{};
                memory.cb = sizeof memory;
                GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory), sizeof memory);
                MEMORYSTATUSEX system{};
                system.dwLength = sizeof system;
                GlobalMemoryStatusEx(&system);
                gpu.sample(s);

                if (!first && elapsed > 0.0)
                {
                    s.cpuProcess = float(double(process - lastProcess) / elapsed / s.processors * 100.0);
                    const double sysDelta = double(sysAll - lastSystem);
                    s.cpuMachine = sysDelta > 0.0 ? float((1.0 - double(sysIdle - lastIdle) / sysDelta) * 100.0) : 0.0f;
                    s.threadCount = 0;
                    float namedTotal = 0.0f;
                    for (size_t i = 0; i < std::size(kNamed) && s.threadCount < kThreads; ++i)
                    {
                        std::snprintf(s.threads[s.threadCount].name, sizeof s.threads[0].name, "%s", kShort[i]);
                        s.threads[s.threadCount++].percent = named[i];
                        namedTotal += named[i];
                    }
                    if (s.threadCount < kThreads)
                    {
                        std::snprintf(s.threads[s.threadCount].name, sizeof s.threads[0].name, "other");
                        s.threads[s.threadCount++].percent = std::max(0.0f, threadsTotal - namedTotal);
                    }
                    s.workingSet = memory.WorkingSetSize;
                    s.privateBytes = memory.PrivateUsage;
                    s.systemTotal = system.ullTotalPhys;
                    s.systemAvailable = system.ullAvailPhys;
                    const float ram = system.ullTotalPhys ? float(double(system.ullTotalPhys - system.ullAvailPhys) /
                                                                  double(system.ullTotalPhys) * 100.0)
                                                          : 0.0f;
                    if (s.historyCount == kHistory)
                    {
                        std::memmove(s.cpuHistory, s.cpuHistory + 1, sizeof(float) * (kHistory - 1));
                        std::memmove(s.gpuHistory, s.gpuHistory + 1, sizeof(float) * (kHistory - 1));
                        std::memmove(s.ramHistory, s.ramHistory + 1, sizeof(float) * (kHistory - 1));
                        --s.historyCount;
                    }
                    s.cpuHistory[s.historyCount] = s.cpuProcess;
                    s.gpuHistory[s.historyCount] = s.gpuKnown ? s.gpu : 0.0f;
                    s.ramHistory[s.historyCount] = ram;
                    ++s.historyCount;
                    s.valid = true;
                    std::lock_guard<std::mutex> lock(g_mutex);
                    g_latest = s;
                }
                lastWall = wall;
                lastProcess = process;
                lastIdle = sysIdle;
                lastSystem = sysAll;
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
        }
#endif
    }

    void start()
    {
#ifdef _WIN32
        static std::once_flag once;
        std::call_once(once, [] {
            std::thread([] {
                SetThreadDescription(GetCurrentThread(), L"StatsSampler");
                loop();
            }).detach();
        });
#endif
    }

    Snapshot latest()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        return g_latest;
    }
}
