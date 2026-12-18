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
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "psapi.lib")
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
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
#ifdef _WIN32
    namespace
    {
        struct PcInfo
        {
            std::string cpu, gpu, os;
            unsigned cores = 0;
            uint64_t vram = 0;
        };

        std::string narrow(const wchar_t *text)
        {
            std::string out;
            for (; text && *text; ++text)
                out += *text < 128 ? static_cast<char>(*text) : '?';
            while (!out.empty() && out.back() == ' ')
                out.pop_back();
            size_t lead = out.find_first_not_of(' ');
            return lead == std::string::npos ? std::string() : out.substr(lead);
        }

        // the PC: the processor's name (the registry) and physical cores, the GPU with the most dedicated memory (the
        // display drivers' entries: their description and HardwareInformation.qwMemorySize), the Windows build
        PcInfo pcInfo()
        {
            PcInfo info;
            wchar_t text[256];
            DWORD size = sizeof(text);
            if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                             L"ProcessorNameString", RRF_RT_REG_SZ, nullptr, text, &size) == ERROR_SUCCESS)
                info.cpu = narrow(text);
            DWORD bytes = 0;
            GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &bytes);
            std::vector<char> buffer(bytes);
            if (bytes && GetLogicalProcessorInformationEx(RelationProcessorCore,
                                                          reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()), &bytes))
                for (DWORD at = 0; at < bytes;)
                {
                    const auto *entry = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data() + at);
                    ++info.cores;
                    at += entry->Size;
                }
            const wchar_t *kDisplay = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
            HKEY display = nullptr;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kDisplay, 0, KEY_READ, &display) == ERROR_SUCCESS)
            {
                for (DWORD i = 0;; ++i)
                {
                    wchar_t name[64];
                    DWORD nameSize = 64;
                    if (RegEnumKeyExW(display, i, name, &nameSize, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
                        break;
                    uint64_t memory = 0;
                    DWORD memorySize = sizeof(memory);
                    if (RegGetValueW(display, name, L"HardwareInformation.qwMemorySize", RRF_RT_REG_QWORD, nullptr, &memory,
                                     &memorySize) != ERROR_SUCCESS)
                    {
                        DWORD small = 0;
                        memorySize = sizeof(small);
                        if (RegGetValueW(display, name, L"HardwareInformation.MemorySize", RRF_RT_REG_DWORD | RRF_RT_REG_BINARY,
                                         nullptr, &small, &memorySize) == ERROR_SUCCESS)
                            memory = small;
                    }
                    size = sizeof(text);
                    if (memory > info.vram &&
                        RegGetValueW(display, name, L"DriverDesc", RRF_RT_REG_SZ, nullptr, text, &size) == ERROR_SUCCESS)
                    {
                        info.vram = memory;
                        info.gpu = narrow(text);
                    }
                }
                RegCloseKey(display);
            }
            using RtlGetVersionFn = LONG(WINAPI *)(OSVERSIONINFOW *);
            OSVERSIONINFOW version{};
            version.dwOSVersionInfoSize = sizeof(version);
            if (const auto get = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
                get && get(&version) == 0)
            {
                char os[40];
                std::snprintf(os, sizeof(os), "Windows %s (build %lu)",
                              version.dwMajorVersion == 10 && version.dwBuildNumber >= 22000 ? "11"
                              : version.dwMajorVersion == 10                                ? "10"
                                                                                            : "?",
                              static_cast<unsigned long>(version.dwBuildNumber));
                info.os = os;
            }
            return info;
        }
    }
#endif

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
            // MKSM_TRACE_HOST_THREADS=1: every 5 s, each thread's CPU in per cent of one processor thread, by name
            // ([mksm-hostthreads]; the threads without a name, the drivers' among them, added up as "unnamed")
            const char *traceEnv = std::getenv("MKSM_TRACE_HOST_THREADS");
            const bool trace = traceEnv && *traceEnv && *traceEnv != '0';
            std::map<std::string, uint64_t> traceCpu;
            uint64_t traceStart = 0, traceProcess = 0;
            unsigned gpuTurn = 0;
            unsigned snapshotTurn = 0;
            std::map<DWORD, HANDLE> handles; // the process's threads, open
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
                // the process's threads: a snapshot of every thread of the machine is costly (about a tenth of a
                // processor thread at two a second), so it is taken every 5 s and the handles kept between
                if (snapshotTurn++ % 10 == 0)
                {
                    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
                    if (snapshot != INVALID_HANDLE_VALUE)
                    {
                        THREADENTRY32 entry{};
                        entry.dwSize = sizeof entry;
                        for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry))
                        {
                            if (entry.th32OwnerProcessID != self || handles.count(entry.th32ThreadID))
                                continue;
                            if (HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID))
                                handles[entry.th32ThreadID] = thread;
                        }
                        CloseHandle(snapshot);
                    }
                }
                for (auto it = handles.begin(); it != handles.end();)
                {
                    const DWORD id = it->first;
                    HANDLE thread = it->second;
                    FILETIME c{}, e{}, k{}, u{};
                    if (!GetThreadTimes(thread, &c, &e, &k, &u))
                    {
                        CloseHandle(thread);
                        it = handles.erase(it);
                        continue;
                    }
                    const uint64_t t = fileTime(k) + fileTime(u);
                    seen[id] = t;
                    auto name = names.find(id);
                    if (name == names.end() || name->second.empty())
                        name = names.insert_or_assign(id, threadName(thread)).first;
                    const auto last = lastThread.find(id);
                    if (trace && !first && last != lastThread.end())
                        traceCpu[name->second.empty() ? std::string("unnamed") : name->second] += t - last->second;
                    if (!first && last != lastThread.end() && elapsed > 0.0)
                    {
                        const float percent = float(double(t - last->second) / elapsed * 100.0);
                        threadsTotal += percent;
                        for (size_t i = 0; i < std::size(kNamed); ++i)
                            if (name->second == kNamed[i])
                                named[i] += percent;
                    }
                    DWORD code = 0;
                    if (GetExitCodeThread(thread, &code) && code != STILL_ACTIVE)
                    {
                        CloseHandle(thread);
                        names.erase(id);
                        it = handles.erase(it);
                        continue;
                    }
                    ++it;
                }
                lastThread.swap(seen);

                DWORD_PTR processMask = 0, systemMask = 0;
                if (GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask))
                {
                    unsigned usable = 0;
                    for (DWORD_PTR m = processMask; m; m &= m - 1)
                        ++usable;
                    s.usableThreads = usable;
                }
                static const PcInfo pc = pcInfo();
                s.vramTotal = pc.vram;
                s.cores = pc.cores;
                std::snprintf(s.cpuName, sizeof s.cpuName, "%s", pc.cpu.c_str());
                std::snprintf(s.gpuName, sizeof s.gpuName, "%s", pc.gpu.c_str());
                std::snprintf(s.osText, sizeof s.osText, "%s", pc.os.c_str());
                PROCESS_MEMORY_COUNTERS_EX memory{};
                memory.cb = sizeof memory;
                GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory), sizeof memory);
                MEMORYSTATUSEX system{};
                system.dwLength = sizeof system;
                GlobalMemoryStatusEx(&system);
                // the GPU's counters cost the most (a wildcard query over every engine of the machine): every 2 s
                if (gpuTurn++ % 4 == 0)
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
                if (trace)
                {
                    if (traceStart == 0)
                    {
                        traceStart = wall;
                        traceProcess = process;
                        traceCpu.clear();
                    }
                    else if (wall - traceStart >= 50000000ull)
                    {
                        const double span = double(wall - traceStart);
                        std::vector<std::pair<std::string, uint64_t>> sorted(traceCpu.begin(), traceCpu.end());
                        std::sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
                        std::string line;
                        char part[96];
                        for (const auto &[threadName, cpu] : sorted)
                        {
                            if (cpu * 200 < uint64_t(span)) // under 0.5 per cent
                                break;
                            std::snprintf(part, sizeof part, " %s=%.1f", threadName.c_str(), double(cpu) / span * 100.0);
                            line += part;
                        }
                        std::fprintf(stderr, "[mksm-hostthreads] process=%.1f%s\n", double(process - traceProcess) / span * 100.0,
                                     line.c_str());
                        traceStart = wall;
                        traceProcess = process;
                        traceCpu.clear();
                    }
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

    namespace
    {
        // MKSM_TRACE_HOST_THREADS starts the sampler at boot, without the panel
        const bool g_traceThreadsStarted = [] {
            const char *value = std::getenv("MKSM_TRACE_HOST_THREADS");
            if (value && *value && *value != '0')
                start();
            return true;
        }();
    }

    Snapshot latest()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        return g_latest;
    }
}
