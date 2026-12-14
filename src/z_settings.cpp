// The PC settings file (docs/QOL.md, section 1). settings.ini sits in the folder that holds the game folder (beside
// Packs/; MKSM_SETTINGS=<file> names another). It is read when the program starts, before main(): each setting whose
// value differs from its default sets the environment variable the port already reads (MKSM_ASPECT, PS2X_GS_SSAA...),
// unless that variable is set already, so the environment still wins for tests and the code that reads the options
// is unchanged. The settings menu changes values and writes the file again (save()).
#include "settings_file.h"
#include "settings_ini.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <map>
#include <string>
#include <system_error>
#include <vector>

namespace mksm_instance
{
    void hold(const std::filesystem::path &root); // z_single_instance.cpp
}

namespace mksm_crash
{
    void install(const std::filesystem::path &root); // z_crash.cpp
}

namespace mksm_settings
{
    namespace
    {
        std::filesystem::path g_path;
        std::map<std::string, std::string> g_values;   // from the file or changed since
        std::map<std::string, bool> g_fromEnvironment; // the variable was set before start

        std::filesystem::path findPath()
        {
            if (const char *named = std::getenv("MKSM_SETTINGS"); named && *named)
                return std::filesystem::path(named);
            // The runner's first argument is the game's ELF, in the game folder.
            std::filesystem::path elf;
            if (__wargv && __argc > 1 && __wargv[1])
                elf = std::filesystem::path(__wargv[1]);
            else if (__argv && __argc > 1 && __argv[1])
                elf = std::filesystem::path(__argv[1]);
            if (elf.empty())
                return std::filesystem::path("settings.ini");
            std::error_code error;
            const std::filesystem::path game = std::filesystem::absolute(elf, error).parent_path();
            return game.parent_path() / "settings.ini";
        }

        // whether a variable was set outside settings.ini (the environment wins over the file)
        bool setOutsideFile(const char *variable)
        {
            for (const Setting &setting : kSettings)
                if (std::strcmp(setting.environment, variable) == 0)
                    return g_fromEnvironment[setting.key];
            return std::getenv(variable) != nullptr;
        }

        // Classic mode (game.classic, MKSM_CLASSIC=1): the game as it was made, none of the port's enhancements: its
        // menus and text, the HD textures, Scorpion's lines, the hook menu; each left as it is when its own variable is
        // set outside settings.ini. The picture is always 4:3 (the file's and the environment's aspect too, and F4 does
        // not change it); the resolution, the renderer and the window's settings stay as chosen.
        void applyClassicMode()
        {
            const char *classic = std::getenv("MKSM_CLASSIC");
            if (!classic || *classic != '1')
                return;
            static const char *const kOriginal[][2] = {{"MKSM_PC_TEXT", "0"},    {"MKSM_CONTINUE", "0"},
                                                       {"MKSM_FONT_LABELS", "0"}, {"MKSM_PC_OPTIONS", "0"},
                                                       {"MKSM_BOOT_MESSAGES", "1"},
                                                       {"MKSM_PROMPTS", "playstation"}, {"MKSM_PROMPT_ICONS", "0"},
                                                       {"MKSM_SCORPION_UNFILTERED", "0"}, {"MKSM_TEXTURES", "classic"},
                                                       {"MKSM_HOOK", "0"}};
            for (const auto &setting : kOriginal)
                if (!setOutsideFile(setting[0]))
                    _putenv_s(setting[0], setting[1]);
            _putenv_s("MKSM_ASPECT", "4:3");
            std::fprintf(stderr, "[mksm] settings: Classic mode, the game as it was made (4:3, no PC enhancements)\n");
        }

        // The prompt icons (Input Prompts, CC0) are painted over the game's textures by the GS backend's texture overlays
        // (patches/0101), which it turns on as it starts: wanted unless MKSM_PROMPT_ICONS=0 (Classic mode sets it).
        void wantPromptIcons()
        {
            const char *icons = std::getenv("MKSM_PROMPT_ICONS");
            if (!(icons && std::strcmp(icons, "0") == 0) && !std::getenv("PS2X_TEXTURE_OVERLAYS"))
                _putenv_s("PS2X_TEXTURE_OVERLAYS", "1");
        }

        // Esc is not a binding's (patches/0099): it opens the pause menu in play (Select) and goes back in menus
        // (Triangle, the pause menu's Exit and the front end's Back), in every mode; the window has no exit key
        void reserveEscape()
        {
            if (!std::getenv("PS2X_PAD_ESCAPE"))
                _putenv_s("PS2X_PAD_ESCAPE", "select");
            if (!std::getenv("PS2X_PAD_MENU_ESCAPE"))
                _putenv_s("PS2X_PAD_MENU_ESCAPE", "triangle");
        }

        // The hook menu (mods.mksmhook, MKSM_HOOK=1): L3 opens it; F7 presses L3 too, for the keyboard
        // (the left stick's button has no row on the Controls page: the game does not use it)
        void hookMenuKey()
        {
            const char *hook = std::getenv("MKSM_HOOK");
            if (hook && std::strcmp(hook, "1") == 0 && !std::getenv("PS2X_PAD_L3"))
                _putenv_s("PS2X_PAD_L3", "F7 PAD_L3");
        }

        // An HD texture pack (PCSX2's format) in Packs/replacements beside the settings file (the launcher unpacks the
        // pack's zips there): the GS backend opens it (PS2X_HD_TEXTURES). display.textures, set in the launcher only, is
        // read as the game starts: with classic the pack is not opened at all (nothing loaded, matched or kept).
        void findTexturePack()
        {
            if (const char *named = std::getenv("PS2X_HD_TEXTURES"); named && *named)
                return;
            if (const char *textures = std::getenv("MKSM_TEXTURES"); textures && std::strcmp(textures, "classic") == 0)
            {
                std::fprintf(stderr, "[mksm] settings: textures Classic, the HD pack is not opened\n");
                return;
            }
            const std::filesystem::path folder = g_path.parent_path() / "Packs" / "replacements";
            std::error_code error;
            for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
            {
                std::wstring extension = it->path().extension().wstring();
                for (wchar_t &c : extension)
                    c = static_cast<wchar_t>(std::towlower(c));
                if (extension == L".png")
                {
                    _putenv_s("PS2X_HD_TEXTURES", folder.string().c_str());
                    std::fprintf(stderr, "[mksm] settings: HD texture pack in %s\n", folder.string().c_str());
                    return;
                }
            }
        }

        void load()
        {
            g_path = findPath();
            for (const Setting &setting : kSettings)
                g_fromEnvironment[setting.key] = *setting.environment && std::getenv(setting.environment) != nullptr;

            FILE *file = _wfopen(g_path.wstring().c_str(), L"rb");
            reserveEscape();
            if (!file)
            {
                applyClassicMode(); // no file yet: every setting at its default (MKSM_CLASSIC may still be set)
                findTexturePack();
                wantPromptIcons();
                hookMenuKey();
                return;
            }
            std::string content;
            char buffer[4096];
            for (size_t n; (n = std::fread(buffer, 1, sizeof(buffer), file)) > 0;)
                content.append(buffer, n);
            std::fclose(file);

            const Parsed parsed = parseText(content);
            for (const std::string &key : parsed.unknown)
                std::fprintf(stderr, "[mksm] settings: unknown setting %s, skipped\n", key.c_str());
            unsigned applied = 0;
            for (const auto &[key, value] : parsed.values)
            {
                g_values[key] = value;
                const Setting *setting = findSetting(key);
                if (*setting->environment && value != setting->defaultValue && !value.empty() && !g_fromEnvironment[key])
                {
                    _putenv_s(setting->environment, value.c_str());
                    ++applied;
                }
            }
            std::fprintf(stderr, "[mksm] settings: %s (%u changed from their defaults)\n", g_path.string().c_str(), applied);
            applyClassicMode();
            findTexturePack(); // after the file and Classic mode: display.textures decides
            wantPromptIcons();
            hookMenuKey();
        }

        // The test tools that moved into the runtime keep their old names: an old value is copied to the new name
        // when only the old one is set (PS2X_PAD_SCRIPT and PS2X_HOST_PAD, patches/0116; the diagnostics of patches/0026, 0041, 0044, 0085)
        void aliasEnvironment()
        {
            static const char *const kAliases[][2] = {{"MKSM_PAD_SCRIPT", "PS2X_PAD_SCRIPT"},
                                                      {"MKSM_HOST_PAD", "PS2X_HOST_PAD"},
                                                      {"MKSM_CRASH_TRACE", "PS2X_CRASH_TRACE"},
                                                      {"MKSM_TRACE_LIBSD", "PS2X_TRACE_LIBSD"},
                                                      {"MKSM_TRACE_AUDIO", "PS2X_TRACE_AUDIO"},
                                                      {"MKSM_AUDIO_WAV", "PS2X_AUDIO_WAV"},
                                                      {"MKSM_TRACE_SPU2_VOICES", "PS2X_TRACE_SPU2_VOICES"}};
            for (const auto &alias : kAliases)
            {
                const char *old = std::getenv(alias[0]);
                if (old && !std::getenv(alias[1]))
                    _putenv_s(alias[1], old);
            }
        }

        struct Loader
        {
            Loader()
            {
                load();
                aliasEnvironment();
                mksm_instance::hold(g_path.parent_path()); // one game at a time per data folder
                mksm_crash::install(g_path.parent_path());  // logs\crash.txt when it crashes
            }
        } g_loader; // before main(): the environment is ready before anything reads it
    }

    const std::filesystem::path &path() { return g_path; }

    std::string value(const std::string &key)
    {
        const Setting *setting = findSetting(key);
        if (!setting)
            return {};
        if (g_fromEnvironment[key])
            if (const char *environment = std::getenv(setting->environment))
                return environment;
        auto it = g_values.find(key);
        return it != g_values.end() && !it->second.empty() ? it->second : setting->defaultValue;
    }

    bool setValue(const std::string &key, const std::string &value)
    {
        if (!findSetting(key))
            return false;
        g_values[key] = value;
        return true;
    }

    bool overriddenByEnvironment(const std::string &key) { return g_fromEnvironment[key]; }

    bool save()
    {
        const std::string text = renderText(g_values);

        std::filesystem::path temporary = g_path;
        temporary += L".tmp";
        FILE *file = _wfopen(temporary.wstring().c_str(), L"wb");
        if (!file)
            return false;
        const bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();
        const bool closed = std::fclose(file) == 0;
        std::error_code error;
        if (!written || !closed)
        {
            std::filesystem::remove(temporary, error);
            return false;
        }
        std::filesystem::rename(temporary, g_path, error); // replaces the old file
        if (error)
        {
            std::filesystem::remove(temporary, error);
            return false;
        }
        return true;
    }
}
