// The PC settings file (docs/QOL.md, section 1). settings.ini sits in the folder that holds the game folder (beside
// Packs/; MKSM_SETTINGS=<file> names another). It is read when the program starts, before main(): each setting whose
// value differs from its default sets the environment variable the port already reads (MKSM_ASPECT, PS2X_GS_SSAA...),
// unless that variable is set already, so the environment still wins for tests and the code that reads the options
// is unchanged. The settings menu changes values and writes the file again (save()). The generic part (the file's
// format, reading, the environment's precedence, save) is ps2x-toolkit's runtime/ps2_settings.h; what is
// left here is MKSM's: where the file is, Classic mode, the texture pack, the keys.
#include "settings_file.h"
#include "settings_ini.h"
#include "runtime/ps2_settings.h"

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
        std::filesystem::path g_path; // the file's folder is the data folder (the runtime's ps2_settings has the rest)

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
                    return ps2_settings::overriddenByEnvironment(setting.key);
            return std::getenv(variable) != nullptr;
        }

        // Classic mode (game.classic, MKSM_CLASSIC=1): the game as it was made, none of the port's enhancements: its
        // menus and text, the HD textures, Scorpion's lines, the hook menu; each left as it is when its own variable is
        // set outside settings.ini. The picture is always 4:3 (the file's and the environment's aspect too, and F4 does
        // not change it), drawn by paraLLEl-GS (applyRenderer); the resolution and the window's settings stay as chosen.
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
                                                       {"MKSM_HOOK", "0"}, {"PS2X_LOAD_TURBO", "0"},
                                                       {"PS2X_MENU_MOUSE", "0"}, {"MKSM_CINEMATIC_BARS", "1"},
                                                       {"MKSM_CAMERA_HOLD", "0"}, {"MKSM_CAMERA_SPEED", "1"},
                                                       {"MKSM_CAMERA_SMOOTHING", "0"}, {"MKSM_FULL_SCENERY", "0"},
                                                       {"MKSM_DIFFICULTIES", "0"}, {"MKSM_SURVIVAL", "0"},
                                                       {"MKSM_PHOTO_MODE", "0"}, {"MKSM_SUBTITLES", "off"}};
            for (const auto &setting : kOriginal)
                if (!setOutsideFile(setting[0]))
                    _putenv_s(setting[0], setting[1]);
            // one language for the words and the voices, as on the console: the voices follow a disc language
            if (!setOutsideFile("MKSM_VOICE_LANGUAGE"))
            {
                const char *language = std::getenv("MKSM_LANGUAGE");
                const bool disc = language && (std::strcmp(language, "en") == 0 || std::strcmp(language, "fr") == 0 ||
                                               std::strcmp(language, "it") == 0 || std::strcmp(language, "de") == 0 ||
                                               std::strcmp(language, "es") == 0);
                _putenv_s("MKSM_VOICE_LANGUAGE", disc ? language : "en");
            }
            _putenv_s("MKSM_ASPECT", "4:3");
            std::fprintf(stderr, "[mksm] settings: Classic mode, the game as it was made (4:3, no PC enhancements)\n");
        }

        // The renderer follows the mode, not a setting (the user, 2026-12-19): the native renderer in normal play,
        // paraLLEl-GS in Classic mode. settings.ini's display.renderer (an older launcher's row) is ignored; the
        // environment's PS2X_GS_BACKEND still decides, for tests.
        void applyRenderer()
        {
            if (setOutsideFile("PS2X_GS_BACKEND"))
                return;
            const char *classic = std::getenv("MKSM_CLASSIC");
            const char *backend = classic && *classic == '1' ? "parallel" : "native";
            _putenv_s("PS2X_GS_BACKEND", backend);
            std::fprintf(stderr, "[mksm] settings: the %s renderer\n", backend);
        }

        // The prompt icons (Input Prompts, CC0) are painted over the game's textures by the GS backend's texture overlays
        // (patches/0101), which it turns on as it starts: wanted unless MKSM_PROMPT_ICONS=0 (Classic mode sets it).
        void wantPromptIcons()
        {
            const char *icons = std::getenv("MKSM_PROMPT_ICONS");
            if (!(icons && std::strcmp(icons, "0") == 0) && !std::getenv("PS2X_TEXTURE_OVERLAYS"))
                _putenv_s("PS2X_TEXTURE_OVERLAYS", "1");
        }

        // The faster loads (game.load_turbo, patches/0127) are on by default: the runtime's PS2X_LOAD_TURBO is off unless
        // set, and the file only sets the values that differ from the defaults, so the default is set here, after the file
        // and Classic mode (which sets 0).
        void wantLoadTurbo()
        {
            if (!std::getenv("PS2X_LOAD_TURBO"))
                _putenv_s("PS2X_LOAD_TURBO", "1");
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

        bool g_hookFromEnvironment = false; // MKSM_HOOK set before the file was read

        // The hook menu (mods.mksmhook, MKSM_HOOK=1): L3 opens it; H presses L3 too, for the keyboard (the left stick's
        // button has no row on the Controls page: the game does not use it; no function key: those are for debugging)
        void hookMenuKey()
        {
            // a secret set up in the launcher only: the file's switch counts once the launcher has unlocked it (its
            // code entered); MKSM_HOOK=1 in the environment still turns it on (test runs). Neither line is in the
            // file while at its default (hidden settings).
            if (!g_hookFromEnvironment && ps2_settings::value("launcher.hook_unlocked") != "1")
                _putenv_s("MKSM_HOOK", "0");
            const char *hook = std::getenv("MKSM_HOOK");
            if (hook && std::strcmp(hook, "1") == 0 && !std::getenv("PS2X_PAD_L3"))
                _putenv_s("PS2X_PAD_L3", "H PAD_L3");
        }

        // An HD texture pack (PCSX2's format) in Packs/replacements beside the settings file (the launcher unpacks the
        // pack's zips there): the GS backend opens it (PS2X_HD_TEXTURES). display.textures, set in the launcher only, is
        // read as the game starts: with classic the pack is not opened at all (nothing loaded, matched or kept).
        void findTexturePack()
        {
            if (const char *named = std::getenv("PS2X_HD_TEXTURES"); named && *named)
                return;
            // Classic is the default (the user, 2026-12-19): only hd, set in settings.ini or the environment, opens it
            if (const char *textures = std::getenv("MKSM_TEXTURES"); !textures || std::strcmp(textures, "hd") != 0)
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
            g_hookFromEnvironment = std::getenv("MKSM_HOOK") != nullptr;
            reserveEscape();
            // the file, the environment's precedence and the variables set from it: the runtime's (patches/0117)
            const ps2_settings::LoadResult result = ps2_settings::load(kTable, g_path);
            // controllers only by default, set after the file so that its value wins (the user, 2026-12-18;
            // controls.input_devices, the launcher's "Input devices"); the toolkit's own default reads every device
            if (!std::getenv("PS2X_INPUT_DEVICES"))
                _putenv_s("PS2X_INPUT_DEVICES", "controllers");
            if (!result.fileFound)
            {
                applyClassicMode(); // no file yet: every setting at its default (MKSM_CLASSIC may still be set)
                applyRenderer();
                findTexturePack();
                wantPromptIcons();
                wantLoadTurbo();
                hookMenuKey();
                return;
            }
            for (const std::string &key : result.unknown)
                std::fprintf(stderr, "[mksm] settings: unknown setting %s, skipped\n", key.c_str());
            std::fprintf(stderr, "[mksm] settings: %s (%u changed from their defaults)\n", g_path.string().c_str(),
                         result.applied);
            applyClassicMode();
            applyRenderer(); // after Classic mode: the mode decides
            findTexturePack(); // after the file and Classic mode: display.textures decides
            wantPromptIcons();
            wantLoadTurbo();
            hookMenuKey();
        }

        // The test tools that moved into the runtime keep their old names: an old value is copied to the new name
        // when only the old one is set (PS2X_PAD_SCRIPT and PS2X_HOST_PAD, patches/0116; the diagnostics of patches/0026, 0041, 0044, 0085)
        void aliasEnvironment()
        {
            static const char *const kAliases[][2] = {{"MKSM_PAD_SCRIPT", "PS2X_PAD_SCRIPT"},
                                                      {"MKSM_HOST_PAD", "PS2X_HOST_PAD"},
                                                      {"MKSM_DEBUG_KEYS", "PS2X_DEBUG_KEYS"},
                                                      {"MKSM_CRASH_TRACE", "PS2X_CRASH_TRACE"},
                                                      {"MKSM_TRACE_LIBSD", "PS2X_TRACE_LIBSD"},
                                                      {"MKSM_TRACE_AUDIO", "PS2X_TRACE_AUDIO"},
                                                      {"MKSM_AUDIO_WAV", "PS2X_AUDIO_WAV"},
                                                      {"MKSM_TRACE_SPU2_VOICES", "PS2X_TRACE_SPU2_VOICES"},
                                                      // the bring-up diagnostics (patches/0124, runtime/ps2_bringup_trace.h)
                                                      {"MKSM_TRACE_CALLS", "PS2X_TRACE_CALLS"},
                                                      {"MKSM_TRACE_STRINGS", "PS2X_TRACE_STRINGS"},
                                                      {"MKSM_TRACE_SUMMARY", "PS2X_TRACE_SUMMARY"},
                                                      {"MKSM_TRACE_WATCH", "PS2X_TRACE_WATCH"},
                                                      {"MKSM_PROFILE", "PS2X_PROFILE"},
                                                      {"MKSM_PROFILE_THREAD", "PS2X_PROFILE_THREAD"},
                                                      {"MKSM_DEINTERLACE", "PS2X_DEINTERLACE"},
                                                      // the VU translation (patches/0125, ps2xVuTranslator/glue)
                                                      {"MKSM_VU1", "PS2X_VU1"},
                                                      {"MKSM_VU1_DUMP", "PS2X_VU1_DUMP"},
                                                      {"MKSM_VU1_STATS", "PS2X_VU1_STATS"},
                                                      {"MKSM_VU0", "PS2X_VU0"},
                                                      {"MKSM_VU0_STATS", "PS2X_VU0_STATS"},
                                                      {"MKSM_VU0_IMAGE_DIR", "PS2X_VU0_IMAGE_DIR"}};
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

    std::string value(const std::string &key) { return ps2_settings::value(key); }

    bool setValue(const std::string &key, const std::string &value) { return ps2_settings::setValue(key, value); }

    std::string defaultValue(const std::string &key)
    {
        const Setting *setting = ps2_settings::findSetting(kTable, key);
        return setting ? setting->defaultValue : std::string();
    }

    bool overriddenByEnvironment(const std::string &key) { return ps2_settings::overriddenByEnvironment(key); }

    bool save() { return ps2_settings::save(); }
}
