// The crash log: when the game crashes, logs\crash.txt says what and where (the exception, the module and offset of
// the address, the thread, the stack as module+offset, with names where a PDB is beside the program), the same text goes
// to the game's output (logs\game.log when the launcher started it), and logs\crash.dmp keeps a small minidump (the
// threads, their stacks and registers, no full memory). The launcher sees crash.txt and offers a support report
// (launcher/src/support_report.cpp), redacted, for the player to attach to an issue; nothing is sent anywhere. Both
// files are removed at the next start. An abort() (std::terminate too) is logged the same way. MKSM_CRASH_LOG=0 turns
// it off. Installed by the settings loader (z_settings.cpp), before main(). The idea from OpenShao's support reports,
// in our own code.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// without the GDI and USER parts, whose names clash with raylib's in the files of the same unity batch
#ifndef NOGDI
#define NOGDI
#endif
#ifndef NOUSER
#define NOUSER
#endif
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

namespace mksm_crash
{
    namespace
    {
        std::wstring g_text;
        std::wstring g_dump;
        LPTOP_LEVEL_EXCEPTION_FILTER g_previous = nullptr;
        volatile LONG g_entered = 0;

        const char *codeName(DWORD code)
        {
            switch (code)
            {
            case EXCEPTION_ACCESS_VIOLATION: return "access violation";
            case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
            case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
            case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer division by zero";
            case EXCEPTION_PRIV_INSTRUCTION: return "privileged instruction";
            case EXCEPTION_IN_PAGE_ERROR: return "in-page error";
            case EXCEPTION_BREAKPOINT: return "breakpoint";
            case EXCEPTION_DATATYPE_MISALIGNMENT: return "misaligned data";
            case 0xC0000409: return "stack buffer overrun or fail fast";
            case 0xE06D7363: return "C++ exception not caught";
            default: return "exception";
            }
        }

        // "module+0xoffset" (the module's file name only, never its folder)
        std::string where(DWORD64 address)
        {
            HMODULE module = nullptr;
            char text[MAX_PATH + 64];
            if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCWSTR>(static_cast<uintptr_t>(address)), &module) &&
                module)
            {
                wchar_t path[MAX_PATH] = {};
                GetModuleFileNameW(module, path, MAX_PATH);
                const std::wstring file = std::filesystem::path(path).filename().wstring();
                char name[MAX_PATH] = {};
                WideCharToMultiByte(CP_UTF8, 0, file.c_str(), -1, name, sizeof name, nullptr, nullptr);
                std::snprintf(text, sizeof text, "%s+0x%llX", name,
                              static_cast<unsigned long long>(address - reinterpret_cast<uintptr_t>(module)));
            }
            else
                std::snprintf(text, sizeof text, "0x%llX", static_cast<unsigned long long>(address));
            std::string out = text;
            alignas(SYMBOL_INFO) char storage[sizeof(SYMBOL_INFO) + 256] = {};
            SYMBOL_INFO *symbol = reinterpret_cast<SYMBOL_INFO *>(storage);
            symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
            symbol->MaxNameLen = 255;
            DWORD64 displacement = 0;
            if (SymFromAddr(GetCurrentProcess(), address, &displacement, symbol))
            {
                std::snprintf(text, sizeof text, " (%s+0x%llX)", symbol->Name, static_cast<unsigned long long>(displacement));
                out += text;
            }
            return out;
        }

        std::string threadName()
        {
            using GetDescription = HRESULT(WINAPI *)(HANDLE, PWSTR *);
            const auto get = reinterpret_cast<GetDescription>(
                GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription"));
            std::string name;
            PWSTR description = nullptr;
            if (get && SUCCEEDED(get(GetCurrentThread(), &description)) && description)
            {
                char text[256] = {};
                WideCharToMultiByte(CP_UTF8, 0, description, -1, text, sizeof text, nullptr, nullptr);
                name = text;
                LocalFree(description);
            }
            return name.empty() ? "unnamed" : name;
        }

        std::string stack(const CONTEXT &original)
        {
            std::string out;
            CONTEXT context = original;
            STACKFRAME64 frame = {};
            frame.AddrPC.Offset = context.Rip;
            frame.AddrPC.Mode = AddrModeFlat;
            frame.AddrFrame.Offset = context.Rbp;
            frame.AddrFrame.Mode = AddrModeFlat;
            frame.AddrStack.Offset = context.Rsp;
            frame.AddrStack.Mode = AddrModeFlat;
            for (int i = 0; i < 48; ++i)
            {
                if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(), GetCurrentThread(), &frame, &context, nullptr,
                                 SymFunctionTableAccess64, SymGetModuleBase64, nullptr) ||
                    frame.AddrPC.Offset == 0)
                    break;
                char line[32];
                std::snprintf(line, sizeof line, "  #%02d ", i);
                out += line + where(frame.AddrPC.Offset) + "\n";
            }
            return out;
        }

        void writeFile(const std::wstring &path, const std::string &text)
        {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE)
                return;
            DWORD written = 0;
            WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
            CloseHandle(file);
        }

        void writeDump(EXCEPTION_POINTERS *pointers)
        {
            HANDLE file = CreateFileW(g_dump.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE)
                return;
            MINIDUMP_EXCEPTION_INFORMATION info = {};
            info.ThreadId = GetCurrentThreadId();
            info.ExceptionPointers = pointers;
            info.ClientPointers = FALSE;
            const auto type = static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpFilterModulePaths);
            MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, type, pointers ? &info : nullptr, nullptr, nullptr);
            CloseHandle(file);
        }

        void report(const char *what, EXCEPTION_POINTERS *pointers, const CONTEXT &context)
        {
            SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS);
            SymInitialize(GetCurrentProcess(), nullptr, TRUE);
            std::string text = "WuShi Recomp crash\n";
            text += std::string("what: ") + what + "\n";
            text += "where: " + where(context.Rip) + "\n";
            text += "thread: " + threadName() + "\n";
            if (pointers && pointers->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
                pointers->ExceptionRecord->NumberParameters >= 2)
            {
                char line[96];
                const ULONG_PTR kind = pointers->ExceptionRecord->ExceptionInformation[0];
                std::snprintf(line, sizeof line, "access: %s 0x%llX\n", kind == 0 ? "reading" : kind == 1 ? "writing" : "running",
                              static_cast<unsigned long long>(pointers->ExceptionRecord->ExceptionInformation[1]));
                text += line;
            }
            text += "stack:\n" + stack(context);
            writeFile(g_text, text);
            std::fprintf(stderr, "[mksm-crash] %s", text.c_str());
            std::fflush(stderr);
            writeDump(pointers);
        }

        LONG WINAPI onException(EXCEPTION_POINTERS *pointers)
        {
            if (InterlockedExchange(&g_entered, 1) == 0)
            {
                char what[96];
                const DWORD code = pointers->ExceptionRecord->ExceptionCode;
                std::snprintf(what, sizeof what, "%s (0x%08lX)", codeName(code), static_cast<unsigned long>(code));
                report(what, pointers, *pointers->ContextRecord);
            }
            return g_previous ? g_previous(pointers) : EXCEPTION_CONTINUE_SEARCH;
        }

        void onAbort(int)
        {
            if (InterlockedExchange(&g_entered, 1) == 0)
            {
                CONTEXT context = {};
                RtlCaptureContext(&context);
                report("abort (std::terminate, a failed check or abort())", nullptr, context);
            }
            std::_Exit(3);
        }
    }

    void install(const std::filesystem::path &root)
    {
        if (const char *v = std::getenv("MKSM_CRASH_LOG"); v && std::strcmp(v, "0") == 0)
            return;
        std::error_code error;
        const std::filesystem::path logs = root / "logs";
        std::filesystem::create_directories(logs, error);
        g_text = (logs / "crash.txt").wstring();
        g_dump = (logs / "crash.dmp").wstring();
        std::filesystem::remove(logs / "crash.txt", error); // the last run's, seen by the launcher already
        std::filesystem::remove(logs / "crash.dmp", error);
        std::filesystem::remove(logs / "crash-seen.txt", error); // the launcher's copy of it, once answered
        g_previous = SetUnhandledExceptionFilter(onException);
        std::signal(SIGABRT, onAbort);
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    }
}
