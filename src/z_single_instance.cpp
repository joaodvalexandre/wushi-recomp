// One game at a time per data folder (the idea from OpenShao's data folder lock, in our own code): two games on one
// game\mc0 could each write the save over the other's. The first game holds wushi.lock beside settings.ini, opened
// with no sharing and deleted when it closes (Windows closes it on any exit, a crash too). A second start finds it
// held, brings the first game's window to the front and quits before anything else starts. MKSM_SINGLE_INSTANCE=0
// lets two run (tests that need it). Called by the settings loader (z_settings.cpp), before main().
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// without the GDI and USER parts, whose names (Rectangle, CloseWindow...) clash with raylib's in the files of the same
// unity batch; the three window calls are looked up in user32.dll instead
#ifndef NOGDI
#define NOGDI
#endif
#ifndef NOUSER
#define NOUSER
#endif
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace mksm_instance
{
    namespace
    {
        HANDLE g_lock = INVALID_HANDLE_VALUE;
    }

    void hold(const std::filesystem::path &root)
    {
        if (const char *v = std::getenv("MKSM_SINGLE_INSTANCE"); v && std::strcmp(v, "0") == 0)
            return;
        const std::filesystem::path file = root / "wushi.lock";
        g_lock = CreateFileW(file.wstring().c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                             FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (g_lock != INVALID_HANDLE_VALUE)
            return;
        const DWORD error = GetLastError();
        if (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED)
        {
            std::fprintf(stderr, "[mksm] single instance: cannot open %s (error %lu), going on\n", file.string().c_str(),
                         static_cast<unsigned long>(error));
            return;
        }
        // the game is running already: its window to the front, and this one ends
        if (HMODULE user32 = LoadLibraryW(L"user32.dll"))
        {
            using FindWindowFn = HWND(WINAPI *)(const wchar_t *, const wchar_t *);
            using WindowFn = BOOL(WINAPI *)(HWND);
            using ShowFn = BOOL(WINAPI *)(HWND, int);
            const auto findWindow = reinterpret_cast<FindWindowFn>(GetProcAddress(user32, "FindWindowW"));
            const auto isIconic = reinterpret_cast<WindowFn>(GetProcAddress(user32, "IsIconic"));
            const auto showWindow = reinterpret_cast<ShowFn>(GetProcAddress(user32, "ShowWindow"));
            const auto toFront = reinterpret_cast<WindowFn>(GetProcAddress(user32, "SetForegroundWindow"));
            if (HWND window = findWindow ? findWindow(L"GLFW30", L"WuShi Recomp") : nullptr)
            {
                if (isIconic && showWindow && isIconic(window))
                    showWindow(window, 9); // SW_RESTORE
                if (toFront)
                    toFront(window);
            }
        }
        std::fprintf(stderr, "[mksm] the game is running already (%s is held): this start ends\n", file.string().c_str());
        std::fflush(stderr);
        ExitProcess(0);
    }
}
