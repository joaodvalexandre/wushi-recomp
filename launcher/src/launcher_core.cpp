#include "launcher_core.h"

#include "settings_ini.h"
#include "cd_disc_map.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <cstdlib>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace launcher
{
    namespace
    {
        bool isFile(const std::filesystem::path &path)
        {
            std::error_code error;
            return std::filesystem::is_regular_file(path, error);
        }

        bool readFile(const std::filesystem::path &path, std::string &content)
        {
#ifdef _WIN32
            FILE *file = _wfopen(path.wstring().c_str(), L"rb");
#else
            FILE *file = std::fopen(path.string().c_str(), "rb");
#endif
            if (!file)
                return false;
            content.clear();
            char buffer[4096];
            for (size_t n; (n = std::fread(buffer, 1, sizeof(buffer), file)) > 0;)
                content.append(buffer, n);
            std::fclose(file);
            return true;
        }

        const char *environmentOf(const std::string &key)
        {
            const mksm_settings::Setting *setting = mksm_settings::findSetting(key);
            return setting && *setting->environment ? std::getenv(setting->environment) : nullptr;
        }
    }

    std::filesystem::path findRunner(const std::filesystem::path &root, const std::filesystem::path &launcherFolder)
    {
        // a release keeps the game's program and its DLLs in bin\ (since v0.1.1; v0.1.0 had them beside the launcher)
        const std::filesystem::path candidates[] = {
            launcherFolder / "bin" / "ps2EntryRunner.exe",
            root / "bin" / "ps2EntryRunner.exe",
            launcherFolder / "ps2EntryRunner.exe",
            root / "ps2EntryRunner.exe",
            root / "ps2x-toolkit" / "out" / "build-quick" / "ps2xRuntime" / "ps2EntryRunner.exe",
            root / "ps2x-toolkit" / "out" / "build-release" / "ps2xRuntime" / "ps2EntryRunner.exe",
        };
        for (const std::filesystem::path &candidate : candidates)
            if (isFile(candidate))
                return candidate;
        return {};
    }

    Paths findPaths(const std::filesystem::path &launcherFolder)
    {
        Paths paths;
        if (const char *named = std::getenv(kProfile.rootEnvironment); named && *named)
            paths.root = std::filesystem::path(named);
        else
        {
            // a release keeps everything beside the launcher; in the repository the launcher is built under
            // ps2x-toolkit\out, so the folder is found up the tree (it holds game\ or the build scripts)
            for (std::filesystem::path at = launcherFolder; !at.empty(); at = at.parent_path())
            {
                if (isFile(at / "ps2EntryRunner.exe") || isFile(at / "game" / "SYSTEM.CNF") || isFile(at / "scripts" / "build.cmd"))
                {
                    paths.root = at;
                    break;
                }
                if (at == at.parent_path())
                    break;
            }
            if (paths.root.empty())
                paths.root = launcherFolder;
        }
        paths.game = paths.root / "game";
        if (const char *named = std::getenv(kProfile.settingsEnvironment); named && *named)
            paths.settings = std::filesystem::path(named);
        else
            paths.settings = paths.root / "settings.ini";
        paths.runner = findRunner(paths.root, launcherFolder);
        return paths;
    }

    bool gameInstalled(const std::filesystem::path &game, std::string *why)
    {
        std::string systemCnf;
        if (!readFile(game / "SYSTEM.CNF", systemCnf))
        {
            if (why)
                *why = "The game files are not installed yet.";
            return false;
        }
        const std::string boot = iso9660::bootExecutable(systemCnf);
        if (boot != kGameElf)
        {
            if (why)
                *why = "The game folder holds another disc (" + (boot.empty() ? std::string("unknown") : boot) +
                       "); this port runs " + std::string(kProfile.discDescription) + ".";
            return false;
        }
        if (!isFile(game / kGameElf))
        {
            if (why)
                *why = "The game folder is incomplete (no " + std::string(kGameElf) + ").";
            return false;
        }
        return true;
    }

    void Settings::load(const std::filesystem::path &file)
    {
        m_file = file;
        m_values.clear();
        std::string content;
        if (readFile(file, content))
            m_values = mksm_settings::parseText(content).values;
    }

    bool Settings::save()
    {
        const std::string text = mksm_settings::renderText(m_values);
        std::filesystem::path temporary = m_file;
        temporary += ".tmp";
#ifdef _WIN32
        FILE *file = _wfopen(temporary.wstring().c_str(), L"wb");
#else
        FILE *file = std::fopen(temporary.string().c_str(), "wb");
#endif
        if (!file)
            return false;
        const bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();
        const bool closed = std::fclose(file) == 0;
        std::error_code error;
        if (written && closed)
            std::filesystem::rename(temporary, m_file, error);
        if (!written || !closed || error)
        {
            std::filesystem::remove(temporary, error);
            return false;
        }
        return true;
    }

    std::string Settings::get(const std::string &key) const
    {
        const mksm_settings::Setting *setting = mksm_settings::findSetting(key);
        if (!setting)
            return {};
        if (const char *environment = environmentOf(key))
            return environment;
        return mksm_settings::valueOr(m_values, *setting);
    }

    void Settings::set(const std::string &key, const std::string &value)
    {
        if (mksm_settings::findSetting(key))
            m_values[key] = value;
    }

    bool Settings::fromEnvironment(const std::string &key) const { return environmentOf(key) != nullptr; }

    Installer::~Installer()
    {
        m_progress.cancel = true;
        if (m_thread.joinable())
            m_thread.join();
    }

    void Installer::reset()
    {
        if (m_thread.joinable())
            m_thread.join();
        m_state = State::Idle;
        m_progress.cancel = false;
        m_progress.done = 0;
        m_progress.total = 0;
    }

    double Installer::fraction() const
    {
        const uint64_t total = m_progress.total;
        return total ? static_cast<double>(m_progress.done) / static_cast<double>(total) : 0.0;
    }

    std::string Installer::message() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_message;
    }

    bool Installer::start(const std::filesystem::path &iso, const std::filesystem::path &game, std::string &error)
    {
        if (m_state == State::Running)
        {
            error = "An install is running already.";
            return false;
        }
        reset();
        auto image = std::make_shared<iso9660::Image>();
        if (!image->open(iso))
        {
            error = "This is not a disc image the launcher can read: " + image->error() + ".";
            return false;
        }
        std::string systemCnf;
        const iso9660::Entry *cnf = image->find("SYSTEM.CNF");
        if (!cnf || !image->read(*cnf, systemCnf))
        {
            error = "This disc image has no SYSTEM.CNF: it is not a PS2 game disc.";
            return false;
        }
        const std::string boot = iso9660::bootExecutable(systemCnf);
        if (boot != kGameElf)
        {
            error = "This is another disc (" + (boot.empty() ? std::string("unknown") : boot) +
                    "). The port needs " + std::string(kProfile.discDescription) + ".";
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_message = "Copying the game files...";
        }
        m_state = State::Running;
        m_thread = std::thread([this, image, game]() {
            std::string failure;
            bool ok = iso9660::extractAll(*image, game, m_progress, failure);
            if (ok) // the map of the disc, so that the game needs no image (the image may then be deleted)
                ok = writeDiscMap(*image, game, failure) && discMapVerified(game, &failure);
            std::lock_guard<std::mutex> lock(m_mutex);
            m_message = ok ? "The game is installed." : "The install stopped: " + failure + ".";
            m_state = ok ? State::Done : State::Failed;
        });
        return true;
    }

    bool writeDiscMap(const iso9660::Image &image, const std::filesystem::path &game, std::string &error)
    {
        std::vector<PS2DiscMap::FileOnDisc> files;
        for (const iso9660::Entry &e : image.entries())
            if (!e.directory)
                files.push_back({e.path, static_cast<uint32_t>(e.offset / PS2DiscMap::kSector), e.size});
        const std::filesystem::path mapFile = PS2DiscMap::Map::pathFor(game);
        const std::filesystem::path sectorsFile = PS2DiscMap::Map::sectorsFor(game);
        PS2DiscMap::Map map;
        {
            std::ofstream blob(sectorsFile.string() + ".part", std::ios::binary | std::ios::trunc);
            const bool built = blob && PS2DiscMap::build(files, image.sectors(), [&](uint32_t lbn, uint8_t *out) {
                return image.read(uint64_t(lbn) * PS2DiscMap::kSector, out, PS2DiscMap::kSector);
            }, map, blob);
            blob.close();
            if (!built || !blob)
            {
                error = "the disc's map could not be written";
                return false;
            }
            std::ofstream out(mapFile.string() + ".part", std::ios::binary | std::ios::trunc);
            map.write(out);
            out.close();
            if (!out)
            {
                error = "the disc's map could not be written";
                return false;
            }
        }
        std::error_code code;
        std::filesystem::rename(sectorsFile.string() + ".part", sectorsFile, code);
        if (!code)
            std::filesystem::rename(mapFile.string() + ".part", mapFile, code);
        if (code)
        {
            error = "the disc's map could not be written";
            return false;
        }
        return true;
    }

    bool discMapVerified(const std::filesystem::path &game, std::string *why)
    {
        auto fail = [&](const std::string &reason) {
            if (why)
                *why = reason;
            return false;
        };
        std::ifstream in(PS2DiscMap::Map::pathFor(game));
        PS2DiscMap::Map map;
        if (!in || !map.read(in))
            return fail("the disc's map is missing");
        std::error_code code;
        uint64_t stored = 0;
        for (const PS2DiscMap::Range &r : map.ranges)
        {
            if (r.kind == PS2DiscMap::Range::Stored)
                stored = std::max<uint64_t>(stored, r.blobSector + r.sectors);
            if (r.kind != PS2DiscMap::Range::File)
                continue;
            const uint64_t size = std::filesystem::file_size(game / std::filesystem::u8path(r.path), code);
            if (code || size != r.bytes)
                return fail("the file " + r.path + " is missing or has another size");
        }
        const uint64_t blob = std::filesystem::file_size(PS2DiscMap::Map::sectorsFor(game), code);
        if (stored && (code || blob < stored * PS2DiscMap::kSector))
            return fail("the disc's stored sectors are missing");
        return true;
    }

    bool startGame(const Paths &paths, std::string &error, bool wait)
    {
        if (paths.runner.empty())
        {
            error = "The game's program (ps2EntryRunner.exe) was not found beside the launcher.";
            return false;
        }
        std::string why;
        if (!gameInstalled(paths.game, &why))
        {
            error = why;
            return false;
        }
#ifdef _WIN32
        const std::wstring runner = paths.runner.wstring();
        std::wstring command = L"\"" + runner + L"\" \"" + (paths.game / kGameElf).wstring() + L"\"";
        if (paths.settings != paths.root / "settings.ini")
            SetEnvironmentVariableW(std::wstring(kProfile.settingsEnvironment, kProfile.settingsEnvironment + std::strlen(kProfile.settingsEnvironment)).c_str(),
                                    paths.settings.wstring().c_str());
        // the game's console output goes to logs\game.log (for bug reports), without a console window
        std::error_code code;
        std::filesystem::create_directories(paths.root / "logs", code);
        SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
        HANDLE log = CreateFileW((paths.root / "logs" / "game.log").wstring().c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit,
                                 CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        if (log != INVALID_HANDLE_VALUE)
        {
            startup.dwFlags = STARTF_USESTDHANDLES;
            startup.hStdInput = nullptr;
            startup.hStdOutput = log;
            startup.hStdError = log;
        }
        PROCESS_INFORMATION process{};
        const std::wstring folder = paths.runner.parent_path().wstring();
        const BOOL started = CreateProcessW(runner.c_str(), command.data(), nullptr, nullptr, log != INVALID_HANDLE_VALUE,
                                            CREATE_NO_WINDOW, nullptr, folder.c_str(), &startup, &process);
        const DWORD failure = GetLastError();
        if (log != INVALID_HANDLE_VALUE)
            CloseHandle(log);
        if (!started)
        {
            error = "The game could not be started (Windows error " + std::to_string(failure) + ").";
            return false;
        }
        CloseHandle(process.hThread);
        if (wait)
            WaitForSingleObject(process.hProcess, INFINITE);
        CloseHandle(process.hProcess);
        return true;
#else
        (void)wait;
        error = "Starting the game is only written for Windows.";
        return false;
#endif
    }
}
