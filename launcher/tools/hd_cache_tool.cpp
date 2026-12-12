// hd_cache_tool <pack folder> [threads]: makes the HD pack's cache (<pack folder>.cache) as the launcher does when it
// installs the pack, and prints its progress and how long it took. `check` before the folder only says its state.
#include "hd_cache.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

int main(int argc, char **argv)
{
    if (argc >= 3 && std::strcmp(argv[1], "check") == 0)
    {
        static const char *names[] = {"no pack", "missing", "out of date", "ready"};
        std::printf("%s\n", names[int(hdcache::check(argv[2]))]);
        return 0;
    }
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: hd_cache_tool <pack folder> [threads] | check <pack folder>\n");
        return 2;
    }
    hdcache::Progress progress;
    std::string error;
    bool ok = false;
    std::atomic<bool> finished{false};
    const auto start = std::chrono::steady_clock::now();
    std::thread worker([&]() { ok = hdcache::build(argv[1], progress, error, argc >= 3 ? unsigned(std::atoi(argv[2])) : 0u);
                                 finished = true; });
    uint64_t shown = ~0ull;
    while (!finished)
    {
        for (int i = 0; i < 50 && !finished; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (progress.done != shown)
        {
            shown = progress.done;
            const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            std::printf("%llu of %llu pictures, %llu MB, %.0f s\n", (unsigned long long)progress.done,
                        (unsigned long long)progress.total, (unsigned long long)(progress.bytes >> 20), s);
            std::fflush(stdout);
        }
    }
    worker.join();
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("%s in %.0f s: %llu pictures, %llu failed, %llu MB%s%s\n", ok ? "made" : "not made", s,
                (unsigned long long)progress.done, (unsigned long long)progress.failed,
                (unsigned long long)(progress.bytes >> 20), ok ? "" : ": ", ok ? "" : error.c_str());
    return ok ? 0 : 1;
}
