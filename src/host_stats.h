#pragma once

// The game process's use of the PC (MKSM_FRAME_INFO's panel): CPU (the process, the machine, and the port's threads by
// name: GameThread, GsThread, Vif1Thread, IopThread, WindowThread, HdTextureLoader), RAM, and GPU (utilisation and video
// memory, from Windows' "GPU Engine" and "GPU Process Memory" performance counters, as the Task Manager shows them).
// Sampled twice a second on a thread of its own (z_stats.cpp); no Windows types here.

#include <cstddef>
#include <cstdint>

namespace host_stats
{
    constexpr size_t kHistory = 120; // samples kept (60 s)
    constexpr size_t kThreads = 8;

    struct ThreadUse
    {
        char name[24];
        float percent; // of one processor
    };

    struct Snapshot
    {
        bool valid = false;
        unsigned processors = 0;
        unsigned usableThreads = 0; // the processors the game may run on (its affinity: fewer in a stress test)
        float cpuProcess = 0.0f; // % of the whole machine
        float cpuMachine = 0.0f; // every process, % of the whole machine
        ThreadUse threads[kThreads] = {};
        size_t threadCount = 0;  // the named threads, then "other" (the rest of the process)
        uint64_t workingSet = 0, privateBytes = 0, systemTotal = 0, systemAvailable = 0;
        bool gpuKnown = false;
        float gpu = 0.0f;   // the busiest engine type (3D, copy, video...), % as the Task Manager shows it
        float gpu3d = 0.0f; // the 3D engines
        uint64_t vram = 0;  // dedicated video memory in use by the process
        uint64_t vramTotal = 0; // the GPU's dedicated video memory (the display driver's, the largest), 0 unknown
        // the PC, read once: the processor's name and physical cores, the GPU's name, the Windows build
        char cpuName[64] = {};
        unsigned cores = 0;
        char gpuName[64] = {};
        char osText[40] = {};
        // history, oldest first: CPU of the process, GPU, RAM in use (% of the machine's)
        float cpuHistory[kHistory] = {}, gpuHistory[kHistory] = {}, ramHistory[kHistory] = {};
        size_t historyCount = 0;
    };

    void start();          // the sampler thread (once)
    Snapshot latest();     // the last sample
}
