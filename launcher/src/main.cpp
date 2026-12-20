// The Wu Shi Recomp launcher (docs/QOL.md, section 7): a banner with the logo and Play, tabs under it for the
// settings (settings.ini, shared with the game: src/settings_ini.h), the saves, the mods, updates, Steam and the
// game files (the first-run install from the player's disc image).
#include "hd_cache.h"
#include "issue_post.h"
#include "launcher_core.h"
#include "saves.h"
#include "steam_shortcuts.h"
#include "support_report.h"
#include "updates.h"
#include "win_dialogs.h"

#include "settings_ini.h"
#include "control_actions.h"
#include "code_entry.h"

#include "imgui.h"
#include "raylib.h"
#include "rlImGui.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <map>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <future>
#include <mutex>
#include <thread>
#include <string>
#include <system_error>
#include <vector>

namespace
{
    using launcher::Paths;
    using launcher::Settings;

    // the logo's colours (assets/LOGO.md)
    const ImVec4 kInk{0.082f, 0.082f, 0.090f, 1.0f};     // #151517
    const ImVec4 kPanel{0.115f, 0.112f, 0.125f, 1.0f};
    const ImVec4 kRed{0.573f, 0.114f, 0.114f, 1.0f};     // #921d1d
    const ImVec4 kRedHot{0.639f, 0.078f, 0.102f, 1.0f};  // #a3141a
    const ImVec4 kGold{0.839f, 0.635f, 0.263f, 1.0f};    // #d6a243
    const ImVec4 kText{0.925f, 0.902f, 0.855f, 1.0f};
    const ImVec4 kDim{0.62f, 0.60f, 0.57f, 1.0f};

    struct Fonts
    {
        ImFont *body = nullptr;
        ImFont *bold = nullptr;
        ImFont *title = nullptr; // Cinzel, the game's lettering
    } g_fonts;

    struct Choice
    {
        const char *value;
        const char *label;
    };

    struct App
    {
        Paths paths;
        Settings settings;
        launcher::Installer installer;
        Texture2D logo{};
        bool hasLogo = false;
        Texture2D backdrop{}; // a picture of the game from the HD pack in Packs (never shipped with the port)
        bool hasBackdrop = false;
        std::string status;      // the line at the foot of the window
        double statusTime = 0.0; // when it was set
        bool gameReady = false;
        std::string gameWhy;
        std::filesystem::path chosenImage;
        bool quit = false;
        std::vector<std::string> languages; // the disc's and the packs in Packs/lang
        std::vector<std::string> subtitles; // the packs in Packs/subtitles
        std::string startPage;              // --page <name>: the tab opened first
    } g_app;

    void setStatus(const std::string &text)
    {
        g_app.status = text;
        g_app.statusTime = GetTime();
    }

    void refreshGame()
    {
        g_app.gameReady = launcher::gameInstalled(g_app.paths.game, &g_app.gameWhy);
    }

    void saveSettings()
    {
        if (g_app.settings.save())
            setStatus("Saved to " + g_app.settings.file().filename().string() + ".");
        else
            setStatus("The settings could not be written to " + g_app.settings.file().string() + ".");
    }

    std::filesystem::path findAsset(const std::string &name)
    {
        const std::filesystem::path candidates[] = {
            launcher::launcherFolder() / "assets" / name,
            g_app.paths.root / "assets" / name,
            g_app.paths.root / "Packs" / name,
        };
        std::error_code error;
        for (const std::filesystem::path &candidate : candidates)
            if (std::filesystem::is_regular_file(candidate, error))
                return candidate;
        return {};
    }

    // The port's logo, built into the launcher (assets/logo-1024.png)
    Image logoImage()
    {
        static const std::string png = launcher::resourceBytes(L"LOGO");
        if (!png.empty())
            return LoadImageFromMemory(".png", reinterpret_cast<const unsigned char *>(png.data()), static_cast<int>(png.size()));
        const std::filesystem::path file = findAsset("logo-1024.png");
        return file.empty() ? Image{} : LoadImage(file.string().c_str());
    }

    void loadFonts()
    {
        ImGuiIO &io = ImGui::GetIO();
        const float scale = GetWindowScaleDPI().y > 0.0f ? GetWindowScaleDPI().y : 1.0f;
        auto load = [&](const std::filesystem::path &file, float size) -> ImFont * {
            std::error_code error;
            if (file.empty() || !std::filesystem::is_regular_file(file, error))
                return nullptr;
            ImFontConfig config;
            config.OversampleH = 2;
            return io.Fonts->AddFontFromFileTTF(file.string().c_str(), size * scale, &config);
        };
        g_fonts.body = load("C:/Windows/Fonts/segoeui.ttf", 18.0f);
        g_fonts.bold = load("C:/Windows/Fonts/seguisb.ttf", 18.0f);
        static const std::string cinzel = launcher::resourceBytes(L"CINZEL"); // built into the launcher
        if (!cinzel.empty())
        {
            ImFontConfig config;
            config.FontDataOwnedByAtlas = false;
            g_fonts.title = io.Fonts->AddFontFromMemoryTTF(const_cast<char *>(cinzel.data()), static_cast<int>(cinzel.size()), 40.0f * scale, &config);
        }
        else
            g_fonts.title = load(findAsset("fonts/Cinzel.ttf"), 40.0f);
        if (!g_fonts.body)
            g_fonts.body = io.Fonts->AddFontDefault();
        if (!g_fonts.bold)
            g_fonts.bold = g_fonts.body;
        if (!g_fonts.title)
            g_fonts.title = g_fonts.bold;
        io.FontDefault = g_fonts.body;
    }

    void applyStyle()
    {
        ImGuiStyle &style = ImGui::GetStyle();
        ImGui::StyleColorsDark(&style);
        style.WindowRounding = 0.0f;
        style.FrameRounding = 4.0f;
        style.GrabRounding = 4.0f;
        style.TabRounding = 4.0f;
        style.PopupRounding = 4.0f;
        style.FramePadding = ImVec2(10.0f, 5.0f);
        style.ItemSpacing = ImVec2(10.0f, 7.0f);
        style.WindowPadding = ImVec2(8.0f, 8.0f); // the dropdown lists and dialogs; the main window has none
        style.TabBarBorderSize = 2.0f;
        ImVec4 *c = style.Colors;
        c[ImGuiCol_Text] = kText;
        c[ImGuiCol_TextDisabled] = kDim;
        c[ImGuiCol_WindowBg] = kInk;
        c[ImGuiCol_ChildBg] = kPanel;
        c[ImGuiCol_PopupBg] = ImVec4(0.10f, 0.10f, 0.11f, 0.98f);
        c[ImGuiCol_Border] = ImVec4(0.25f, 0.22f, 0.20f, 1.0f);
        c[ImGuiCol_FrameBg] = ImVec4(0.17f, 0.16f, 0.18f, 1.0f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.24f, 0.20f, 0.20f, 1.0f);
        c[ImGuiCol_FrameBgActive] = ImVec4(0.30f, 0.20f, 0.20f, 1.0f);
        c[ImGuiCol_Button] = ImVec4(0.20f, 0.18f, 0.19f, 1.0f);
        c[ImGuiCol_ButtonHovered] = ImVec4(0.36f, 0.16f, 0.16f, 1.0f);
        c[ImGuiCol_ButtonActive] = kRed;
        c[ImGuiCol_Header] = ImVec4(0.36f, 0.16f, 0.16f, 1.0f);
        c[ImGuiCol_HeaderHovered] = ImVec4(0.45f, 0.17f, 0.17f, 1.0f);
        c[ImGuiCol_HeaderActive] = kRed;
        c[ImGuiCol_Tab] = ImVec4(0.13f, 0.125f, 0.14f, 1.0f);
        c[ImGuiCol_TabHovered] = ImVec4(0.45f, 0.17f, 0.17f, 1.0f);
        c[ImGuiCol_TabSelected] = kRed;
        c[ImGuiCol_TabSelectedOverline] = kGold;
        c[ImGuiCol_TabDimmed] = c[ImGuiCol_Tab];
        c[ImGuiCol_TabDimmedSelected] = kRed;
        c[ImGuiCol_CheckMark] = kGold;
        c[ImGuiCol_SliderGrab] = kGold;
        c[ImGuiCol_SliderGrabActive] = ImVec4(0.95f, 0.75f, 0.35f, 1.0f);
        c[ImGuiCol_PlotHistogram] = kRed;
        c[ImGuiCol_Separator] = ImVec4(0.25f, 0.22f, 0.20f, 1.0f);
        c[ImGuiCol_NavCursor] = kGold;
    }

    // ---- rows -------------------------------------------------------------------------------------------------------

    constexpr float kLabelWidth = 230.0f;
    constexpr float kBoxWidth = 250.0f;

    // dim text that wraps at the page's right edge, from where the cursor is
    void dimWrapped(const char *text)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, kDim);
        ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x - 16.0f);
        ImGui::TextWrapped("%s", text);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }

    // A setting row: label, a list of choices, its help beside it. Saved at once.
    void choiceRow(const char *label, const char *key, const std::vector<Choice> &choices, const char *help, bool enabled = true)
    {
        Settings &settings = g_app.settings;
        const bool locked = settings.fromEnvironment(key);
        const std::string current = settings.get(key);
        const char *shown = current.c_str();
        for (const Choice &choice : choices)
            if (current == choice.value)
                shown = choice.label;
        ImGui::PushID(key);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SameLine(kLabelWidth);
        ImGui::BeginDisabled(locked || !enabled);
        ImGui::SetNextItemWidth(kBoxWidth);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 7.0f));
        const bool open = ImGui::BeginCombo("##value", shown, ImGuiComboFlags_HeightLargest);
        ImGui::PopStyleVar();
        if (open)
        {
            for (const Choice &choice : choices)
            {
                const bool selected = current == choice.value;
                if (ImGui::Selectable(choice.label, selected, 0, ImVec2(0.0f, 30.0f)))
                {
                    settings.set(key, choice.value);
                    saveSettings();
                }
                if (selected)
                    ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        if (locked)
        {
            ImGui::SameLine();
            ImGui::TextDisabled("(set by %s)", mksm_settings::findSetting(key)->environment);
        }
        else if (help && *help)
        {
            ImGui::SameLine(0.0f, 16.0f);
            dimWrapped(help);
        }
        ImGui::PopID();
    }

    // Classic mode (game.classic) overrides the port's enhancements: their rows are shown greyed out while it is on
    bool classicOn() { return g_app.settings.get("game.classic") == "1"; }
    constexpr const char *kClassicHelp = "Classic mode is on: the game as it was made.";

    void onOffRow(const char *label, const char *key, const char *help, bool enabled = true)
    {
        choiceRow(label, key, {{"0", "Off"}, {"1", "On"}}, help, enabled);
    }

    void restoreDefaults(std::initializer_list<const char *> keys)
    {
        for (const char *key : keys)
            g_app.settings.set(key, mksm_settings::findSetting(key)->defaultValue);
        saveSettings();
    }

    bool restoreButton()
    {
        ImGui::Spacing();
        return ImGui::Button("Restore defaults");
    }

    void heading(const char *text)
    {
        ImGui::PushFont(g_fonts.bold, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, kGold);
        ImGui::TextUnformatted(text);
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }

    void note(const char *text) { dimWrapped(text); }

    // ---- pages ------------------------------------------------------------------------------------------------------

    void graphicsPage()
    {
        heading("Display");
        choiceRow("Aspect ratio", "display.aspect",
                  {{"4:3", "4:3 (original)"}, {"16:10", "16:10"}, {"16:9", "16:9"}, {"21:9", "21:9"}, {"window", "Fill the window"}},
                  classicOn() ? "Classic mode is on: the picture is 4:3."
                              : "Wider shapes widen the 3D view. The menus stay a 4:3 picture in the middle; in one-player "
                                "play the HUD and its prompts keep the screen's corners. Movies stay 4:3.",
                  !classicOn());
        onOffRow("Fullscreen", "display.fullscreen", "The game window fills the monitor.");
        choiceRow("Fullscreen mode", "display.fullscreen_mode", {{"borderless", "Borderless window"}, {"exclusive", "Exclusive"}},
                  "Borderless switches away quickly; exclusive takes the monitor. Other windows can come in front in both.");
        std::vector<Choice> monitors{{"0", "Let Windows choose"}};
        static std::vector<std::string> monitorValues, monitorLabels;
        monitorValues.clear();
        monitorLabels.clear();
        const int count = GetMonitorCount();
        for (int i = 0; i < count; ++i)
        {
            monitorValues.push_back(std::to_string(i + 1));
            monitorLabels.push_back(std::to_string(i + 1) + (i == 0 ? " (primary)" : "") + "  " + GetMonitorName(i));
        }
        for (size_t i = 0; i < monitorValues.size(); ++i)
            monitors.push_back({monitorValues[i].c_str(), monitorLabels[i].c_str()});
        choiceRow("Monitor", "display.monitor", monitors, nullptr);
        choiceRow("Frame rate limit", "display.framerate",
                  {{"60", "60"}, {"120", "120"}, {"240", "240"}, {"monitor", "Monitor's refresh rate"}, {"uncapped", "Uncapped"}},
                  "Game speed is locked at 60 fps; a higher limit only makes it smoother. Uncapped draws as often as "
                  "your PC can, without vertical sync: a measure of the renderer (the frame panel shows it).");

        ImGui::Spacing();
        heading("Quality");
        // the renderer follows the mode, not a row (the user, 2026-12-19): native in normal play, paraLLEl-GS in Classic
        const bool native = !classicOn();
        note(native ? "Drawn at your screen's resolution. Classic mode draws at the PS2's resolution, as the console did."
                    : "Classic mode: drawn at the PS2's resolution, as the console did.");
        choiceRow("Super-sampling", "display.supersampling",
                  {{"1", "Off"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}, {"16", "16x"}},
                  native ? "For Classic mode only: here Resolution 2x smooths the edges."
                         : "Smoother edges; GPU intensive.",
                  !native);
        choiceRow("Screen resolution", "display.screen_resolution",
                  {{"native", "Native (the monitor's)"}, {"1280x720", "1280 x 720"}, {"1600x900", "1600 x 900"},
                   {"1920x1080", "1920 x 1080"}, {"2560x1440", "2560 x 1440"}, {"3840x2160", "3840 x 2160"}},
                  native ? "The resolution the game draws at (1x), in a window too." : "Not for Classic mode.", native);
        choiceRow("Resolution", "display.resolution",
                  native ? std::vector<Choice>{{"1", "1x (the screen resolution)"}, {"2", "2x (twice, scaled down)"}}
                         : std::vector<Choice>{{"1", "1x (original)"}, {"2", "2x (sharper)"}},
                  native ? "1x draws at the screen resolution above; 2x at twice it, scaled down: smoother edges."
                         : "2x is twice as wide and sharp, still interlaced (uses 4x super-sampling or more).");
        choiceRow("Anisotropic filtering", "display.anisotropy",
                  {{"1", "Off"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}, {"16", "16x"}},
                  native ? "Textures seen at a slant (floors, walls) stay sharp; the HD textures gain the most."
                         : "Not for Classic mode.",
                  native);
        choiceRow("Scaling filter", "display.filter", {{"bilinear", "Bilinear (smooth)"}, {"nearest", "Nearest (sharp pixels)"}}, nullptr);
        if (restoreButton())
            restoreDefaults({"display.aspect", "display.fullscreen", "display.fullscreen_mode", "display.monitor", "display.framerate", "display.supersampling",
                             "display.screen_resolution", "display.resolution", "display.anisotropy",
                             "display.filter"});
    }

    std::filesystem::path backupFolder();
    std::filesystem::path mc0Folder();

    // The game's own sound settings (its Options > Audio page), read from and written into its save file: the game
    // and the launcher share them. The first write of a session backs the save up first.
    struct SoundView
    {
        saves::Sound sound, onDisk;
        bool have = false;
        bool backedUp = false;
        double readAt = -100.0;
    } g_sound;

    void writeSound()
    {
        std::string error;
        const std::filesystem::path file = saves::saveFilePath(mc0Folder());
        if (saves::writeSound(file, g_sound.sound, g_sound.backedUp ? std::filesystem::path() : backupFolder(), error))
        {
            g_sound.backedUp = true;
            g_sound.onDisk = g_sound.sound;
            setStatus("Saved into the game's save file; the game uses it from its next start.");
        }
        else
            setStatus("The sound settings were not saved: " + error + ".");
    }

    void soundPage()
    {
        // read again every 2 s (the game may have changed them), unless a slider is held
        if (GetTime() - g_sound.readAt > 2.0 && !ImGui::IsAnyItemActive())
        {
            g_sound.readAt = GetTime();
            saves::Sound sound;
            g_sound.have = saves::readSound(saves::saveFilePath(mc0Folder()), sound);
            if (g_sound.have && !(sound == g_sound.onDisk))
                g_sound.sound = g_sound.onDisk = sound;
        }
        heading("Sound");
        if (!g_sound.have)
        {
            note("The game keeps its sound settings in its save file, which it writes on its first start. Start the game "
                 "once; its settings then show here.");
            return;
        }
        auto volumeRow = [](const char *label, float &value) {
            ImGui::PushID(label);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(label);
            ImGui::SameLine(kLabelWidth);
            int percent = static_cast<int>(std::lround(value * 100.0f));
            ImGui::SetNextItemWidth(kBoxWidth);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 7.0f));
            if (ImGui::SliderInt("##volume", &percent, 0, 100, "%d %%"))
                value = static_cast<float>(percent) / 100.0f;
            ImGui::PopStyleVar();
            if (ImGui::IsItemDeactivatedAfterEdit())
                writeSound();
            ImGui::PopID();
        };
        volumeRow("Music", g_sound.sound.music);
        volumeRow("Sound effects", g_sound.sound.effects);
        volumeRow("Speech", g_sound.sound.speech);

        static const char *kOutputs[] = {"Mono", "Stereo", "Surround", "Digital"};
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Output");
        ImGui::SameLine(kLabelWidth);
        ImGui::SetNextItemWidth(kBoxWidth);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 7.0f));
        const bool open = ImGui::BeginCombo("##output", kOutputs[std::min<int>(g_sound.sound.output, 3)], ImGuiComboFlags_HeightLargest);
        ImGui::PopStyleVar();
        if (open)
        {
            for (uint8_t i = 0; i < 4; ++i)
                if (ImGui::Selectable(kOutputs[i], g_sound.sound.output == i, 0, ImVec2(0.0f, 30.0f)) && g_sound.sound.output != i)
                {
                    g_sound.sound.output = i;
                    writeSound();
                }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0.0f, 16.0f);
        dimWrapped("Stereo suits speakers and headphones.");
        ImGui::Spacing();
        note("These are the game's own settings, the same as its Options > Audio page: changed here, they go into the "
             "game's save file and apply from its next start; changed in the game, they show here.");
        if (restoreButton())
        {
            g_sound.sound = saves::Sound{};
            writeSound();
        }
    }

    void gamePage()
    {
        heading("Language");
        std::vector<Choice> languages;
        static const char *kDisc[][2] = {{"en", "English"}, {"fr", "Français"}, {"it", "Italiano"}, {"de", "Deutsch"}, {"es", "Español"}};
        for (const auto &language : kDisc)
            languages.push_back({language[0], language[1]});
        for (const std::string &pack : g_app.languages)
            languages.push_back({pack.c_str(), pack.c_str()});
        choiceRow("Language", "game.language", languages,
                  "The words of the game, from the disc's five languages or a translation in Packs\\lang. The game's "
                  "splash screens and menu pictures stay English.");
        std::vector<Choice> voices;
        for (const auto &language : kDisc)
            voices.push_back({language[0], language[1]});
        choiceRow("Voices", "game.voice_language", voices,
                  classicOn() ? "Classic mode: the voices follow the Language, as on the console (English with a "
                                "translation)."
                              : "The language the characters speak, in the cutscenes, the hints and the movies, from the "
                                "disc's five dubbed versions; apart from the words.",
                  !classicOn());
        std::vector<Choice> subtitles{{"off", "Off"}};
        for (const std::string &pack : g_app.subtitles)
        {
            const char *name = pack.c_str();
            for (const auto &language : kDisc)
                if (pack == language[0])
                    name = language[1];
            subtitles.push_back({pack.c_str(), name});
        }
        // shown, not usable yet (the user, 2026-12-18): the game does not read the setting for now
        choiceRow("Subtitles", "game.subtitles", subtitles,
                  "The spoken lines written at the bottom of the picture. Coming at a later date.", false);
        onOffRow("Scorpion Unfiltered", "game.scorpion_unfiltered",
                 classicOn() ? kClassicHelp : "Scorpion's two rare explicit combat lines are heard most of the time.", !classicOn());
        onOffRow("Immortal Difficulty", "game.difficulties",
                 classicOn() ? kClassicHelp
                             : "A new game's Select Difficulty lists Immortal after Normal and Hard: the heroes take 1.6 "
                               "times the damage, pickups heal a fifth and experience comes slower. Off: the game's "
                               "Normal and Hard.",
                 !classicOn());
        onOffRow("Survival Mode", "game.survival",
                 classicOn() ? kClassicHelp
                             : "A Survival Mode row in the main menu, under Versus Mode: the nine arenas of the game's "
                               "Survival portal, open once a saved game has beaten Shao Kahn and opened the portal in "
                               "the Foundry.",
                 !classicOn());
        onOffRow("Photo Mode", "game.photo_mode",
                 classicOn() ? kClassicHelp
                             : "A Photo Mode row in the pause menu (Select): the scene stands still, the menu and the HUD "
                               "hide, and a free camera takes photos of it, saved in Pictures\\WuShi Recomp.",
                 !classicOn());
        onOffRow("Faster Loads", "game.load_turbo",
                 classicOn() ? kClassicHelp
                             : "While a room loads and the picture stands still, the game runs its frames faster, so "
                               "the load takes a second or two instead of four to six.",
                 !classicOn());
        onOffRow("Discord Rich Presence", "discord.presence",
                 "While the Discord app runs on this PC, your Discord profile shows what you are playing: the menus, or "
                 "the characters and the level, what is happening (a boss fight, a cutscene, a fatality), the Versus "
                 "score, and the time played. Nothing is sent anywhere else.");
        ImGui::Spacing();
        heading("Enhancements");
        onOffRow("Cinematic Bars", "enhancements.cinematic_bars",
                 classicOn() ? kClassicHelp
                             : "The black bars above and below the game's cutscenes. Off: the scene fills the picture "
                               "(the whole width with a wide aspect). The movies are not changed.",
                 !classicOn());
        onOffRow("Camera Hold", "enhancements.camera_hold",
                 classicOn() ? kClassicHelp
                             : "The right stick turns the camera and it stays turned (up to 40 degrees aside), until "
                               "Recenter Camera (L3, or the key below Esc) or the next camera of the room. Off: the "
                               "game's camera, which looks aside only while the stick is pushed.",
                 !classicOn());
        choiceRow("Camera Speed", "enhancements.camera_speed",
                  {{"0.5", "0.5x"}, {"0.75", "0.75x"}, {"1", "1x (the game's)"}, {"1.5", "1.5x"}, {"2", "2x"}, {"3", "3x"}},
                  classicOn() ? kClassicHelp : "How fast the right stick (or the mouse) turns the camera.", !classicOn());
        choiceRow("Camera Smoothing", "enhancements.camera_smoothing",
                  {{"0", "Off (the game's)"}, {"1", "Smooth"}, {"2", "Smoother"}},
                  classicOn() ? kClassicHelp
                              : "How softly the camera follows the character: smoother follows a little later.",
                  !classicOn());
        onOffRow("Full Scenery", "enhancements.full_scenery",
                 classicOn() ? kClassicHelp
                             : "The scenery is drawn by what the camera sees: with a wide picture, without the cinematic "
                               "bars or with the camera turned, the parts of the room at the edges are there. Off: the "
                               "game draws the parts chosen for the spot where the character stands, made for its 4:3 "
                               "camera, so scenery at the edges can be missing.",
                 !classicOn());
        ImGui::Spacing();
        heading("Classic mode");
        onOffRow("Classic mode", "game.classic",
                 "The game as it was made, without the port's enhancements: a 4:3 picture, the game's own textures, the "
                 "PlayStation button prompts, and none of the changes to its menus and text (Continue and Quit Game, the PC "
                 "settings in the menus, the PC wording, deleting saved games), Scorpion Unfiltered, the faster loads, the cutscenes without their bars, the camera enhancements, Full Scenery, Immortal, Survival Mode, Photo Mode or the hook menu. The "
                 "resolution and the window's settings stay as chosen.");
        ImGui::Spacing();
        heading("Launcher");
        onOffRow("Close when the game starts", "launcher.close_on_play", nullptr);
        onOffRow("Reopen when the game closes", "launcher.reopen_after_game",
                 "The launcher comes back when the game closes, also when Steam started the game.");
        if (issues::available())
            choiceRow("Crash reports", "launcher.crash_reports",
                      {{"ask", "Ask"}, {"always", "Always send"}, {"never", "Never"}},
                      "After the game stopped with an error, a crash report can go to the project's GitHub issues (public): "
                      "the versions, the settings, the crash and the game's output, with your folders and names taken out.");
        if (restoreButton())
            restoreDefaults({"game.language", "game.voice_language", "game.subtitles", "game.scorpion_unfiltered", "game.difficulties", "game.survival",
                             "game.photo_mode", "game.load_turbo", "discord.presence", "enhancements.cinematic_bars",
                             "enhancements.camera_hold", "enhancements.camera_speed", "enhancements.camera_smoothing",
                             "enhancements.full_scenery", "game.classic", "launcher.close_on_play", "launcher.reopen_after_game",
                             "launcher.crash_reports"});
    }

    // ---- controls: the keys and gamepad buttons of each of the game's actions (control_actions.h) -------------------

    struct ControlsView
    {
        int capturing = -1;   // the action whose slot waits for a press
        int slot = 0;         // 0, 1: a key; 2: a gamepad button
        double startedAt = 0.0;
        double capturedAt = -100.0; // the press that ended a capture is not also a click on a box
    } g_controls;

    const control_actions::Action &actionAt(int i) { return control_actions::kActions[i]; }

    PS2PadBindings::Binding bindingOf(int action)
    {
        PS2PadBindings::Binding b;
        if (!PS2PadBindings::parse(g_app.settings.get(control_actions::settingKey(actionAt(action))), b))
            PS2PadBindings::parse(control_actions::defaults(actionAt(action)), b);
        return b;
    }

    void setBinding(int action, const PS2PadBindings::Binding &b)
    {
        g_app.settings.set(control_actions::settingKey(actionAt(action)), PS2PadBindings::format(b));
        saveSettings();
    }

    // a gamepad button as players know it (the names go by position, as on any pad)
    const char *gamepadLabel(int code)
    {
        static const std::map<std::string, const char *> labels = {
            {"PAD_SOUTH", "Bottom face button"}, {"PAD_EAST", "Right face button"}, {"PAD_WEST", "Left face button"},
            {"PAD_NORTH", "Top face button"}, {"PAD_UP", "D-pad up"}, {"PAD_DOWN", "D-pad down"},
            {"PAD_LEFT", "D-pad left"}, {"PAD_RIGHT", "D-pad right"}, {"PAD_L1", "Left bumper"},
            {"PAD_R1", "Right bumper"}, {"PAD_L2", "Left trigger"}, {"PAD_R2", "Right trigger"},
            {"PAD_L3", "Left stick click"}, {"PAD_R3", "Right stick click"}, {"PAD_SELECT", "Back / View"},
            {"PAD_START", "Start / Menu"}};
        const char *name = PS2PadBindings::padName(code);
        if (!name)
            return nullptr;
        const auto it = labels.find(name);
        return it != labels.end() ? it->second : name;
    }

    // a slot: the first or second key, or the first gamepad button (others written by hand are kept)
    std::string slotName(const PS2PadBindings::Binding &b, int slot)
    {
        if (slot == 2)
        {
            const char *label = b.pads.empty() ? nullptr : gamepadLabel(b.pads[0]);
            return label ? label : "-";
        }
        const char *name = nullptr;
        if (size_t(slot) < b.keys.size())
            name = PS2PadBindings::keyName(b.keys[size_t(slot)]);
        if (!name)
            return "-";
        std::string text = name;
        for (char &c : text)
            c = c == '_' ? ' ' : c;
        return text;
    }

    void setSlot(int action, int slot, int code) // code < 0 clears it
    {
        PS2PadBindings::Binding b = bindingOf(action);
        if (slot < 2)
        {
            std::vector<int> keys = b.keys;
            keys.resize(std::max<size_t>(keys.size(), 2), -1);
            keys[size_t(slot)] = code;
            b.keys.clear();
            for (int k : keys)
                if (k >= 0 && std::find(b.keys.begin(), b.keys.end(), k) == b.keys.end())
                    b.keys.push_back(k);
        }
        else
        {
            if (b.pads.empty())
                b.pads.push_back(code);
            else
                b.pads[0] = code;
            b.pads.erase(std::remove(b.pads.begin(), b.pads.end(), -1), b.pads.end());
        }
        setBinding(action, b);
    }

    // the press that ends a capture: any key of the table, or a gamepad button of any gamepad
    void pollCapture()
    {
        if (g_controls.capturing < 0)
            return;
        if (GetTime() - g_controls.startedAt > 8.0)
        {
            g_controls.capturing = -1;
            return;
        }
        if (g_controls.slot < 2)
        {
            if (IsKeyPressed(PS2PadBindings::kEscapeKey)) // Esc is the game's own: it cancels
            {
                g_controls.capturing = -1;
                g_controls.capturedAt = GetTime();
                return;
            }
            for (const PS2PadBindings::Name &key : PS2PadBindings::kKeys)
                if (IsKeyPressed(key.code))
                {
                    setSlot(g_controls.capturing, g_controls.slot, key.code);
                    g_controls.capturing = -1;
                    g_controls.capturedAt = GetTime();
                    return;
                }
            // the mouse's buttons and wheel (not the click that started the capture)
            if (GetTime() - g_controls.startedAt > 0.3)
            {
                int code = -1;
                for (int b = 0; b <= 4 && code < 0; ++b)
                    if (IsMouseButtonPressed(b))
                        code = PS2PadBindings::kMouseFirst + b;
                const float wheel = GetMouseWheelMove();
                if (code < 0 && wheel != 0.0f)
                    code = wheel > 0.0f ? PS2PadBindings::kWheelUp : PS2PadBindings::kWheelDown;
                if (code >= 0)
                {
                    setSlot(g_controls.capturing, g_controls.slot, code);
                    g_controls.capturing = -1;
                    g_controls.capturedAt = GetTime();
                    return;
                }
            }
        }
        else
        {
            for (int pad = 0; pad < 4; ++pad)
                if (IsGamepadAvailable(pad))
                    for (const PS2PadBindings::Name &button : PS2PadBindings::kPadButtons)
                        if (IsGamepadButtonPressed(pad, button.code))
                        {
                            setSlot(g_controls.capturing, g_controls.slot, button.code);
                            g_controls.capturing = -1;
                            g_controls.capturedAt = GetTime();
                            return;
                        }
        }
    }

    // whether a slot's key or gamepad button also does another action where this one is live (in play, in the menus)
    struct ControlUses
    {
        std::map<int, int> keys[2], pads[2]; // [0] in play, [1] in the menus
    };

    ControlUses controlUses()
    {
        ControlUses uses;
        for (int i = 0; i < control_actions::kCount; ++i)
        {
            const PS2PadBindings::Binding b = bindingOf(i);
            for (int context = 0; context < 2; ++context)
                if (control_actions::liveIn(actionAt(i), context == 1))
                {
                    for (int k : b.keys)
                        ++uses.keys[context][k];
                    for (int p : b.pads)
                        ++uses.pads[context][p];
                }
        }
        return uses;
    }

    // whether the game reads the keyboard (Input devices: Keyboard and mouse, or both): only then can keys be remapped
    bool keyboardRead() { return g_app.settings.get("controls.input_devices") != "controllers"; }

    // group: 0 the gameplay controls, 1 the menu controls, 2 player 2's own keys (two slots, no gamepad)
    void controlRows(int group, ControlUses &uses)
    {
        const bool menu = group == 1;
        const int slots = group == 2 ? 2 : 3;
        const float slotWidth = 160.0f;
        const float column = kLabelWidth + 20.0f;
        ImGui::TextDisabled("Action");
        ImGui::SameLine(column);
        ImGui::TextDisabled("Key");
        ImGui::SameLine(column + slotWidth + 8.0f);
        ImGui::TextDisabled("Second key");
        if (slots == 3)
        {
            ImGui::SameLine(column + 2.0f * (slotWidth + 8.0f));
            ImGui::TextDisabled("Gamepad");
        }
        for (int i = 0; i < control_actions::kCount; ++i)
        {
            const control_actions::Action &action = actionAt(i);
            const int actionGroup = control_actions::player2(action) ? 2 : action.kind == control_actions::Menu ? 1 : 0;
            if (actionGroup != group)
                continue;
            const PS2PadBindings::Binding b = bindingOf(i);
            const bool locked = g_app.settings.fromEnvironment(control_actions::settingKey(action));
            const auto shared = [&](bool key, int code) {
                for (int context = 0; context < 2; ++context)
                    if (control_actions::liveIn(action, context == 1) &&
                        (key ? uses.keys[context][code] : uses.pads[context][code]) > 1)
                        return true;
                return false;
            };
            ImGui::PushID(i);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(action.label);
            ImGui::BeginDisabled(locked);
            for (int slot = 0; slot < slots; ++slot)
            {
                ImGui::SameLine(column + float(slot) * (slotWidth + 8.0f));
                ImGui::PushID(slot);
                // only the keyboard is remapped, and only while the game reads it (the user, 2026-12-19): the
                // gamepad's buttons are shown, fixed
                const bool fixed = slot == 2 || !keyboardRead();
                ImGui::BeginDisabled(fixed);
                const bool waiting = g_controls.capturing == i && g_controls.slot == slot;
                std::string text = waiting ? (slot < 2 ? "press a key..." : "press a button...") : slotName(b, slot);
                if (!waiting && slot == 2 && b.pads.empty() && action.kind == control_actions::Stick)
                    text = action.index < PS2PadBindings::RightStickUp ? "Left stick" : "Right stick"; // always works
                bool isShared = false;
                if (slot < 2 && size_t(slot) < b.keys.size())
                    isShared = shared(true, b.keys[size_t(slot)]);
                else if (slot == 2 && !b.pads.empty())
                    isShared = shared(false, b.pads[0]);
                if (isShared && !waiting)
                    ImGui::PushStyleColor(ImGuiCol_Text, kGold);
                if (ImGui::Button(text.c_str(), ImVec2(slotWidth, 0.0f)) && GetTime() - g_controls.capturedAt > 0.4)
                {
                    g_controls.capturing = waiting ? -1 : i;
                    g_controls.slot = slot;
                    g_controls.startedAt = GetTime();
                }
                if (isShared && !waiting)
                    ImGui::PopStyleColor();
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
                {
                    setSlot(i, slot, -1);
                    g_controls.capturing = -1;
                }
                if (isShared && ImGui::IsItemHovered())
                    ImGui::SetTooltip("Also does another action");
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndDisabled();
            if (locked)
            {
                ImGui::SameLine();
                ImGui::TextDisabled("(set by %s)", control_actions::environment(action).c_str());
            }
            ImGui::PopID();
        }
    }

    void controlsPage()
    {
        heading("Gameplay controls");
        note("The keyboard's keys can be remapped: click a box, then press the key for it (8 seconds; right-click a box "
             "to clear it). The gamepad's buttons are shown as they are, by their place on the pad. Esc is kept by the "
             "game: the pause menu in play, Back in the menus; it cancels a box here. The game reads the new controls "
             "when it starts.");
        ImGui::Spacing();
        choiceRow("Input devices", "controls.input_devices",
                  {{"controllers", "Controllers"}, {"keyboard", "Keyboard and mouse"},
                   {"all", "Controllers + keyboard and mouse"}},
                  "What the game reads. Controllers: the keyboard and the mouse do nothing in the game (Esc too). "
                  "Keyboard and mouse: controllers do nothing.");
        ImGui::Spacing();
        if (!keyboardRead())
        {
            g_controls.capturing = -1;
            ImGui::TextColored(kGold, "Input devices is set to Controllers: there is nothing to remap. Choose Keyboard "
                                      "and mouse (or both) to remap the keys.");
            ImGui::Spacing();
        }
        pollCapture();
        ControlUses uses = controlUses();
        if (ImGui::BeginTabBar("players"))
        {
            if (ImGui::BeginTabItem("Player 1"))
            {
                controlRows(0, uses);
                ImGui::Spacing();
                heading("Menu controls");
                note("Used while a menu or a message is on screen.");
                controlRows(1, uses);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Player 2 keyboard"))
            {
                note("For Ko-op and Versus on one keyboard: player 2's own keys, none until you set them. With a key for "
                     "Jump, player 2 can choose the keyboard when the game asks for the controllers. In menus the move "
                     "keys move as the arrows. Player 2's gamepad uses player 1's gamepad buttons.");
                ImGui::Spacing();
                controlRows(2, uses);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        ImGui::Spacing();
        choiceRow("Button prompts", "controls.prompts",
                  {{"auto", "Follow the device in use"}, {"playstation", "PlayStation icons"}, {"xbox", "Xbox buttons"},
                   {"nintendo", "Nintendo buttons"}, {"keyboard", "Keyboard keys"}},
                  classicOn() ? "Classic mode is on: the PlayStation's buttons."
                              : "What the game's messages and menus show for a button: on the keyboard the bound key's name.",
                  !classicOn());
        choiceRow("Player 2", "controls.player2",
                  {{"auto", "Automatic"}, {"pad2", "Second gamepad"}, {"pad1", "First gamepad (player 1 on the keyboard)"}},
                  "For Ko-op and Versus. Automatic: the second gamepad, or the only one when one is connected "
                  "(player 1 on the keyboard).");
        const bool mouseOn = g_app.settings.get("controls.input_devices") != "controllers";
        choiceRow("Mouse camera", "controls.mouse_camera", {{"1", "On"}, {"0", "Off"}},
                  mouseOn ? "The mouse turns the camera: click in the game to let it take the mouse; a menu gives it back. "
                            "The mouse's buttons and wheel can be bound above."
                          : "Input devices is set to Controllers: the mouse does nothing.",
                  mouseOn);
        choiceRow("Mouse sensitivity", "controls.mouse_sensitivity",
                  {{"0.5", "0.5"}, {"0.75", "0.75"}, {"1", "1"}, {"1.5", "1.5"}, {"2", "2"}, {"3", "3"}},
                  "How fast the mouse turns the camera.", mouseOn && g_app.settings.get("controls.mouse_camera") != "0");
        choiceRow("Invert mouse", "controls.mouse_invert_y", {{"0", "Off"}, {"1", "Up looks down"}},
                  "Turns the camera down when the mouse goes up.", mouseOn && g_app.settings.get("controls.mouse_camera") != "0");
        choiceRow("Mouse in menus", "controls.menu_mouse", {{"1", "On"}, {"0", "Off"}},
                  classicOn() ? "Classic mode is on: the menus take the keyboard and the gamepad only."
                              : "Point at a menu row to move to it, click to choose it, right click to go back, "
                                "turn the wheel to move up and down.",
                  !classicOn() && mouseOn);
        if (restoreButton())
        {
            for (const control_actions::Action &action : control_actions::kActions)
                g_app.settings.set(control_actions::settingKey(action), control_actions::defaults(action));
            g_app.settings.set("controls.input_devices", "controllers");
            g_app.settings.set("controls.player2", "auto");
            g_app.settings.set("controls.prompts", "auto");
            g_app.settings.set("controls.mouse_camera", "1");
            g_app.settings.set("controls.mouse_sensitivity", "1");
            g_app.settings.set("controls.mouse_invert_y", "0");
            g_app.settings.set("controls.menu_mouse", "1");
            saveSettings();
            g_controls.capturing = -1;
        }
    }

    std::filesystem::path gamesFolder() { return g_app.paths.root / "games"; }

    // the disc images placed in the games folder
    std::vector<std::filesystem::path> discImages()
    {
        std::vector<std::filesystem::path> images;
        std::error_code error;
        for (const auto &entry : std::filesystem::directory_iterator(gamesFolder(), error))
        {
            std::string extension = entry.path().extension().string();
            std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (entry.is_regular_file(error) && extension == ".iso")
                images.push_back(entry.path());
        }
        std::sort(images.begin(), images.end());
        return images;
    }

    void startInstall(const std::filesystem::path &image)
    {
        std::string error;
        g_app.chosenImage = image;
        if (g_app.installer.start(image, g_app.paths.game, error))
            setStatus("Installing...");
        else
            setStatus(error);
    }

    // The disc image the install was made from (game.iso), while it is still there and is the PAL disc: once the
    // install and its disc map are verified the game no longer needs it, and the launcher offers to delete it. Never
    // another file: only the image named by game.iso, an .iso that opens as the PAL disc.
    struct DiscImageState
    {
        double checkedAt = -100.0;
        std::filesystem::path image;  // empty when there is none to delete
        uint64_t bytes = 0;
        bool mapVerified = false;
        bool askAfterInstall = false; // the question after an install
    } g_discImage;

    void checkDiscImage(bool now = false)
    {
        if (!now && GetTime() - g_discImage.checkedAt < 3.0)
            return;
        g_discImage.checkedAt = GetTime();
        g_discImage.image.clear();
        g_discImage.mapVerified = false;
        if (!g_app.gameReady || g_app.installer.state() == launcher::Installer::State::Running)
            return;
        const std::string named = g_app.settings.get("game.iso");
        std::error_code error;
        const std::filesystem::path image = named.empty() ? std::filesystem::path() : std::filesystem::u8path(named);
        std::string extension = image.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const bool present = !image.empty() && extension == ".iso" && std::filesystem::is_regular_file(image, error);
        g_discImage.mapVerified = launcher::discMapVerified(g_app.paths.game);
        if (!present)
            return;
        iso9660::Image disc;
        std::string cnf;
        const iso9660::Entry *entry = nullptr;
        if (!disc.open(image) || !(entry = disc.find("SYSTEM.CNF")) || !disc.read(*entry, cnf) ||
            iso9660::bootExecutable(cnf) != launcher::kGameElf)
            return;
        if (!g_discImage.mapVerified)
        {
            // an install made before the map existed: written now, while the image is here
            std::string why;
            if (launcher::writeDiscMap(disc, g_app.paths.game, why))
                g_discImage.mapVerified = launcher::discMapVerified(g_app.paths.game);
        }
        g_discImage.image = image;
        g_discImage.bytes = std::filesystem::file_size(image, error);
    }

    void deleteDiscImage()
    {
        std::error_code error;
        const std::filesystem::path image = g_discImage.image;
        if (image.empty() || !g_discImage.mapVerified)
            return;
        if (!std::filesystem::remove(image, error) || error)
        {
            setStatus("The disc image could not be deleted: " + error.message() + ".");
            return;
        }
        g_app.settings.set("game.iso", "");
        saveSettings();
        setStatus("The disc image was deleted.");
        checkDiscImage(true);
    }

    std::string gigabytes(uint64_t bytes)
    {
        char text[32];
        std::snprintf(text, sizeof(text), "%.1f GB", double(bytes) / (1024.0 * 1024.0 * 1024.0));
        return text;
    }

    void makeSupportReport()
    {
        std::filesystem::path report;
        std::string error;
        if (support::write(g_app.paths, g_app.settings, report, error))
        {
            setStatus("Support report saved: reports\\" + report.filename().u8string());
            launcher::openFolder(report.parent_path());
        }
        else
            setStatus(error);
    }

    // The Report form (the user, 2026-12-19): a few questions whose answers, with the support report, open an issue in
    // the project's repository: sent by the launcher itself when a token is built in (issue_post.h, the user,
    // 2026-12-20), else filled into GitHub's page in the browser for the player to send with a GitHub account
    struct ReportForm
    {
        bool open = false; // asked to open this frame
        int kind = 0;
        char title[120] = {};
        char what[2000] = {};
        char steps[2000] = {};
        bool addReport = true;
        bool crash = false; // opened from the crash prompt: the crash log is moved aside once it is sent or cancelled
    } g_report;
    const char *const kReportKinds[] = {"Crash or freeze", "Graphics", "Sound", "Controls", "Saved games",
                                        "Launcher", "Something else"};

    void openReport(int kind)
    {
        g_report = ReportForm{};
        g_report.kind = kind;
        g_report.open = true;
    }

    // The support report's text (written to reports\ as well), or nothing when it cannot be written.
    std::string supportReportText()
    {
        std::filesystem::path file;
        std::string error;
        if (!support::write(g_app.paths, g_app.settings, file, error))
            return std::string();
        std::ifstream in(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    // An issue being opened by the launcher (issues::post, off the window's thread); its answer in the status line.
    struct IssuePost
    {
        std::future<issues::Posted> pending;
        bool crash = false;      // the crash's report: the crash log is moved aside once GitHub took it
        bool crashTried = false; // one try a session for a crash, so a PC offline is not asked again and again
    } g_post;

    bool posting()
    {
        return g_post.pending.valid();
    }

    void startPost(const std::string &title, const std::string &body, bool crash)
    {
        g_post.crash = crash;
        g_post.crashTried = g_post.crashTried || crash;
        g_post.pending = std::async(std::launch::async, issues::post, title, body);
        setStatus("Sending the report to GitHub...");
    }

    void pollPost()
    {
        if (!g_post.pending.valid() || g_post.pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        const issues::Posted posted = g_post.pending.get();
        if (posted.status == 201)
        {
            setStatus("Thank you: the report is on GitHub" + (posted.url.empty() ? std::string(".") : ", " + posted.url));
            if (g_post.crash)
                support::dismissCrash(g_app.paths);
        }
        else
            setStatus("The report could not be sent (" + posted.error + "). Report a problem on the Game files page opens "
                      "GitHub's page instead.");
        g_post.crash = false;
    }

    // The crash's issue: its title from the crash log, the support report (which holds the crash) as its body.
    void sendCrashReport()
    {
        const redact::Rules rules = support::machineRules(g_app.paths);
        std::string crash;
        {
            std::ifstream in(support::crashLog(g_app.paths), std::ios::binary);
            crash.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        const support::Issue issue{"Crash or freeze", redact::line(issues::crashTitle(crash), rules),
                                   "The game stopped with an error. Sent by the launcher's crash prompt.", ""};
        startPost(issue.title, support::issueBody(issue, supportReportText()), true);
    }

    void sendReport()
    {
        support::Issue issue{kReportKinds[g_report.kind], g_report.title, g_report.what, g_report.steps};
        const std::string report = g_report.addReport ? supportReportText() : std::string();
        if (issues::available())
        {
            startPost(issue.title, support::issueBody(issue, report), g_report.crash);
            g_report.crash = false; // dismissed once GitHub took it (pollPost)
            return;
        }
        const support::IssueLink link = support::issueLink(issue, report);
        if (!link.clipboard.empty())
        {
            SetClipboardText(link.clipboard.c_str());
            setStatus("GitHub's page is open: the rest is in the clipboard, paste it into the issue (Ctrl+V).");
        }
        else
            setStatus("GitHub's page is open, filled in: check it and press Submit new issue.");
        launcher::openLink(link.url); // not raylib's OpenURL: it goes through cmd.exe and refuses a ' in the text
    }

    void closeReport()
    {
        if (g_report.crash)
            support::dismissCrash(g_app.paths);
        g_report.crash = false;
        ImGui::CloseCurrentPopup();
    }

    void reportForm()
    {
        if (g_report.open)
        {
            ImGui::OpenPopup("Report a problem");
            g_report.open = false;
        }
        ImGui::SetNextWindowSize(ImVec2(620.0f, 0.0f));
        if (!ImGui::BeginPopupModal("Report a problem", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            return;
        ImGui::PushTextWrapPos(600.0f);
        if (issues::available())
            ImGui::TextDisabled("Your answers are sent to the project's GitHub issues, where everyone can read them: no "
                                "account needed. The support report has your folders and names taken out.");
        else
            ImGui::TextDisabled("Your answers fill GitHub's page for a new issue in your browser; you check it and send "
                                "it there with your GitHub account. Nothing is sent by the launcher.");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        ImGui::SetNextItemWidth(260.0f);
        ImGui::Combo("Kind", &g_report.kind, kReportKinds, IM_ARRAYSIZE(kReportKinds));
        ImGui::SetNextItemWidth(500.0f);
        ImGui::InputTextWithHint("Title", "In a few words", g_report.title, sizeof(g_report.title));
        ImGui::TextUnformatted("What happened?");
        ImGui::InputTextMultiline("##what", g_report.what, sizeof(g_report.what), ImVec2(600.0f, 110.0f));
        ImGui::TextUnformatted("How can it be made to happen again? (where in the game, what you pressed)");
        ImGui::InputTextMultiline("##steps", g_report.steps, sizeof(g_report.steps), ImVec2(600.0f, 80.0f));
        ImGui::Checkbox("Add the support report (versions, settings, the last crash and the game's output; "
                        "folders and names taken out)", &g_report.addReport);
        ImGui::Spacing();
        const bool ready = g_report.title[0] != '\0' && g_report.what[0] != '\0' && !posting();
        ImGui::BeginDisabled(!ready);
        if (ImGui::Button(issues::available() ? "Send to GitHub" : "Open on GitHub", ImVec2(180.0f, 0.0f)))
        {
            sendReport();
            closeReport();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f)))
            closeReport();
        if (!ready)
        {
            ImGui::SameLine(0.0f, 16.0f);
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("A title and what happened, first.");
        }
        ImGui::EndPopup();
    }

    void gameFilesPage()
    {
        heading("Game files");
        if (g_app.gameReady)
            ImGui::TextColored(ImVec4(0.55f, 0.80f, 0.45f, 1.0f), "Installed: the PAL disc (SLES-53524).");
        else
            ImGui::TextColored(kGold, "%s", g_app.gameWhy.c_str());
        note("Put your own disc image (an ISO of the PAL disc, SLES-53524) in the games folder; the launcher finds it "
             "and copies the game's files from it. Nothing of the game comes with the port. Your saved games are kept.");
        ImGui::Spacing();
        if (ImGui::Button("Open the games folder"))
        {
            std::error_code error;
            std::filesystem::create_directories(gamesFolder(), error);
            launcher::openFolder(gamesFolder());
        }

        launcher::Installer &installer = g_app.installer;
        if (installer.state() == launcher::Installer::State::Running)
        {
            ImGui::Spacing();
            const float fraction = static_cast<float>(installer.fraction());
            char overlay[64];
            std::snprintf(overlay, sizeof(overlay), "%.0f %%", fraction * 100.0f);
            ImGui::ProgressBar(fraction, ImVec2(ImGui::GetContentRegionAvail().x - 130.0f, 0.0f), overlay);
            ImGui::SameLine();
            if (ImGui::Button("Cancel"))
                installer.cancel();
            note(installer.message().c_str());
            return;
        }
        ImGui::Spacing();
        const std::vector<std::filesystem::path> images = discImages();
        if (images.empty())
            ImGui::TextUnformatted("No disc image in the games folder yet.");
        for (const std::filesystem::path &image : images)
        {
            ImGui::PushID(image.string().c_str());
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(image.filename().string().c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton(g_app.gameReady ? "Install again" : "Install") &&
                (!g_app.gameReady || launcher::askYesNo("Install again", "Copy the game files again from this disc image? Your saved games are kept.")))
                startInstall(image);
            ImGui::PopID();
        }
        const launcher::Installer::State state = installer.state();
        if (state == launcher::Installer::State::Done || state == launcher::Installer::State::Failed)
            ImGui::TextUnformatted(installer.message().c_str());
        checkDiscImage();
        if (!g_discImage.image.empty() && g_discImage.mapVerified)
        {
            ImGui::Spacing();
            ImGui::TextWrapped("The game no longer needs its disc image %s (%s): its files are installed.",
                               g_discImage.image.filename().u8string().c_str(), gigabytes(g_discImage.bytes).c_str());
            if (ImGui::Button("Delete the disc image") &&
                launcher::askYesNo("Delete the disc image", "Delete " + g_discImage.image.filename().u8string() + " to free " +
                                                                gigabytes(g_discImage.bytes) + "? The game keeps working without it."))
                deleteDiscImage();
        }
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        if (ImGui::Button("Open the logs folder"))
        {
            std::error_code error;
            std::filesystem::create_directories(g_app.paths.root / "logs", error);
            launcher::openFolder(g_app.paths.root / "logs");
        }
        ImGui::Spacing();
        heading("Support");
        if (issues::available())
            note("Report a problem asks a few questions and sends them to the project's GitHub issues with a support "
                 "report: the versions, the display and control settings, the last crash and the game's output, with "
                 "your folders, user name and computer name taken out. Issues are public; no account is needed.");
        else
            note("Report a problem asks a few questions and opens GitHub's page for a new issue, filled in with your "
                 "answers and a support report: the versions, the display and control settings, the last crash and the "
                 "game's output, with your folders, user name and computer name taken out. You send it there with a "
                 "GitHub account; the launcher sends nothing.");
        if (ImGui::Button("Report a problem"))
            openReport(0);
        ImGui::SameLine();
        if (ImGui::Button("Make a support report"))
            makeSupportReport();
    }

    struct SavesView
    {
        saves::SaveFile save;
        std::map<uint32_t, std::string> rooms;
        std::vector<saves::BackupInfo> backups;
        double readAt = -100.0;
        std::vector<saves::CardFolder> cardFolders; // the chosen card's saves of this game
        std::filesystem::path card;
        bool gameRunning = false; // the save is not written while the game runs (it writes it whole from memory)
        // a saved game to copy, waiting for its target slot: from a save file (this one or a backup) or a .mksmslot
        std::filesystem::path copyFrom;
        int copySlot = 0; // 0: copyFrom is a .mksmslot file
        std::string copyLabel;
        bool openCopy = false, openBackupSlots = false;
        saves::SaveFile backupSave;
        std::filesystem::path backupFile;
    } g_saves;

    std::filesystem::path backupFolder() { return g_app.paths.root / "saves" / "backups"; }
    std::filesystem::path mc0Folder() { return g_app.paths.game / "mc0"; }

    void readSaves(bool now = false)
    {
        if (!now && GetTime() - g_saves.readAt < 2.0)
            return;
        g_saves.readAt = GetTime();
        g_saves.save = saves::read(saves::saveFilePath(mc0Folder()));
        g_saves.backups = saves::listBackups(backupFolder());
        g_saves.gameRunning = launcher::gameRunning();
        if (g_saves.rooms.empty())
            g_saves.rooms = saves::roomNames(g_app.paths.game / launcher::kGameElf);
    }

    // a .mksmslot file into saved game `slot` (asked first when it is used)
    void importSlotFile(const std::filesystem::path &file, int slot)
    {
        const std::filesystem::path in = launcher::chooseSlotFile();
        if (in.empty())
            return;
        saves::Slot described;
        std::string error;
        if (!saves::readSlotFile(in, described, error))
        {
            setStatus("Not imported: " + error + ".");
            return;
        }
        if (g_saves.save.slots[size_t(slot - 1)].used &&
            !launcher::askYesNo("Replace a saved game", "Saved game " + std::to_string(slot) + " is used. Replace it? A backup of the save file is made first."))
            return;
        setStatus(saves::importSlot(in, file, slot, backupFolder(), error)
                      ? "Saved game " + std::to_string(slot) + " brought in from " + in.filename().u8string() + "."
                      : "Not imported: " + error + ".");
        readSaves(true);
    }

    // the popups of a copy: the backup's saved games, then the target slot
    void copySlotPopups(const std::filesystem::path &file)
    {
        if (g_saves.openBackupSlots)
        {
            ImGui::OpenPopup("Saved games of the backup");
            g_saves.openBackupSlots = false;
        }
        if (ImGui::BeginPopupModal("Saved games of the backup", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::TextUnformatted(g_saves.backupFile.filename().u8string().c_str());
            ImGui::Spacing();
            if (!g_saves.backupSave.sizeOk)
                ImGui::TextDisabled("This backup is not a save file of the right size.");
            for (uint32_t i = 0; i < saves::kSlotCount; ++i)
            {
                const saves::Slot &slot = g_saves.backupSave.slots[i];
                if (!slot.used)
                    continue;
                const std::string name = saves::characterName(slot.player);
                const auto room = g_saves.rooms.find(slot.map);
                const std::string text = std::to_string(i + 1) + ".  " + (name.empty() ? "-" : name) + ", " +
                                         (room != g_saves.rooms.end() ? room->second : "-") + ", " + std::to_string(slot.progress) + " %";
                if (ImGui::Selectable(text.c_str(), false, 0, ImVec2(420.0f, 26.0f)))
                {
                    g_saves.copyFrom = g_saves.backupFile;
                    g_saves.copySlot = static_cast<int>(i + 1);
                    g_saves.copyLabel = "saved game " + std::to_string(i + 1) + " of the backup";
                    g_saves.openCopy = true;
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::Spacing();
            if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f)))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (g_saves.openCopy)
        {
            ImGui::OpenPopup("Copy a saved game");
            g_saves.openCopy = false;
        }
        if (ImGui::BeginPopupModal("Copy a saved game", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::Text("Copy %s to:", g_saves.copyLabel.c_str());
            ImGui::Spacing();
            for (uint32_t i = 0; i < saves::kSlotCount; ++i)
            {
                const int target = static_cast<int>(i + 1);
                if (g_saves.copyFrom == file && g_saves.copySlot == target)
                    continue;
                const saves::Slot &slot = g_saves.save.slots[i];
                std::string text = "Slot " + std::to_string(target) + ":  ";
                if (slot.used)
                {
                    const std::string name = saves::characterName(slot.player);
                    text += (name.empty() ? "-" : name) + ", " + std::to_string(slot.progress) + " % (replaced)";
                }
                else
                    text += "empty";
                if (ImGui::Selectable(text.c_str(), false, 0, ImVec2(360.0f, 26.0f)) &&
                    (!slot.used || launcher::askYesNo("Replace a saved game", "Saved game " + std::to_string(target) +
                                                                                  " is used. Replace it? A backup of the save file is made first.")))
                {
                    std::string error;
                    setStatus(saves::copySlot(g_saves.copyFrom, g_saves.copySlot, file, target, backupFolder(), error)
                                  ? "Copied " + g_saves.copyLabel + " to slot " + std::to_string(target) + " (a backup is in saves\\backups)."
                                  : "Not copied: " + error + ".");
                    readSaves(true);
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::Spacing();
            if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f)))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

    void savesPage()
    {
        readSaves();
        const std::filesystem::path file = saves::saveFilePath(mc0Folder());
        heading("Saved games");
        ImGui::SameLine(0.0f, 16.0f);
        if (g_saves.gameRunning)
            ImGui::TextColored(kGold, "The game is running: close it to change the saved games here.");
        else
            ImGui::TextDisabled("Copy a saved game to another slot, or keep one in a file of its own.");
        const saves::SaveFile &save = g_saves.save;
        ImGui::BeginDisabled(g_saves.gameRunning);
        if (!save.exists)
            ImGui::TextUnformatted("No save data yet: the game makes it the first time it saves.");
        else if (!save.sizeOk)
            ImGui::TextColored(kGold, "The save file is not of the right size: the game will call it damaged. Restore a backup below.");
        else
        {
            if (!save.crcOk)
                ImGui::TextColored(kGold, "The save file's check sum is wrong: the game will call it damaged. Restore a backup below.");
            ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(6.0f, 2.0f));
            if (ImGui::BeginTable("slots", 8, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
            {
                ImGui::TableSetupColumn("Slot", ImGuiTableColumnFlags_WidthFixed, 44.0f);
                ImGui::TableSetupColumn("Character");
                ImGui::TableSetupColumn("Where");
                ImGui::TableSetupColumn("Progress", ImGuiTableColumnFlags_WidthFixed, 80.0f);
                ImGui::TableSetupColumn("Players", ImGuiTableColumnFlags_WidthFixed, 80.0f);
                ImGui::TableSetupColumn("Experience", ImGuiTableColumnFlags_WidthFixed, 100.0f);
                ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, 80.0f);
                ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 225.0f);
                ImGui::TableHeadersRow();
                for (uint32_t i = 0; i < saves::kSlotCount; ++i)
                {
                    const saves::Slot &slot = save.slots[i];
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::Text("%u", i + 1);
                    if (!slot.used)
                    {
                        ImGui::TableNextColumn();
                        ImGui::TextDisabled("empty");
                        for (int column = 0; column < 5; ++column)
                            ImGui::TableNextColumn();
                        ImGui::TableNextColumn();
                        ImGui::PushID(static_cast<int>(i));
                        if (ImGui::SmallButton("Import..."))
                            importSlotFile(file, static_cast<int>(i + 1));
                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip("Put a saved game kept in a file (.mksmslot) here");
                        ImGui::PopID();
                        continue;
                    }
                    ImGui::TableNextColumn();
                    const std::string name = saves::characterName(slot.player);
                    ImGui::TextUnformatted(name.empty() ? "-" : name.c_str());
                    ImGui::TableNextColumn();
                    auto room = g_saves.rooms.find(slot.map);
                    ImGui::TextUnformatted(room != g_saves.rooms.end() ? room->second.c_str() : "-");
                    ImGui::TableNextColumn();
                    ImGui::Text("%u %%", slot.progress);
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(slot.coop ? "Ko-op" : "One");
                    ImGui::TableNextColumn();
                    ImGui::Text("%u", slot.experience);
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(saves::playTime(slot.time).c_str());
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Played %s", saves::playTimeFull(slot.time).c_str());
                    ImGui::TableNextColumn();
                    ImGui::PushID(static_cast<int>(i));
                    if (ImGui::SmallButton("Copy..."))
                    {
                        g_saves.copyFrom = file;
                        g_saves.copySlot = static_cast<int>(i + 1);
                        g_saves.copyLabel = "saved game " + std::to_string(i + 1) + (name.empty() ? "" : " (" + name + ")");
                        g_saves.openCopy = true;
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Export..."))
                    {
                        const std::filesystem::path out = launcher::chooseSlotFileToWrite(
                            (name.empty() ? std::string("saved-game") : name) + " - " + std::to_string(slot.progress) + "%.mksmslot");
                        std::string error;
                        if (!out.empty())
                            setStatus(saves::exportSlot(file, static_cast<int>(i + 1), out, error)
                                          ? "Saved game " + std::to_string(i + 1) + " kept in " + out.filename().u8string() + "."
                                          : "Not exported: " + error + ".");
                    }
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Keep this saved game in a file of its own (.mksmslot)");
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Delete") &&
                        launcher::askYesNo("Delete saved game", "Delete saved game " + std::to_string(i + 1) +
                                                                    "? A backup of the save file is made first."))
                    {
                        std::string error;
                        if (saves::deleteSlot(file, static_cast<int>(i + 1), backupFolder(), error))
                            setStatus("Saved game " + std::to_string(i + 1) + " deleted (a backup is in saves\\backups).");
                        else
                            setStatus("Not deleted: " + error + ".");
                        readSaves(true);
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::PopStyleVar();
            if (!save.unlocks.empty() && ImGui::TreeNode("Unlocks"))
            {
                ImGui::TextDisabled("What the saved games opened, kept once for all of them.");
                for (const saves::UnlockCount &group : save.unlocks)
                {
                    ImGui::TextUnformatted(group.name);
                    ImGui::SameLine(260.0f);
                    if (group.total == 1)
                        ImGui::TextUnformatted(group.unlocked ? "open" : "locked");
                    else
                        ImGui::Text("%u of %u", group.unlocked, group.total);
                }
                for (const saves::UnlockFlag &flag : save.flags)
                {
                    ImGui::TextUnformatted(flag.name);
                    ImGui::SameLine(260.0f);
                    ImGui::TextUnformatted(flag.on ? "open" : "locked");
                }
                ImGui::TreePop();
            }
            if (ImGui::TreeNode("Parts of the save file"))
            {
                ImGui::TextDisabled("Their check sums, to tell what a change touched (a bug report can name them).");
                for (const saves::Part &part : saves::parts(file))
                {
                    ImGui::TextUnformatted(part.name);
                    ImGui::SameLine(220.0f);
                    ImGui::Text("%08X%s", part.crc, part.empty ? "  (empty)" : "");
                }
                ImGui::TreePop();
            }
        }
        copySlotPopups(file);
        ImGui::Spacing();
        ImGui::BeginDisabled(!save.exists);
        if (ImGui::Button("Back up now"))
        {
            std::string error;
            const std::filesystem::path copy = saves::backup(file, backupFolder(), error);
            setStatus(copy.empty() ? "No backup: " + error + "." : "Backed up as " + copy.filename().string() + ".");
            readSaves(true);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Open the save folder"))
            launcher::openFolder(mc0Folder());
        ImGui::SameLine();
        if (ImGui::Button("Open the backups folder"))
            launcher::openFolder(backupFolder());

        // the backups on the left, the import from PCSX2 on the right
        ImGui::Spacing();
        const float half = (ImGui::GetContentRegionAvail().x - 24.0f) * 0.5f;
        ImGui::BeginGroup();
        ImGui::PushItemWidth(half);
        heading("Backups");
        if (g_saves.backups.empty())
        {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + half);
            ImGui::TextDisabled("None yet. Every change made here backs the save file up first, into saves\\backups.");
            ImGui::PopTextWrapPos();
        }
        else
        {
            static std::string chosen;
            const saves::BackupInfo *picked = &g_saves.backups.front();
            for (const saves::BackupInfo &backup : g_saves.backups)
                if (backup.name == chosen)
                    picked = &backup;
            ImGui::SetNextItemWidth(half - 100.0f);
            if (ImGui::BeginCombo("##backup", picked->name.c_str(), ImGuiComboFlags_HeightLarge))
            {
                for (const saves::BackupInfo &backup : g_saves.backups)
                    if (ImGui::Selectable(backup.name.c_str(), &backup == picked, 0, ImVec2(0.0f, 26.0f)))
                        chosen = backup.name;
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button("Restore", ImVec2(90.0f, 0.0f)) &&
                launcher::askYesNo("Restore a backup", "Put " + picked->name + " back as the save file? The current one is backed up first."))
            {
                std::string error;
                setStatus(saves::restore(picked->file, file, backupFolder(), error) ? "Restored " + picked->name + "."
                                                                                     : "Not restored: " + error + ".");
                readSaves(true);
            }
            if (ImGui::Button("Saved games in it..."))
            {
                g_saves.backupFile = picked->file;
                g_saves.backupSave = saves::read(picked->file);
                g_saves.openBackupSlots = true;
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Bring back one saved game of this backup, keeping the rest of the save as it is");
            ImGui::TextDisabled("%zu backups, the newest first.", g_saves.backups.size());
        }
        ImGui::PopItemWidth();
        ImGui::EndGroup();

        ImGui::SameLine(0.0f, 24.0f);
        ImGui::BeginGroup();
        heading("Import from PCSX2");
        ImGui::PushStyleColor(ImGuiCol_Text, kDim);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + half);
        ImGui::TextWrapped("This game's save from a PCSX2 memory card (.ps2), PAL or US: it replaces the save data here "
                           "(backed up first).");
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        if (ImGui::Button("Choose a memory card..."))
        {
            const std::filesystem::path card = launcher::chooseMemoryCard();
            if (!card.empty())
            {
                std::vector<saves::CardFolder> folders;
                std::string error;
                g_saves.cardFolders.clear();
                g_saves.card = card;
                if (!saves::readCard(card, folders, error))
                    setStatus("The card cannot be read: " + error + ".");
                else
                {
                    for (saves::CardFolder &folder : folders)
                        if (folder.name == saves::kSaveName || folder.name == saves::kUsSaveName)
                            g_saves.cardFolders.push_back(std::move(folder));
                    if (g_saves.cardFolders.empty())
                        setStatus("This card holds no save of the game.");
                }
            }
        }
        for (const saves::CardFolder &folder : g_saves.cardFolders)
        {
            ImGui::PushID(folder.name.c_str());
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%s  (%s release, on %s)", folder.name.c_str(), folder.name == saves::kSaveName ? "PAL" : "US",
                        g_saves.card.filename().string().c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Import") &&
                launcher::askYesNo("Import a save", "Replace the save data here with " + folder.name + " from the card? The current save is backed up first."))
            {
                std::string error;
                setStatus(saves::importFolder(folder, mc0Folder(), backupFolder(), error) ? "Imported " + folder.name + "."
                                                                                          : "Not imported: " + error + ".");
                g_saves.cardFolders.clear();
                readSaves(true);
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }
        ImGui::EndGroup();
        ImGui::EndDisabled(); // the game running
    }

    std::filesystem::path packsFolder() { return g_app.paths.root / "Packs"; }

    // A file's extension in lower case
    std::string extensionOf(const std::filesystem::path &file)
    {
        std::string extension = file.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return extension;
    }

    // Installs a mod into Packs: a text pack (.txt) into Packs\lang, a zip unpacked (Windows' own tar) with its
    // textures (.png, .dds) into Packs\replacements and its text packs as above.
    bool installMod(const std::filesystem::path &file, std::string &message)
    {
        std::error_code error;
        const std::filesystem::path packs = packsFolder();
        const std::string extension = extensionOf(file);
        auto place = [&](const std::filesystem::path &from, const std::filesystem::path &folder, bool move) {
            std::filesystem::create_directories(folder, error);
            const std::filesystem::path to = folder / from.filename();
            if (move)
                std::filesystem::rename(from, to, error);
            else
                std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, error);
            return !error;
        };
        if (extension == ".txt")
        {
            const bool ok = place(file, packs / "lang", false);
            message = ok ? "Installed " + file.filename().string() + "." : "Not installed: " + file.filename().string() + " could not be copied.";
            return ok;
        }
        if (extension != ".zip")
        {
            message = "Not installed: the launcher takes a .zip or a text pack (.txt).";
            return false;
        }
        const std::filesystem::path staging = packs / ".incoming";
        std::filesystem::remove_all(staging, error);
        std::filesystem::create_directories(staging, error);
        const char *system = std::getenv("SystemRoot");
        const std::filesystem::path tar = std::filesystem::path(system ? system : "C:\\Windows") / "System32" / "tar.exe";
        if (launcher::runProgram(tar, L"-xf \"" + file.wstring() + L"\" -C \"" + staging.wstring() + L"\"") != 0)
        {
            std::filesystem::remove_all(staging, error);
            message = "Not installed: the zip could not be unpacked.";
            return false;
        }
        int textures = 0, others = 0;
        for (auto it = std::filesystem::recursive_directory_iterator(staging, error); it != std::filesystem::recursive_directory_iterator(); it.increment(error))
        {
            if (error || !it->is_regular_file(error))
                continue;
            const std::string kind = extensionOf(it->path());
            if (kind == ".png" || kind == ".dds")
                textures += place(it->path(), packs / "replacements", true);
            else if (kind == ".txt" && it->path().parent_path().filename() == "subtitles")
                others += place(it->path(), packs / "subtitles", true); // a subtitle pack (subtitles/<lang>.txt)
            else if (kind == ".txt" && it->path().filename().string().find("README") == std::string::npos)
                others += place(it->path(), packs / "lang", true);
        }
        std::filesystem::remove_all(staging, error);
        if (textures + others == 0)
        {
            message = "Not installed: the zip holds no textures or text packs.";
            return false;
        }
        message = "Installed " + file.filename().string() + ": " + std::to_string(textures) + " textures, " + std::to_string(others) + " other files.";
        return true;
    }

    void findLanguages();
    std::string megabytes(uint64_t bytes);

    // The HD texture pack's download (docs/QOL.md): the newest release of updates::kHdPackRepository, every
    // HDTextures*.zip in it (HDTextures.p1.zip, .p2.zip) downloaded into Packs\.download, checked against GitHub's digest, unpacked by installMod
    // and deleted, one at a time.
    struct HdDownload
    {
        HdDownload(const char *prefix, const char *what) : prefix(prefix), what(what) {}
        const char *prefix; // the release files taken: <prefix>*.zip, in lower case
        const char *what;   // "The HD pack"
        enum class State { Idle, Working, Done, Failed };
        std::thread thread;
        std::atomic<State> state{State::Idle};
        std::atomic<uint64_t> done{0}, total{0};
        std::atomic<bool> cancel{false};
        mutable std::mutex mutex;
        std::string step;

        ~HdDownload()
        {
            cancel = true;
            if (thread.joinable())
                thread.join();
        }
        std::string stepText() const
        {
            std::lock_guard<std::mutex> lock(mutex);
            return step;
        }
        void setStep(const std::string &text)
        {
            std::lock_guard<std::mutex> lock(mutex);
            step = text;
        }
        void start()
        {
            if (state == State::Working)
                return;
            if (thread.joinable())
                thread.join();
            cancel = false;
            done = total = 0;
            state = State::Working;
            thread = std::thread([this]() { run(); });
        }
        void fail(const std::string &why)
        {
            setStep(why);
            state = State::Failed;
        }
        void run()
        {
            setStep("Looking for the release...");
            std::string body;
            const int status = updates::get(updates::apiBase() + "/repos/" + updates::kHdPackRepository + "/releases/latest", body);
            if (status == 404)
                return fail("The release is not published yet.");
            if (status != 200)
                return fail(status ? "GitHub answered " + std::to_string(status) + "." : std::string("No connection to GitHub."));
            std::vector<updates::Asset> zips;
            for (const updates::Asset &asset : updates::parseAssets(body))
            {
                std::string name = asset.name;
                std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (name.rfind(prefix, 0) == 0 && name.size() > 4 && name.compare(name.size() - 4, 4, ".zip") == 0 &&
                    name.find_first_of("/\\:") == std::string::npos)
                {
                    zips.push_back(asset);
                    total += asset.size;
                }
            }
            if (zips.empty())
                return fail(std::string(what) + " is not in the release.");
            std::sort(zips.begin(), zips.end(), [](const updates::Asset &a, const updates::Asset &b) { return a.name < b.name; });

            std::error_code error;
            const std::filesystem::path folder = packsFolder() / (std::string(".download-") + prefix);
            std::filesystem::create_directories(folder, error);
            const uint64_t largest = std::max_element(zips.begin(), zips.end(), [](const updates::Asset &a, const updates::Asset &b) {
                                         return a.size < b.size; })->size;
            const std::filesystem::space_info space = std::filesystem::space(folder, error);
            const uint64_t needed = total + largest + (512ull << 20); // the pack, plus one zip while it is unpacked
            if (!error && space.available < needed)
                return fail("Not enough free space: it needs about " + megabytes(needed) + ", the drive has " + megabytes(space.available) + ".");

            int installed = 0;
            for (size_t i = 0; i < zips.size(); ++i)
            {
                const updates::Asset &zip = zips[i];
                const std::string part = "(" + std::to_string(i + 1) + " of " + std::to_string(zips.size()) + ")";
                const std::filesystem::path file = folder / zip.name;
                setStep("Downloading " + zip.name + " " + part + "...");
                std::string why;
                if (!updates::download(zip.url, file, &done, why, &cancel))
                {
                    std::filesystem::remove_all(folder, error);
                    return fail(cancel ? std::string("The download was cancelled.") : zip.name + ": " + why + ".");
                }
                if (!zip.sha256.empty())
                {
                    setStep("Checking " + zip.name + " " + part + "...");
                    if (updates::sha256File(file) != zip.sha256)
                    {
                        std::filesystem::remove_all(folder, error);
                        return fail(zip.name + " arrived damaged (its check sum differs); try again.");
                    }
                }
                setStep("Unpacking " + zip.name + " " + part + "...");
                std::string message;
                const bool ok = installMod(file, message);
                std::filesystem::remove(file, error);
                if (!ok)
                {
                    std::filesystem::remove_all(folder, error);
                    return fail(message);
                }
                ++installed;
            }
            std::filesystem::remove_all(folder, error);
            setStep(std::string(what) + " is installed" + (installed > 1 ? " (" + std::to_string(installed) + " parts)." : std::string(".")));
            state = State::Done;
        }
    };
    HdDownload g_hd("hdtextures", "The HD pack");
    HdDownload g_subtitles("subtitles", "The subtitles"); // subtitles*.zip: subtitles/<lang>.txt
    bool downloading() { return g_hd.state == HdDownload::State::Working || g_subtitles.state == HdDownload::State::Working; }

    // The HD pack's cache (hd_cache.h): every picture made ready for the GPU once, so the game never decodes one while it
    // runs. Made after the HD pack is installed, or from the Mods page; its state looked at on a thread (the pack is
    // thousands of files).
    struct HdCacheJob
    {
        enum class Phase { Idle, Checking, Building };
        std::thread thread;
        std::atomic<Phase> phase{Phase::Idle};
        std::atomic<int> state{-1}; // an hdcache::State, -1 not known yet
        hdcache::Progress progress;
        mutable std::mutex mutex;
        std::string message;
        std::chrono::steady_clock::time_point checked{};

        ~HdCacheJob()
        {
            progress.cancel = true;
            if (thread.joinable())
                thread.join();
        }
        std::string text() const
        {
            std::lock_guard<std::mutex> lock(mutex);
            return message;
        }
        void say(const std::string &text)
        {
            std::lock_guard<std::mutex> lock(mutex);
            message = text;
        }
        bool busy() const { return phase != Phase::Idle; }
        void launch(Phase what)
        {
            if (busy())
                return;
            if (thread.joinable())
                thread.join();
            phase = what;
            thread = std::thread([this, what]() {
                const std::filesystem::path pack = packsFolder() / "replacements";
                if (what == Phase::Building)
                {
                    progress.cancel = false;
                    std::string error;
                    const auto start = std::chrono::steady_clock::now();
                    if (hdcache::build(pack, progress, error))
                    {
                        const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count();
                        say("The HD textures are ready (" + std::to_string(progress.done - progress.failed) + " pictures, " +
                            megabytes(progress.bytes) + ", made in " + std::to_string(seconds) + " s)." +
                            (progress.failed ? " " + std::to_string(progress.failed) + " could not be read; the game decodes those itself." : std::string()));
                    }
                    else
                        say(error + (progress.cancel ? std::string() : " The game reads the pack's pictures without it (it may stutter "
                                                                         "when it loads them). Is the game running? Close it and try again."));
                }
                state = int(hdcache::check(pack));
                checked = std::chrono::steady_clock::now();
                phase = Phase::Idle;
            });
        }
        // the state, looked at again every few seconds (a pack installed or changed by hand)
        void refresh()
        {
            if (!busy() && std::chrono::steady_clock::now() - checked > std::chrono::seconds(5))
            {
                checked = std::chrono::steady_clock::now();
                launch(Phase::Checking);
            }
        }
    };
    HdCacheJob g_hdCache;

    void hdCacheControls()
    {
        g_hdCache.refresh();
        const int state = g_hdCache.state;
        if (g_hdCache.phase == HdCacheJob::Phase::Building)
        {
            ImGui::TextUnformatted("Preparing the HD textures for the GPU (once; the game then loads them without decoding)...");
            const uint64_t total = g_hdCache.progress.total, done = g_hdCache.progress.done;
            const std::string label = std::to_string(done) + " of " + std::to_string(total) + " pictures";
            ImGui::ProgressBar(total ? static_cast<float>(static_cast<double>(done) / static_cast<double>(total)) : 0.0f,
                               ImVec2(ImGui::GetContentRegionAvail().x - 110.0f, 0.0f), label.c_str());
            ImGui::SameLine();
            if (ImGui::Button("Cancel##hdcache", ImVec2(90.0f, 0.0f)))
                g_hdCache.progress.cancel = true;
            return;
        }
        if (state < 0 || state == int(hdcache::State::NoPack))
            return;
        if (state == int(hdcache::State::Ready))
            ImGui::TextUnformatted("The HD textures are prepared for the GPU.");
        else
        {
            ImGui::TextColored(kGold, "%s", state == int(hdcache::State::Stale)
                                                ? "The texture pack changed since its textures were prepared for the GPU."
                                                : "The HD textures are not prepared for the GPU yet.");
            note("Preparing them takes a few minutes, once: the game then loads each picture ready, instead of decoding it "
                 "while it plays (which can cost frames). It needs about as much free space as the pack.");
        }
        ImGui::BeginDisabled(downloading());
        if (ImGui::Button(state == int(hdcache::State::Ready) ? "Prepare them again" : "Prepare the HD textures"))
            g_hdCache.launch(HdCacheJob::Phase::Building);
        ImGui::EndDisabled();
        const std::string last = g_hdCache.text();
        if (!last.empty())
        {
            ImGui::SameLine(0.0f, 16.0f);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(kDim, "%s", last.c_str());
        }
    }

    // A download's button, or its progress and Cancel while it runs, and its last message
    void downloadControls(HdDownload &job, const char *button)
    {
        ImGui::PushID(button);
        if (job.state == HdDownload::State::Working)
        {
            ImGui::TextUnformatted(job.stepText().c_str());
            const uint64_t total = job.total, done = job.done;
            const std::string label = megabytes(done) + " of " + megabytes(total);
            ImGui::ProgressBar(total ? static_cast<float>(static_cast<double>(done) / static_cast<double>(total)) : 0.0f,
                               ImVec2(ImGui::GetContentRegionAvail().x - 110.0f, 0.0f), label.c_str());
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(90.0f, 0.0f)))
                job.cancel = true;
        }
        else
        {
            ImGui::BeginDisabled(downloading());
            if (ImGui::Button(button))
                job.start();
            ImGui::EndDisabled();
            if (job.state != HdDownload::State::Idle)
            {
                ImGui::SameLine(0.0f, 16.0f);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(job.state == HdDownload::State::Failed ? kGold : kDim, "%s", job.stepText().c_str());
            }
        }
        ImGui::PopID();
    }

    // The hook menu's switch stays hidden until a code is entered on the Mods page, on the keyboard or a gamepad; once
    // entered it stays shown (launcher.hook_unlocked)
    enum HookCodeInput
    {
        kHookOther,
        kHookDown,
        kHookForward,
        kHookBack,
        kHookKick
    };
    code_entry::Matcher g_hookCode{{kHookDown, kHookForward, kHookBack, kHookBack, kHookKick}, 2.0};

    bool hookUnlocked() { return g_app.settings.get("launcher.hook_unlocked") == "1"; }

    void pollHookCode()
    {
        if (hookUnlocked() || ImGui::GetIO().WantTextInput)
            return;
        const double now = GetTime();
        bool entered = false;
        for (const PS2PadBindings::Name &key : PS2PadBindings::kKeys)
            if (!PS2PadBindings::mouseCode(key.code) && IsKeyPressed(key.code))
                entered = g_hookCode.feed(key.code == KEY_DOWN    ? kHookDown
                                          : key.code == KEY_RIGHT ? kHookForward
                                          : key.code == KEY_LEFT  ? kHookBack
                                          : key.code == KEY_K     ? kHookKick
                                                                  : kHookOther,
                                          now) || entered;
        for (int pad = 0; pad < 4; ++pad)
            if (IsGamepadAvailable(pad))
                for (int button = GAMEPAD_BUTTON_LEFT_FACE_UP; button <= GAMEPAD_BUTTON_RIGHT_THUMB; ++button)
                    if (IsGamepadButtonPressed(pad, button))
                        entered = g_hookCode.feed(button == GAMEPAD_BUTTON_LEFT_FACE_DOWN    ? kHookDown
                                                  : button == GAMEPAD_BUTTON_LEFT_FACE_RIGHT ? kHookForward
                                                  : button == GAMEPAD_BUTTON_LEFT_FACE_LEFT  ? kHookBack
                                                  : button == GAMEPAD_BUTTON_RIGHT_FACE_UP   ? kHookKick
                                                                                             : kHookOther,
                                                  now) || entered;
        if (entered)
        {
            g_app.settings.set("launcher.hook_unlocked", "1");
            g_app.settings.save();
            setStatus("The hook menu can now be switched on below.");
        }
    }

    void modsPage()
    {
        pollHookCode();
        heading("Mods");
        note("Mods go in the Packs folder: texture packs in Packs\\replacements, translations in Packs\\lang. "
             "Install one from a file here (a .zip is unpacked into the right folders), or put its files there yourself.");
        ImGui::BeginDisabled(downloading()); // they all unpack through Packs\.incoming
        if (ImGui::Button("Install a mod..."))
        {
            const std::filesystem::path file = launcher::chooseModFile();
            if (!file.empty())
            {
                std::string message;
                installMod(file, message);
                setStatus(message);
                g_app.languages.clear();
                g_app.subtitles.clear();
                findLanguages();
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Open the mods folder"))
        {
            std::error_code error;
            std::filesystem::create_directories(packsFolder(), error);
            launcher::openFolder(packsFolder());
        }

        ImGui::Spacing();
        heading("HD textures");
        std::error_code error;
        const std::filesystem::path replacements = packsFolder() / "replacements";
        const bool packInstalled =
            std::filesystem::is_directory(replacements, error) && !std::filesystem::is_empty(replacements, error);
        if (packInstalled)
        {
            ImGui::TextUnformatted("A texture pack is installed (Packs\\replacements).");
            // set here only: with Classic the game does not open the pack at all (no loading, no memory, no matching)
            choiceRow("Textures", "display.textures", {{"hd", "HD (the texture pack)"}, {"classic", "Classic (the game's own)"}},
                      classicOn() ? "Classic mode is on: the game's own textures."
                                  : "Takes effect when the game starts. Classic leaves the pack unused, so it costs nothing.",
                      !classicOn());
        }
        else // no pack: the game draws its own textures, nothing to choose (the user, 2026-12-19)
            ImGui::TextUnformatted("No texture pack installed: the game's own textures.");
        note("The HD texture pack comes at a later date: its download opens with a later version.");
        ImGui::BeginDisabled(true); // held back for now (the user, 2026-12-19)
        downloadControls(g_hd, "Download the HD pack");
        ImGui::EndDisabled();
        hdCacheControls();

        ImGui::Spacing();
        heading("Subtitles");
        if (g_app.subtitles.empty())
            ImGui::TextUnformatted("No subtitle pack installed.");
        else
        {
            std::string list;
            for (const std::string &pack : g_app.subtitles)
                list += (list.empty() ? "" : ", ") + pack;
            ImGui::Text("Subtitle packs installed (Packs\\subtitles): %s.", list.c_str());
        }
        note("The spoken lines written out, for the Subtitles row on the Game page. Coming at a later date.");
        ImGui::BeginDisabled(true); // not usable yet, as the Subtitles row
        downloadControls(g_subtitles, "Download the subtitles");
        ImGui::EndDisabled();

        if (hookUnlocked())
        {
            ImGui::Spacing();
            heading("Hook menu");
            onOffRow("Hook menu (L3)", "mods.mksmhook",
                     classicOn() ? kClassicHelp
                                 : "In the game, L3 (H on the keyboard) opens a menu: free camera, game mode, enemy spawner, "
                                   "freeze, debug menu; Up and Down pick any character on the character select. Inspired by "
                                   "MKSMHook by ermaccer.",
                     !classicOn());
        }
    }

    updates::Updater g_updater;

    // A game started with "Close when the game starts" and "Open again when the game closes": the launcher hides
    // while the game runs (a thread waits for its process) and shows again when it exits
    struct GameRun
    {
        std::thread thread;
        std::atomic<bool> running{false};
        std::mutex mutex;
        std::string error;
        ~GameRun()
        {
            if (thread.joinable())
                thread.join();
        }
        void start(const launcher::Paths &paths)
        {
            if (thread.joinable())
                thread.join();
            running = true;
            thread = std::thread([this, paths]() {
                std::string why;
                if (!launcher::startGame(paths, why, true))
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    error = why;
                }
                running = false;
            });
        }
    } g_gameRun;
    bool g_openUpdatesPage = false; // the start's update question was answered Update: the Updates tab shows the download

    std::string megabytes(uint64_t bytes)
    {
        char text[32];
        std::snprintf(text, sizeof(text), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
        return text;
    }

    void updatesPage()
    {
        heading("Updates");
        ImGui::Text("This launcher: version %s", launcher::kVersion);
        // the release checksum names an exact set of files: the same version with another checksum is a new release
        auto shortSum = [](const std::string &checksum) { return checksum.substr(0, 16); };
        const updates::Installed installed = updates::readInstalled(g_app.paths.root);
        if (installed.checksum.empty())
            ImGui::TextUnformatted("Installed game files: none from a release yet");
        else
        {
            ImGui::Text("Installed game files: %s, checksum %s", installed.tag.c_str(), shortSum(installed.checksum).c_str());
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", installed.checksum.c_str());
        }
        const updates::Updater::State state = g_updater.state();
        using State = updates::Updater::State;
        const bool busy = state == State::Checking || state == State::Downloading;
        ImGui::BeginDisabled(busy);
        if (ImGui::Button("Check for updates"))
            g_updater.check(g_app.paths.root);
        ImGui::EndDisabled();
        ImGui::Spacing();
        switch (state)
        {
        case State::Idle: break;
        case State::Checking: ImGui::TextUnformatted("Checking..."); break;
        case State::NoRelease: ImGui::TextUnformatted("No release has been published yet."); break;
        case State::Failed: ImGui::TextColored(kGold, "The update stopped: %s.", g_updater.error().c_str()); break;
        case State::UpToDate:
            ImGui::Text("Up to date (%s, checksum %s).", g_updater.release().tag.c_str(), shortSum(g_updater.checksum()).c_str());
            break;
        case State::Available:
        {
            const updates::Release release = g_updater.release();
            const size_t files = g_updater.pending().size();
            ImGui::TextColored(kGold, "%s (checksum %s) is available: %zu file%s to download, %s.", release.tag.c_str(),
                               shortSum(g_updater.checksum()).c_str(), files, files == 1 ? "" : "s", megabytes(g_updater.pendingBytes()).c_str());
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", g_updater.checksum().c_str());
            if (ImGui::Button(installed.checksum.empty() ? "Download the game files" : "Update"))
                g_updater.install(g_app.paths.root);
            // the notes up to the checksum section (its table of hashes is for the release page)
            const std::string notes = release.notes.substr(0, release.notes.find("## Release checksum"));
            if (!notes.empty())
            {
                ImGui::Spacing();
                note(notes.c_str());
            }
            break;
        }
        case State::Downloading:
        {
            const float fraction = static_cast<float>(g_updater.fraction());
            char overlay[64];
            std::snprintf(overlay, sizeof(overlay), "%.0f %%", fraction * 100.0f);
            ImGui::ProgressBar(fraction, ImVec2(ImGui::GetContentRegionAvail().x - 20.0f, 0.0f), overlay);
            break;
        }
        case State::Installed:
            ImGui::TextUnformatted("The update is installed.");
            if (g_updater.restartNeeded() && ImGui::Button("Restart the launcher"))
            {
                launcher::startProgram(launcher::launcherFolder() / launcher::kProfile.launcherExe, L"");
                g_app.quit = true;
            }
            break;
        }
        ImGui::Spacing();
        onOffRow("Ask when a new version is out", "launcher.update_reminders",
                 "When the launcher starts, it checks for a new version of the launcher and the game and asks to update.");
        note("Only the files that changed are downloaded, from the port's releases on GitHub. Nothing about you or your "
             "computer is sent.");
    }

    // ---- Steam -------------------------------------------------------------------------------------------------------

    struct SteamView
    {
        bool read = false;
        std::filesystem::path folder;
        std::vector<steam::User> users;
        int user = 0;
        bool running = false;
        double runningAt = -100.0;
        // Steam rewrites its shortcuts when it closes, so a change is written while it is closed: with Steam open,
        // it is asked to close, the change waits for it, then Steam opens again on the library
        enum class Change { None, Add, Remove } pending = Change::None;
        double closingSince = 0.0;
    } g_steam;

    constexpr const char *kSteamName = "Mortal Kombat: Shaolin Monks"; // the user's choice for the library
    constexpr const char *kOldSteamName = "WuShi Recomp";                // the name of the first launcher's shortcut

    // Draws a picture over a target rectangle, cropped to fill it (cover); fx, fy place the crop (0 left/top, 1 right/bottom)
    void drawCover(Image &target, const Image &source, Rectangle area, float fx = 0.5f, float fy = 0.55f)
    {
        const float scale = std::max(area.width / source.width, area.height / source.height);
        const float w = area.width / scale, h = area.height / scale;
        const Rectangle crop{(source.width - w) * fx, (source.height - h) * fy, w, h};
        ImageDraw(&target, source, crop, area, WHITE);
    }

    // A texture of the HD pack by its texture hash (the start of its file name), as RGBA8; empty when not there
    Image packTexture(const char *hash)
    {
        std::error_code error;
        const std::filesystem::path pack = g_app.paths.root / "Packs" / "replacements";
        const std::string prefix = std::string(hash) + "-";
        if (std::filesystem::is_directory(pack, error))
            for (const auto &entry : std::filesystem::directory_iterator(pack, error))
                if (entry.path().filename().string().rfind(prefix, 0) == 0 && entry.path().extension() == ".png")
                {
                    Image image = LoadImage(entry.path().string().c_str());
                    if (image.data)
                        ImageFormat(&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
                    return image;
                }
        return {};
    }

    // Whether the HD pack holds the pictures the Steam artwork is made of (writeGameArtwork)
    bool hdPackPictures()
    {
        std::error_code error;
        const std::filesystem::path pack = g_app.paths.root / "Packs" / "replacements";
        std::vector<std::string> missing = {"7a03b91e0f47047c-", "931f4356ea81a701-", "4e792bee6537120b-",
                                            "f1b202457a920c39-", "4a779e264b942202-", "203257ea34e05761-"};
        if (std::filesystem::is_directory(pack, error))
            for (const auto &entry : std::filesystem::directory_iterator(pack, error))
            {
                const std::string name = entry.path().filename().string();
                missing.erase(std::remove_if(missing.begin(), missing.end(), [&](const std::string &prefix) { return name.rfind(prefix, 0) == 0; }),
                              missing.end());
            }
        return missing.empty();
    }

    // Per-pixel edits of an RGBA8 picture
    template <typename Edit>
    void editPixels(Image &image, Edit edit)
    {
        unsigned char *p = static_cast<unsigned char *>(image.data);
        for (int i = 0, n = image.width * image.height; i < n; ++i, p += 4)
            edit(p);
    }
    // The GS's alpha: 0x80 is opaque
    void ps2Alpha(Image &image)
    {
        editPixels(image, [](unsigned char *p) { p[3] = static_cast<unsigned char>(std::min(255, p[3] * 2)); });
    }
    // Darkens towards the bottom (or the top): amount 0 to 1 at the top and at the bottom
    void shade(Image &image, float top, float bottom)
    {
        unsigned char *p = static_cast<unsigned char *>(image.data);
        for (int y = 0; y < image.height; ++y)
        {
            const float t = top + (bottom - top) * static_cast<float>(y) / static_cast<float>(image.height - 1);
            for (int x = 0; x < image.width; ++x, p += 4)
                for (int c = 0; c < 3; ++c)
                    p[c] = static_cast<unsigned char>(p[c] * (1.0f - t) + 7.0f * t);
        }
    }
    // Scaled to a width (or a height when width is 0), kept in proportion
    Image fitted(const Image &source, int width, int height)
    {
        Image copy = ImageCopy(source);
        if (width)
            ImageResize(&copy, width, std::max(1, source.height * width / source.width));
        else
            ImageResize(&copy, std::max(1, source.width * height / source.height), height);
        return copy;
    }
    void drawAt(Image &target, const Image &source, int x, int y)
    {
        ImageDraw(&target, source, Rectangle{0, 0, static_cast<float>(source.width), static_cast<float>(source.height)},
                  Rectangle{static_cast<float>(x), static_cast<float>(y), static_cast<float>(source.width), static_cast<float>(source.height)}, WHITE);
    }

    // The game's own pictures for Steam, from the HD pack in Packs (never shipped with the port): the main menu's
    // scene (the lion and the skulls), the title screen's logo and Liu Kang and Kung Lao as the character select
    // shows them. False when the pack (or one of them) is not there.
    bool writeGameArtwork(const std::filesystem::path &grid, const std::string &base, bool &ok)
    {
        // the character select's courtyard and its sky's cloud tile, behind the portrait
        Image courtyard = packTexture("7a03b91e0f47047c"), clouds = packTexture("931f4356ea81a701");
        Image scene = packTexture("4e792bee6537120b"), logo = packTexture("f1b202457a920c39"),
              liu = packTexture("4a779e264b942202"), lao = packTexture("203257ea34e05761");
        const bool found = scene.data && logo.data && liu.data && lao.data && courtyard.data && clouds.data;
        if (found)
        {
            ps2Alpha(courtyard);
            ps2Alpha(clouds);
            ImageResize(&clouds, courtyard.width, courtyard.height); // the sky behind the courtyard's open top
            drawAt(clouds, courtyard, 0, 0);
            editPixels(clouds, [](unsigned char *p) {
                for (int c = 0; c < 3; ++c)
                    p[c] = static_cast<unsigned char>(std::min(255, p[c] * 13 / 10));
                p[3] = 255;
            });
            ps2Alpha(scene);
            ImageCrop(&scene, Rectangle{0, 8, static_cast<float>(scene.width), static_cast<float>(scene.height - 16)});
            editPixels(scene, [](unsigned char *p) { // brighter than the menu shows it, for a small picture
                for (int c = 0; c < 3; ++c)
                    p[c] = static_cast<unsigned char>(std::min(255, p[c] * 17 / 10));
                p[3] = 255;
            });
            // the logo is drawn on black: the black around it becomes transparent, the dragon's dark stone stays
            editPixels(logo, [](unsigned char *p) {
                const int top = std::max({p[0], p[1], p[2]});
                p[3] = static_cast<unsigned char>(std::clamp((top - 6) * 16, 0, 255));
            });
            ImageAlphaCrop(&logo, 0.02f);
            for (Image *figure : {&liu, &lao})
            {
                ps2Alpha(*figure);
                ImageAlphaCrop(figure, 0.06f);
            }
            auto save = [&](Image &image, const std::string &name) {
                ok &= ExportImage(image, (grid / name).string().c_str());
                UnloadImage(image);
            };

            Image portrait = GenImageColor(600, 900, BLACK); // the library's capsule: the monks under the logo
            drawCover(portrait, clouds, Rectangle{0, 0, 600, 900}, 0.45f, 0.0f);
            shade(portrait, 70.0f / 255.0f, 30.0f / 255.0f);
            Image kungLao = fitted(lao, 0, 585), liuKang = fitted(liu, 0, 600);
            drawAt(portrait, kungLao, 290 - kungLao.width, 900 - kungLao.height);
            drawAt(portrait, liuKang, 310, 900 - liuKang.height);
            UnloadImage(kungLao);
            UnloadImage(liuKang);
            Image big = fitted(logo, 540, 0);
            drawAt(portrait, big, (600 - big.width) / 2, 36);
            UnloadImage(big);
            save(portrait, base + "p.png");

            Image wide = GenImageColor(920, 430, BLACK); // the wide capsule: the scene and the logo
            drawCover(wide, scene, Rectangle{0, 0, 920, 430}, 0.5f, 0.5f);
            shade(wide, 90.0f / 255.0f, 60.0f / 255.0f);
            Image middle = fitted(logo, 500, 0);
            drawAt(wide, middle, (920 - middle.width) / 2, (430 - middle.height) / 2);
            UnloadImage(middle);
            save(wide, base + ".png");

            Image hero = GenImageColor(1920, 620, BLACK); // behind the game's page; Steam lays the logo over it
            drawCover(hero, scene, Rectangle{0, 0, 1920, 620}, 0.5f, 0.45f);
            save(hero, base + "_hero.png");

            Image mark = fitted(logo, 1200, 0); // the title screen's logo, transparent around it
            save(mark, base + "_logo.png");
        }
        for (Image *image : {&scene, &logo, &liu, &lao, &courtyard, &clouds})
            if (image->data)
                UnloadImage(*image);
        return found;
    }

    std::filesystem::path packBackdrop()
    {
        std::error_code error;
        const std::filesystem::path pack = g_app.paths.root / "Packs" / "replacements";
        if (std::filesystem::is_directory(pack, error))
            for (const auto &entry : std::filesystem::directory_iterator(pack, error))
                if (entry.path().filename().string().rfind("4c912549c69df556-", 0) == 0 && entry.path().extension() == ".png")
                    return entry.path();
        return {};
    }

    // The artwork Steam shows for the shortcut, made here from the port's logo, its lettering and (when the HD pack is
    // in Packs) the game's misty temples; written into config\grid named after the shortcut's id.
    bool writeSteamArtwork(const std::filesystem::path &grid, uint32_t id, std::string &error)
    {
        std::error_code code;
        std::filesystem::create_directories(grid, code);
        {
            bool written = true;
            if (writeGameArtwork(grid, std::to_string(id), written))
            {
                // the logo's place over the hero picture, as the user set it in Steam (Steam keeps it in <id>.json)
                std::ofstream json(grid / (std::to_string(id) + ".json"), std::ios::binary);
                json << R"({"nVersion":1,"logoPosition":{"pinnedPosition":"BottomLeft","nWidthPct":90,"nHeightPct":100}})";
                written &= static_cast<bool>(json);
                if (!written)
                    error = "the pictures could not be written to " + grid.string();
                return written;
            }
        }
        // without the HD pack: the port's logo and its lettering
        Image logo = logoImage();
        if (!logo.data)
        {
            error = "the logo could not be read";
            return false;
        }
        ImageFormat(&logo, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        Image backdrop{};
        if (const std::filesystem::path picture = packBackdrop(); !picture.empty())
            backdrop = LoadImage(picture.string().c_str());
        if (backdrop.data)
            ImageFormat(&backdrop, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        const std::string cinzel = launcher::resourceBytes(L"CINZEL");
        Font font = cinzel.empty() ? GetFontDefault()
                                   : LoadFontFromMemory(".ttf", reinterpret_cast<const unsigned char *>(cinzel.data()), static_cast<int>(cinzel.size()), 160, nullptr, 0);

        auto background = [&](int w, int h) {
            Image image = GenImageGradientLinear(w, h, 0, Color{58, 14, 14, 255}, Color{21, 21, 23, 255});
            if (backdrop.data)
            {
                drawCover(image, backdrop, Rectangle{0, 0, static_cast<float>(w), static_cast<float>(h)});
                ImageColorBrightness(&image, -45);
                ImageColorTint(&image, Color{255, 225, 215, 255});
            }
            return image;
        };
        auto title = [&](Image &image, float x, float y, float size) {
            ImageDrawTextEx(&image, font, "WUSHI RECOMP", Vector2{x + 3, y + 3}, size, size * 0.05f, Color{0, 0, 0, 200});
            ImageDrawTextEx(&image, font, "WUSHI RECOMP", Vector2{x, y}, size, size * 0.05f, Color{236, 230, 218, 255});
        };
        auto centredTitle = [&](Image &image, float y, float size) {
            const Vector2 measure = MeasureTextEx(font, "WUSHI RECOMP", size, size * 0.05f);
            title(image, (image.width - measure.x) * 0.5f, y, size);
        };
        const Rectangle logoSource{0, 0, static_cast<float>(logo.width), static_cast<float>(logo.height)};
        bool ok = true;
        auto save = [&](Image &image, const std::string &name) {
            ok &= ExportImage(image, (grid / name).string().c_str());
            UnloadImage(image);
        };
        const std::string base = std::to_string(id);

        Image portrait = background(600, 900); // the library's capsule
        ImageDraw(&portrait, logo, logoSource, Rectangle{80, 150, 440, 440}, WHITE);
        centredTitle(portrait, 640, 56);
        save(portrait, base + "p.png");

        Image wide = background(920, 430); // the wide capsule
        ImageDraw(&wide, logo, logoSource, Rectangle{40, 45, 340, 340}, WHITE);
        title(wide, 400, 180, 54);
        save(wide, base + ".png");

        Image hero = background(1920, 620); // behind the game's page; Steam lays the logo over it
        save(hero, base + "_hero.png");

        Image mark = GenImageColor(1200, 400, BLANK); // the logo over the hero
        ImageDraw(&mark, logo, logoSource, Rectangle{0, 0, 400, 400}, WHITE);
        title(mark, 430, 140, 88);
        save(mark, base + "_logo.png");

        if (!cinzel.empty())
            UnloadFont(font);
        UnloadImage(logo);
        if (backdrop.data)
            UnloadImage(backdrop);
        if (!ok)
            error = "the pictures could not be written to " + grid.string();
        return ok;
    }

    void steamPage()
    {
        heading("Steam");
        if (!g_steam.read)
        {
            g_steam.read = true;
            g_steam.folder = steam::steamFolder();
            g_steam.users = steam::users(g_steam.folder); // the account signed in last first
        }
        if (GetTime() - g_steam.runningAt > 2.0)
        {
            g_steam.running = steam::steamRunning();
            g_steam.runningAt = GetTime();
        }
        note("Adds the game to your Steam library with its name, icon, banner and logo. Steam starts it through this "
             "launcher, so the overlay, the controller settings and Big Picture work as with any game.");
        ImGui::Spacing();
        if (g_steam.folder.empty() || g_steam.users.empty())
        {
            ImGui::TextUnformatted(g_steam.folder.empty() ? "Steam is not installed." : "Sign in to Steam once first.");
            return;
        }
        const std::filesystem::path config = g_steam.folder / "userdata" / g_steam.users.front().id / "config";
        const std::filesystem::path shortcuts = config / "shortcuts.vdf";
        steam::Node root;
        const bool readable = steam::readFile(shortcuts, root);
        const bool added = readable && steam::has(root, kSteamName);
        if (!readable)
            ImGui::TextColored(kGold, "Steam's list of shortcuts is damaged; the launcher leaves it alone.");
        else if (added)
            ImGui::TextUnformatted("The game is in your Steam library.");
        // writes the change into Steam's files (Steam closed)
        auto apply = [&](SteamView::Change change) {
            std::string error;
            if (change == SteamView::Change::Remove)
            {
                steam::remove(root, kSteamName);
                setStatus(steam::writeFile(shortcuts, root, g_app.paths.root / "saves" / "backups", error) ? "Removed from Steam."
                                                                                                       : "Not removed: " + error + ".");
                return true;
            }
            const std::filesystem::path exe = launcher::launcherFolder() / launcher::kProfile.launcherExe;
            steam::Shortcut shortcut;
            shortcut.name = kSteamName;
            shortcut.exe = "\"" + exe.u8string() + "\"";
            shortcut.startDir = "\"" + exe.parent_path().u8string() + "\"";
            shortcut.icon = exe.u8string();
            shortcut.launchOptions = "--play";
            // the first launcher's shortcut, named WuShi Recomp, and its pictures go
            if (steam::remove(root, kOldSteamName))
            {
                const std::string old = std::to_string(steam::shortcutId(shortcut.exe, kOldSteamName));
                std::error_code code;
                for (const char *suffix : {"p.png", ".png", "_hero.png", "_logo.png"})
                    std::filesystem::remove(config / "grid" / (old + suffix), code);
            }
            const uint32_t id = steam::addOrUpdate(root, shortcut);
            if (!steam::writeFile(shortcuts, root, g_app.paths.root / "saves" / "backups", error))
            {
                setStatus("Not added: " + error + ".");
                return false;
            }
            if (!writeSteamArtwork(config / "grid", id, error))
                setStatus("Added, without artwork: " + error + ".");
            else if (!hdPackPictures())
                setStatus("Added to Steam with the launcher's pictures: the game's own come from the HD pack (Mods page), "
                          "and are put in Steam once it is downloaded.");
            else
                setStatus("Added to Steam with its name, icon, banner and logo.");
            return true;
        };

        // a change waiting for Steam to close
        if (g_steam.pending != SteamView::Change::None)
        {
            const bool open = steam::steamRunning();
            if (!open)
            {
                const SteamView::Change change = g_steam.pending;
                g_steam.pending = SteamView::Change::None;
                steam::Node fresh; // Steam may have written the file as it closed
                if (steam::readFile(shortcuts, fresh))
                    root = fresh;
                if (apply(change))
                    steam::openLibrary();
                g_steam.running = false;
            }
            else if (GetTime() - g_steam.closingSince > 60.0)
            {
                g_steam.pending = SteamView::Change::None;
                setStatus("Steam did not close; nothing was changed. Close it yourself and try again.");
            }
            else
            {
                ImGui::TextColored(kGold, "Waiting for Steam to close...");
                return;
            }
        }

        // with Steam open: ask to restart it; with Steam closed: write, then offer the library
        auto change = [&](SteamView::Change what) {
            if (steam::steamRunning())
            {
                if (!launcher::askYesNo("Restart Steam", "Steam is open. To change its library, the launcher closes Steam, "
                                                         "makes the change and opens Steam again on the library.\n\nRestart Steam now?"))
                    return;
                if (!steam::shutdownSteam(g_steam.folder))
                {
                    setStatus("Steam could not be asked to close; close it yourself and try again.");
                    return;
                }
                g_steam.pending = what;
                g_steam.closingSince = GetTime();
                setStatus("Closing Steam...");
                return;
            }
            if (apply(what) && what == SteamView::Change::Add &&
                launcher::askYesNo("Open Steam", "The game is in your Steam library. Open Steam's library now?"))
                steam::openLibrary();
        };

        ImGui::Spacing();
        ImGui::BeginDisabled(!readable);
        if (ImGui::Button(added ? "Update in Steam" : "Add to Steam", ImVec2(180.0f, 0.0f)))
            change(SteamView::Change::Add);
        if (added)
        {
            ImGui::SameLine();
            if (ImGui::Button("Remove from Steam") && launcher::askYesNo("Remove from Steam", "Remove the game from your Steam library?"))
                change(SteamView::Change::Remove);
        }
        ImGui::EndDisabled();
        if (g_steam.running)
            note("Steam is open: it is closed and opened again for the change.");
    }

    // After the HD pack is installed: the game's Steam pictures (when it is in Steam) are made again from the pack.
    // Steam reads its pictures when it starts: with Steam open, it is restarted (asked first) as for a change of the
    // library (the Add change writes the shortcut and the pictures again).
    void refreshSteamArtwork()
    {
        const std::filesystem::path folder = steam::steamFolder();
        const std::vector<steam::User> users = steam::users(folder);
        if (folder.empty() || users.empty())
            return;
        const std::filesystem::path config = folder / "userdata" / users.front().id / "config";
        steam::Node root;
        if (!steam::readFile(config / "shortcuts.vdf", root) || !steam::has(root, kSteamName))
            return;
        if (steam::steamRunning())
        {
            if (!launcher::askYesNo("Steam pictures", "The HD pack is installed: the game's pictures in Steam can now come from "
                                                      "it. Steam shows new pictures after it starts again.\n\nRestart Steam now?"))
            {
                setStatus("The game's Steam pictures are changed on Steam's page here (Update in Steam).");
                return;
            }
            if (!steam::shutdownSteam(folder))
            {
                setStatus("Steam could not be asked to close; use Update in Steam after closing it.");
                return;
            }
            g_steam.folder = folder;
            g_steam.read = false;
            g_steam.pending = SteamView::Change::Add;
            g_steam.closingSince = GetTime();
            setStatus("Closing Steam...");
            return;
        }
        const std::string exe = "\"" + (launcher::launcherFolder() / launcher::kProfile.launcherExe).u8string() + "\"";
        std::string error;
        if (writeSteamArtwork(config / "grid", steam::shortcutId(exe, kSteamName), error))
            setStatus("The HD pack is installed; the game's pictures in Steam now come from it.");
    }

    // ---- frame ------------------------------------------------------------------------------------------------------

    void banner(float width)
    {
        const float height = 112.0f;
        ImDrawList *draw = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        if (g_app.hasBackdrop)
        {
            // a band of the picture (2:1) across the banner, darker on the left where the text is
            const float band = height / width * 2.0f;
            const float centre = 0.62f;
            draw->AddImage(static_cast<ImTextureID>(g_app.backdrop.id), origin, ImVec2(origin.x + width, origin.y + height),
                           ImVec2(0.0f, centre - band * 0.5f), ImVec2(1.0f, centre + band * 0.5f));
            draw->AddRectFilledMultiColor(origin, ImVec2(origin.x + width, origin.y + height), ImGui::GetColorU32(ImVec4(0.06f, 0.03f, 0.03f, 0.92f)),
                                          ImGui::GetColorU32(ImVec4(0.06f, 0.03f, 0.03f, 0.35f)), ImGui::GetColorU32(ImVec4(0.06f, 0.03f, 0.03f, 0.55f)),
                                          ImGui::GetColorU32(ImVec4(0.06f, 0.03f, 0.03f, 0.95f)));
        }
        else
            draw->AddRectFilledMultiColor(origin, ImVec2(origin.x + width, origin.y + height), ImGui::GetColorU32(ImVec4(0.22f, 0.05f, 0.05f, 1.0f)),
                                          ImGui::GetColorU32(kInk), ImGui::GetColorU32(kInk), ImGui::GetColorU32(ImVec4(0.16f, 0.04f, 0.04f, 1.0f)));
        draw->AddLine(ImVec2(origin.x, origin.y + height - 1.0f), ImVec2(origin.x + width, origin.y + height - 1.0f), ImGui::GetColorU32(kGold), 2.0f);

        float x = 24.0f;
        if (g_app.hasLogo)
        {
            ImGui::SetCursorScreenPos(ImVec2(origin.x + x, origin.y + 8.0f));
            rlImGuiImageSize(&g_app.logo, 96, 96);
            x += 96.0f + 18.0f;
        }
        ImGui::SetCursorScreenPos(ImVec2(origin.x + x, origin.y + 20.0f));
        ImGui::PushFont(g_fonts.title, 38.0f);
        ImGui::TextColored(kText, "WuShi Recomp");
        ImGui::PopFont();
        ImGui::SetCursorScreenPos(ImVec2(origin.x + x + 2.0f, origin.y + 68.0f));
        ImGui::TextColored(kDim, "MKSM for PC  -  a static recompilation of the PAL PS2 disc");

        // Play, on the right
        const ImVec2 play(190.0f, 56.0f);
        ImGui::SetCursorScreenPos(ImVec2(origin.x + width - play.x - 28.0f, origin.y + 16.0f));
        ImGui::PushStyleColor(ImGuiCol_Button, kRed);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kRedHot);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.75f, 0.10f, 0.12f, 1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
        ImGui::PushFont(g_fonts.title, 30.0f);
        const bool canPlay = g_app.gameReady && !g_app.paths.runner.empty() && g_app.installer.state() != launcher::Installer::State::Running;
        ImGui::BeginDisabled(!canPlay);
        if (ImGui::Button("PLAY", play))
        {
            std::string error;
            if (g_app.settings.get("launcher.close_on_play") == "1" && g_app.settings.get("launcher.reopen_after_game") != "0")
            {
                // hidden while the game runs, back when it closes (the main loop)
                g_gameRun.start(g_app.paths);
                SetWindowState(FLAG_WINDOW_HIDDEN);
            }
            else if (launcher::startGame(g_app.paths, error))
            {
                setStatus("The game is starting...");
                if (g_app.settings.get("launcher.close_on_play") == "1")
                    g_app.quit = true;
            }
            else
                setStatus(error);
        }
        ImGui::EndDisabled();
        ImGui::PopFont();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(3);
        ImGui::SetCursorScreenPos(ImVec2(origin.x + width - play.x - 28.0f, origin.y + 16.0f + play.y + 6.0f));
        if (g_app.paths.runner.empty())
            ImGui::TextColored(kGold, "Download the game in Updates");
        else if (!g_app.gameReady)
            ImGui::TextColored(kGold, "Install the game files first");
        else
            ImGui::TextColored(kDim, "Ready to play");

        ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + height));
    }

    void frame()
    {
        const ImGuiViewport *viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->Pos);
        ImGui::SetNextWindowSize(viewport->Size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::Begin("launcher", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::PopStyleVar();
        banner(viewport->Size.x);

        ImGui::SetCursorPos(ImVec2(20.0f, ImGui::GetCursorPosY() + 8.0f));
        ImGui::BeginGroup();
        const float footer = 30.0f;
        ImGui::BeginChild("pages", ImVec2(viewport->Size.x - 40.0f, viewport->Size.y - ImGui::GetCursorPosY() - footer), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoBackground);
        if (ImGui::BeginTabBar("tabs"))
        {
            struct Page
            {
                const char *name;
                void (*draw)();
            };
            static const Page kPages[] = {{"Graphics", graphicsPage}, {"Sound", soundPage},     {"Game", gamePage},
                                          {"Controls", controlsPage},
                                          {"Saves", savesPage},       {"Mods & HD", modsPage},  {"Updates", updatesPage},
                                          {"Steam", steamPage},       {"Game files", gameFilesPage}};
            // on the first start without game files, the Game files tab opens first
            static bool first = true;
            for (const Page &page : kPages)
            {
                // a game without a save format has neither saved games nor sound settings in its save file
                if (!launcher::kProfile.saveFormat && (page.draw == savesPage || page.draw == soundPage))
                    continue;
                ImGuiTabItemFlags flags = 0;
                if (first && (g_app.startPage.empty() ? !g_app.gameReady && page.draw == gameFilesPage : g_app.startPage == page.name))
                    flags |= ImGuiTabItemFlags_SetSelected;
                // a Steam change waiting for Steam to close is carried out by the Steam page: it stays open meanwhile
                if (g_steam.pending != SteamView::Change::None && page.draw == steamPage)
                    flags |= ImGuiTabItemFlags_SetSelected;
                if (g_openUpdatesPage && page.draw == updatesPage)
                {
                    flags |= ImGuiTabItemFlags_SetSelected;
                    g_openUpdatesPage = false;
                }
                if (ImGui::BeginTabItem(page.name, nullptr, flags))
                {
                    ImGui::BeginChild("page", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
                    ImGui::Dummy(ImVec2(0.0f, 2.0f));
                    ImGui::Indent(8.0f);
                    page.draw();
                    ImGui::Unindent(8.0f);
                    ImGui::EndChild();
                    ImGui::EndTabItem();
                }
            }
            first = false;
            ImGui::EndTabBar();
        }
        ImGui::EndChild();
        ImGui::EndGroup();

        // the foot: the last message, the settings file
        ImGui::SetCursorPos(ImVec2(20.0f, viewport->Size.y - footer + 6.0f));
        if (!g_app.status.empty() && GetTime() - g_app.statusTime < 8.0)
            ImGui::TextColored(kGold, "%s", g_app.status.c_str());
        else
            ImGui::TextColored(kDim, "Settings: %s", g_app.settings.file().string().c_str());

        // the game crashed (logs\crash.txt, written by the game): asked once; with a token built in, sent to GitHub's
        // issues by the player's choice (launcher.crash_reports: ask, always, never; the user, 2026-12-20)
        pollPost();
        static double crashChecked = -100.0;
        const std::string crashReports = g_app.settings.get("launcher.crash_reports");
        if (GetTime() - crashChecked > 2.0 && !ImGui::IsPopupOpen("The game stopped") && !g_report.crash && !posting() &&
            !g_post.crashTried)
        {
            crashChecked = GetTime();
            if (!support::crashLog(g_app.paths).empty() && !launcher::gameRunning())
            {
                if (issues::available() && crashReports == "always")
                    sendCrashReport();
                else if (!issues::available() || crashReports != "never")
                    ImGui::OpenPopup("The game stopped");
            }
        }
        if (ImGui::BeginPopupModal("The game stopped", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::TextUnformatted("The game stopped with an error last time it ran.");
            if (issues::available())
            {
                ImGui::TextUnformatted("Send a crash report to the project's GitHub issues? It holds the versions, the");
                ImGui::TextUnformatted("settings, the crash and the game's output, with your folders and names taken out;");
                ImGui::TextUnformatted("issues are public. Add details lets you say what you were doing.");
                ImGui::Spacing();
                if (ImGui::Button("Send", ImVec2(110.0f, 0.0f)))
                {
                    sendCrashReport();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Always send", ImVec2(130.0f, 0.0f)))
                {
                    g_app.settings.set("launcher.crash_reports", "always");
                    saveSettings();
                    sendCrashReport();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
            }
            else
            {
                ImGui::TextUnformatted("A report on GitHub, with a support report (your folders and names taken out),");
                ImGui::TextUnformatted("helps to find why. Nothing is sent by the launcher.");
                ImGui::Spacing();
            }
            if (ImGui::Button(issues::available() ? "Add details" : "Report the problem",
                              ImVec2(issues::available() ? 130.0f : 220.0f, 0.0f)))
            {
                openReport(0);
                g_report.crash = true; // its report holds the crash: moved aside once the form closes
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Not now", ImVec2(120.0f, 0.0f)))
            {
                support::dismissCrash(g_app.paths);
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        reportForm();

        // a disc image placed in the games folder while the game is not installed: asked once per image
        static double scanned = -100.0;
        static std::vector<std::filesystem::path> asked;
        static std::filesystem::path found;
        if (!g_app.gameReady && g_app.installer.state() != launcher::Installer::State::Running && GetTime() - scanned > 3.0)
        {
            scanned = GetTime();
            for (const std::filesystem::path &image : discImages())
                if (std::find(asked.begin(), asked.end(), image) == asked.end())
                {
                    asked.push_back(image);
                    found = image;
                    ImGui::OpenPopup("Game found");
                    break;
                }
        }
        if (ImGui::BeginPopupModal("Game found", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::Text("The disc image %s was found in the games folder.", found.filename().string().c_str());
            ImGui::TextUnformatted("Install the game from it now?");
            ImGui::Spacing();
            if (ImGui::Button("Install", ImVec2(120.0f, 0.0f)))
            {
                startInstall(found);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Not now", ImVec2(120.0f, 0.0f)))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

        // after an install: the disc image is no longer needed, delete it? (Keep it is the default)
        if (g_discImage.askAfterInstall && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
        {
            g_discImage.askAfterInstall = false;
            ImGui::OpenPopup("Disc image");
        }
        if (ImGui::BeginPopupModal("Disc image", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::Text("The game is installed. Delete the disc image %s to free %s?",
                        g_discImage.image.filename().u8string().c_str(), gigabytes(g_discImage.bytes).c_str());
            ImGui::TextUnformatted("The game no longer needs it. You can also delete it later, on the Game files page.");
            ImGui::Spacing();
            const bool keep = ImGui::Button("Keep it", ImVec2(120.0f, 0.0f));
            ImGui::SetItemDefaultFocus();
            if (keep)
                ImGui::CloseCurrentPopup();
            ImGui::SameLine();
            if (ImGui::Button("Delete it", ImVec2(120.0f, 0.0f)))
            {
                deleteDiscImage();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        // the start's check found a new release: asked once per start, unless the player chose Never remind me (the
        // Updates page turns the question on again)
        static bool askedUpdate = false;
        if (!askedUpdate && g_updater.state() == updates::Updater::State::Available &&
            !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
        {
            askedUpdate = true;
            if (g_app.settings.get("launcher.update_reminders") != "0")
                ImGui::OpenPopup("Update available");
        }
        if (ImGui::BeginPopupModal("Update available", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            const updates::Release release = g_updater.release();
            const size_t files = g_updater.pending().size();
            const bool firstDownload = updates::readInstalled(g_app.paths.root).checksum.empty() && g_app.paths.runner.empty();
            if (firstDownload)
                ImGui::Text("The game's files are not downloaded yet (%s).", release.tag.c_str());
            else
                ImGui::Text("A new version is out: %s (this launcher is %s).", release.tag.c_str(), launcher::kVersion);
            ImGui::Text("%zu file%s to download, %s.", files, files == 1 ? "" : "s", megabytes(g_updater.pendingBytes()).c_str());
            ImGui::Spacing();
            if (ImGui::Button(firstDownload ? "Download" : "Update", ImVec2(150.0f, 0.0f)))
            {
                g_updater.install(g_app.paths.root);
                g_openUpdatesPage = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Remind me later", ImVec2(150.0f, 0.0f)))
                ImGui::CloseCurrentPopup();
            ImGui::SameLine();
            if (ImGui::Button("Never remind me", ImVec2(150.0f, 0.0f)))
            {
                g_app.settings.set("launcher.update_reminders", "0");
                saveSettings();
                setStatus("The launcher no longer asks about new versions; the Updates page can turn it on again.");
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::End();
    }

    void findLanguages()
    {
        const auto scan = [](const char *name, std::vector<std::string> &found) {
            std::error_code error;
            const std::filesystem::path folder = g_app.paths.root / "Packs" / name;
            if (!std::filesystem::is_directory(folder, error))
                return;
            for (const auto &entry : std::filesystem::directory_iterator(folder, error))
                if (entry.path().extension() == ".txt")
                    found.push_back(entry.path().stem().string());
            std::sort(found.begin(), found.end());
        };
        scan("lang", g_app.languages);
        scan("subtitles", g_app.subtitles);
    }
}

// launcher [--page <tab name>]
int main(int argc, char **argv)
{
    bool play = false;
    std::filesystem::path steamArt; // --steam-art <folder>: writes the Steam pictures there and quits (a check)
    bool updateNow = false;         // --update-now: checks for an update and installs it, without the window
    for (int i = 1; i < argc; ++i)
    {
        if (std::string(argv[i]) == "--update-now")
            updateNow = true;
        else if (std::string(argv[i]) == "--steam-art" && i + 1 < argc)
            steamArt = std::filesystem::u8path(argv[++i]);
        if (std::string(argv[i]) == "--page" && i + 1 < argc)
            g_app.startPage = argv[++i];
        else if (std::string(argv[i]) == "--play")
            play = true;
    }
    g_app.paths = launcher::findPaths(launcher::launcherFolder());
    // a launcher started alone (downloaded to the Desktop, say) moves into a folder of its own first
    if (!play && !updateNow && steamArt.empty() && g_app.paths.root == launcher::launcherFolder() && launcher::moveIntoOwnFolder("WuShi Recomp"))
        return 0;
    {
        // the folders around it, and the file the settings go in; the copy an update replaced
        std::error_code error;
        for (const char *folder : {"games", "Packs", "saves", "logs"})
            std::filesystem::create_directories(g_app.paths.root / folder, error);
        std::filesystem::remove(launcher::launcherFolder() / (std::string(launcher::kProfile.launcherExe) + ".old"), error);
        // v0.1.0 put the game's program and DLLs beside the launcher; since v0.1.1 they are in bin\: once bin holds
        // the program, the old copies of the same names go
        const std::filesystem::path bin = launcher::launcherFolder() / "bin";
        if (std::filesystem::is_regular_file(bin / "ps2EntryRunner.exe", error))
            for (const auto &entry : std::filesystem::directory_iterator(bin, error))
            {
                const std::filesystem::path old = launcher::launcherFolder() / entry.path().filename();
                const std::string extension = entry.path().extension().string();
                if ((extension == ".exe" || extension == ".dll") && std::filesystem::is_regular_file(old, error))
                    std::filesystem::remove(old, error);
            }
    }
    if (updateNow)
    {
        g_updater.check(g_app.paths.root);
        while (g_updater.state() == updates::Updater::State::Checking)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (g_updater.state() == updates::Updater::State::Available)
        {
            std::printf("release %s (checksum %s): %zu files, %llu bytes to download\n", g_updater.release().tag.c_str(),
                        g_updater.checksum().c_str(), g_updater.pending().size(), static_cast<unsigned long long>(g_updater.pendingBytes()));
            for (const updates::FileEntry &file : g_updater.pending())
                std::printf("  %s\n", file.path.c_str());
            g_updater.install(g_app.paths.root);
            while (g_updater.state() == updates::Updater::State::Downloading)
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        static const char *kStates[] = {"idle", "checking", "up to date", "available", "no release", "downloading", "installed", "failed"};
        const updates::Installed installed = updates::readInstalled(g_app.paths.root);
        if (!installed.checksum.empty())
            std::printf("installed: %s, checksum %s\n", installed.tag.c_str(), installed.checksum.c_str());
        std::printf("updater: %s%s%s\n", kStates[static_cast<int>(g_updater.state())], g_updater.error().empty() ? "" : ": ",
                    g_updater.error().c_str());
        return g_updater.state() == updates::Updater::State::Failed ? 1 : 0;
    }
    g_app.settings.load(g_app.paths.settings);
    {
        std::error_code error;
        if (!std::filesystem::exists(g_app.paths.settings, error))
            g_app.settings.save();
    }
    refreshGame();
    findLanguages();
    if (play)
    {
        // Steam's start: the game at once, the launcher waiting for it to close; then the window, when it cannot start
        // or when the launcher opens again after the game (launcher.reopen_after_game)
        std::string error;
        if (launcher::startGame(g_app.paths, error, true))
        {
            if (g_app.settings.get("launcher.reopen_after_game") == "0")
                return 0;
        }
        else
            setStatus(error);
    }

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT | FLAG_WINDOW_HIGHDPI |
                   (steamArt.empty() ? 0u : static_cast<unsigned>(FLAG_WINDOW_HIDDEN)));
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(1040, 680, "WuShi Recomp Launcher");
    if (!steamArt.empty())
    {
        std::string error;
        const bool ok = writeSteamArtwork(steamArt, 1u, error);
        std::printf("%s\n", ok ? "written" : error.c_str());
        CloseWindow();
        return ok ? 0 : 1;
    }
    SetWindowMinSize(900, 600);
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);

    {
        Image image = logoImage();
        if (image.data)
        {
            ImageResize(&image, 256, 256);
            SetWindowIcon(image);
            g_app.logo = LoadTextureFromImage(image);
            SetTextureFilter(g_app.logo, TEXTURE_FILTER_BILINEAR);
            g_app.hasLogo = g_app.logo.id != 0;
            UnloadImage(image);
        }
    }

    // the banner's backdrop: the misty temples of the game's sky, from the HD pack in Packs\replacements when it is
    // there (by its texture hash); the port ships no picture of the game
    {
        std::error_code error;
        const std::filesystem::path pack = g_app.paths.root / "Packs" / "replacements";
        if (std::filesystem::is_directory(pack, error))
            for (const auto &entry : std::filesystem::directory_iterator(pack, error))
                if (entry.path().filename().string().rfind("4c912549c69df556-", 0) == 0 && entry.path().extension() == ".png")
                {
                    Image image = LoadImage(entry.path().string().c_str());
                    if (image.data)
                    {
                        ImageResize(&image, 1600, 800);
                        g_app.backdrop = LoadTextureFromImage(image);
                        SetTextureFilter(g_app.backdrop, TEXTURE_FILTER_BILINEAR);
                        g_app.hasBackdrop = g_app.backdrop.id != 0;
                        UnloadImage(image);
                    }
                    break;
                }
    }

    rlImGuiBeginInitImGui();
    loadFonts();
    applyStyle();
    rlImGuiEndInitImGui();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImGui::GetIO().IniFilename = nullptr;

    g_updater.check(g_app.paths.root); // the newest release, in the background
    launcher::Installer::State lastState = launcher::Installer::State::Idle;
    updates::Updater::State lastUpdate = updates::Updater::State::Idle;
    while (!WindowShouldClose() && !g_app.quit)
    {
        // the game started from Play is running: the window stays hidden; when it closes, the launcher shows again
        if (IsWindowState(FLAG_WINDOW_HIDDEN))
        {
            if (g_gameRun.running)
            {
                PollInputEvents();
                WaitTime(0.25);
                continue;
            }
            ClearWindowState(FLAG_WINDOW_HIDDEN);
            SetWindowFocused();
            std::lock_guard<std::mutex> lock(g_gameRun.mutex);
            setStatus(g_gameRun.error.empty() ? std::string("The game has closed.") : g_gameRun.error);
            g_gameRun.error.clear();
        }
        // an install that ends: the game folder is checked again, the image kept for the game's sector reads
        const launcher::Installer::State state = g_app.installer.state();
        if (state != lastState && state == launcher::Installer::State::Done)
        {
            refreshGame();
            g_app.settings.set("game.iso", g_app.chosenImage.u8string());
            saveSettings();
            setStatus(g_app.installer.message());
            checkDiscImage(true); // the image may now be deleted: asked once
            g_discImage.askAfterInstall = !g_discImage.image.empty() && g_discImage.mapVerified;
        }
        else if (state != lastState && state == launcher::Installer::State::Failed)
            setStatus(g_app.installer.message());
        lastState = state;
        checkDiscImage(); // an install without its disc map gets one while its image is here
        // an update that put the game's program in place
        if (g_updater.state() != lastUpdate && g_updater.state() == updates::Updater::State::Installed)
            g_app.paths.runner = launcher::findRunner(g_app.paths.root, launcher::launcherFolder());
        lastUpdate = g_updater.state();
        // the HD pack just installed
        static HdDownload::State lastHd = HdDownload::State::Idle;
        if (g_hd.state != lastHd && g_hd.state == HdDownload::State::Done)
        {
            refreshSteamArtwork();
            g_hdCache.launch(HdCacheJob::Phase::Building); // its pictures made ready for the GPU at once
        }
        lastHd = g_hd.state;
        // the subtitles just installed: the Subtitles row lists them
        static HdDownload::State lastSubtitles = HdDownload::State::Idle;
        if (g_subtitles.state != lastSubtitles && g_subtitles.state == HdDownload::State::Done)
        {
            g_app.languages.clear();
            g_app.subtitles.clear();
            findLanguages();
        }
        lastSubtitles = g_subtitles.state;

        BeginDrawing();
        ClearBackground(Color{21, 21, 23, 255});
        rlImGuiBegin();
        frame();
        rlImGuiEnd();
        EndDrawing();
    }

    rlImGuiShutdown();
    if (g_app.hasLogo)
        UnloadTexture(g_app.logo);
    if (g_app.hasBackdrop)
        UnloadTexture(g_app.backdrop);
    CloseWindow();
    return 0;
}
