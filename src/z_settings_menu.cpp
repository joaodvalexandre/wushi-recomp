// The PC settings menu (docs/QOL.md, section 1): a screen drawn by the port over the picture, in the runtime's overlay
// (patches/0076), on the window's thread. F2 opens and closes it for now; entries in the game's own Options and pause
// menus come next. While it is open the game sees no button pressed (mksm_live::holdGamePad) and Esc does not close
// the window. The display settings and the volume apply at once; the others are saved for the next start. Every
// change goes to settings.ini (z_settings.cpp) when the menu closes.
//
// raylib is reached without raylib.h and without declaring its functions: which files share this file's unity batch
// changes as files are added, and some include <windows.h> (z_discord_presence.cpp), whose names clash with raylib's
// (Rectangle, CloseWindow, DrawText...), others raylib.h itself (main.cpp), with which a declaration here on other
// types clashes. Each function is called through a name of its own that the linker resolves to raylib's
// (/alternatename), behind an inline wrapper in the namespace rl.
#include "host_stats.h"
#include "ps2_frame_counter.h"
#include "ps2_host_overlay.h"
#include "ps2_host_pacing.h"
#include "settings_file.h"
#include "settings_live.h"
#include "runtime/gs/gs_texture_replacements.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <system_error>
#include <vector>

namespace mksm_settings_menu
{
#ifdef DrawTextEx
#undef DrawTextEx // <windows.h>'s DrawTextExA/W
#endif
#define MKSM_RAYLIB(ret, name, params, args)                                                                           \
    extern "C" ret mksm_raylib_##name params;                                                                          \
    __pragma(comment(linker, "/alternatename:mksm_raylib_" #name "=" #name)) inline ret name params                    \
    {                                                                                                                  \
        return mksm_raylib_##name args;                                                                                \
    }

    namespace rl
    {
        struct Color
        {
            unsigned char r, g, b, a;
        };
        struct Vector2
        {
            float x, y;
        };
        struct Rectangle
        {
            float x, y, width, height;
        };
        struct Texture
        {
            unsigned int id;
            int width, height, mipmaps, format;
        };
        struct Font
        {
            int baseSize, glyphCount, glyphPadding;
            Texture texture;
            Rectangle *recs;
            void *glyphs;
        };

        MKSM_RAYLIB(bool, IsKeyPressed, (int key), (key))
        MKSM_RAYLIB(bool, IsKeyPressedRepeat, (int key), (key))
        MKSM_RAYLIB(bool, IsKeyDown, (int key), (key))
        MKSM_RAYLIB(void, SetExitKey, (int key), (key))
        MKSM_RAYLIB(bool, IsGamepadAvailable, (int gamepad), (gamepad))
        MKSM_RAYLIB(bool, IsGamepadButtonPressed, (int gamepad, int button), (gamepad, button))
        MKSM_RAYLIB(bool, IsGamepadButtonDown, (int gamepad, int button), (gamepad, button))
        MKSM_RAYLIB(float, GetGamepadAxisMovement, (int gamepad, int axis), (gamepad, axis))
        MKSM_RAYLIB(Vector2, GetMousePosition, (void), ())
        MKSM_RAYLIB(bool, IsMouseButtonPressed, (int button), (button))
        MKSM_RAYLIB(float, GetMouseWheelMove, (void), ())
        MKSM_RAYLIB(float, GetFrameTime, (void), ())
        MKSM_RAYLIB(void, DrawRectangleRec, (Rectangle rec, Color color), (rec, color))
        MKSM_RAYLIB(void, DrawRectangleRounded, (Rectangle rec, float roundness, int segments, Color color), (rec, roundness, segments, color))
        MKSM_RAYLIB(void, DrawRectangleRoundedLinesEx, (Rectangle rec, float roundness, int segments, float lineThick, Color color), (rec, roundness, segments, lineThick, color))
        MKSM_RAYLIB(int, GetCurrentMonitor, (void), ())
        MKSM_RAYLIB(int, GetMonitorRefreshRate, (int monitor), (monitor))
        MKSM_RAYLIB(void, DrawLineEx, (Vector2 start, Vector2 end, float thick, Color color), (start, end, thick, color))
        MKSM_RAYLIB(void, DrawTriangle, (Vector2 v1, Vector2 v2, Vector2 v3, Color color), (v1, v2, v3, color))
        MKSM_RAYLIB(Font, LoadFontEx, (const char *fileName, int fontSize, int *codepoints, int codepointCount), (fileName, fontSize, codepoints, codepointCount))
        MKSM_RAYLIB(bool, IsFontValid, (Font font), (font))
        MKSM_RAYLIB(Font, GetFontDefault, (void), ())
        MKSM_RAYLIB(void, SetTextureFilter, (Texture texture, int filter), (texture, filter))
        MKSM_RAYLIB(void, DrawTextEx, (Font font, const char *text, Vector2 position, float fontSize, float spacing, Color tint), (font, text, position, fontSize, spacing, tint))
        MKSM_RAYLIB(Vector2, MeasureTextEx, (Font font, const char *text, float fontSize, float spacing), (font, text, fontSize, spacing))
        MKSM_RAYLIB(void, SetMasterVolume, (float volume), (volume))
        MKSM_RAYLIB(bool, IsAudioDeviceReady, (void), ())
        MKSM_RAYLIB(void, ToggleBorderlessWindowed, (void), ())
        MKSM_RAYLIB(bool, IsWindowState, (unsigned int flag), (flag))
        MKSM_RAYLIB(void, ClearWindowState, (unsigned int flags), (flags))
        MKSM_RAYLIB(void, SetWindowState, (unsigned int flags), (flags))
        MKSM_RAYLIB(void, ToggleFullscreen, (void), ())
        MKSM_RAYLIB(bool, IsWindowFullscreen, (void), ())
        MKSM_RAYLIB(int, GetMonitorWidth, (int monitor), (monitor))
        MKSM_RAYLIB(int, GetMonitorHeight, (int monitor), (monitor))
        MKSM_RAYLIB(int, GetScreenWidth, (void), ())
        MKSM_RAYLIB(int, GetScreenHeight, (void), ())
        MKSM_RAYLIB(void, SetWindowSize, (int width, int height), (width, height))

        // raylib's values (raylib.h)
        enum Key
        {
            KEY_NULL = 0,
            KEY_SPACE = 32,
            KEY_A = 65,
            KEY_C = 67,
            KEY_D = 68,
            KEY_E = 69,
            KEY_Q = 81,
            KEY_S = 83,
            KEY_V = 86,
            KEY_W = 87,
            KEY_X = 88,
            KEY_Z = 90,
            KEY_ESCAPE = 256,
            KEY_ENTER = 257,
            KEY_TAB = 258,
            KEY_BACKSPACE = 259,
            KEY_RIGHT = 262,
            KEY_LEFT = 263,
            KEY_DOWN = 264,
            KEY_UP = 265,
            KEY_F2 = 291,
            KEY_F3 = 292,
            KEY_F4 = 293,
            KEY_F11 = 300,
            KEY_KP_0 = 320,
            KEY_KP_1 = 321,
            KEY_KP_ENTER = 335,
            KEY_LEFT_SHIFT = 340,
            KEY_RIGHT_SHIFT = 344,
        };
        enum GamepadButton
        {
            PAD_UP = 1,
            PAD_RIGHT = 2,
            PAD_DOWN = 3,
            PAD_LEFT = 4,
            PAD_TRIANGLE = 5,
            PAD_CIRCLE = 6,
            PAD_CROSS = 7,
            PAD_SQUARE = 8,
            PAD_START = 15,
            PAD_LAST = 17,
        };
        constexpr int kGamepadAxisLeftX = 0;
        constexpr int kGamepadAxisLeftY = 1;
        constexpr int kMouseLeft = 0;
        constexpr int kTextureFilterBilinear = 1;
        constexpr unsigned int kFlagBorderlessWindowedMode = 0x00008000;
        constexpr unsigned int kFlagWindowTopmost = 0x00001000;
    }

    namespace
    {
        constexpr int kGamepad = 0; // the runtime's (ps2_pad.cpp)

        // The game's look: dark lacquer, gold and blood red.
        constexpr rl::Color kShade{0, 0, 0, 150};
        constexpr rl::Color kPanel{20, 14, 11, 238};
        constexpr rl::Color kGold{214, 170, 82, 255};
        constexpr rl::Color kGoldDim{150, 116, 56, 255};
        constexpr rl::Color kText{236, 226, 204, 255};
        constexpr rl::Color kTextDim{160, 148, 128, 255};
        constexpr rl::Color kSelected{122, 22, 16, 225};
        constexpr rl::Color kHover{70, 20, 14, 160};

        struct Choice
        {
            std::string value; // as settings.ini holds it
            std::string label;
        };

        enum class Apply
        {
            Live,
            NextStart,
        };

        struct Row
        {
            const char *key;
            const char *label;
            const char *help;
            Apply apply;
            std::vector<Choice> choices;
            size_t current = 0;
            std::string startValue; // the value in force since the start, for "applies at the next start"
        };

        struct Menu
        {
            bool open = false;
            bool releasing = false; // closed, holding the game's input until the keys are let go
            float releaseTime = 0.0f;
            bool dirty = false;
            size_t selected = 0;
            std::vector<Row> rows;
            bool fontTried = false;
            rl::Font font{};
            bool haveFont = false;
            float stickRepeat = 0.0f;
            int stickDirection = 0;
            std::string status;
            float statusTime = 0.0f;
        };

        Menu &menu()
        {
            static Menu instance;
            return instance;
        }

        void buildRows()
        {
            std::vector<Row> &rows = menu().rows;
            rows.clear();
            rows.push_back({"display.aspect", "Aspect ratio",
                            "The shape of the picture. Wider than 4:3 widens the 3D view too.", Apply::Live,
                            {{"4:3", "4:3"}, {"16:10", "16:10"}, {"16:9", "16:9"}, {"21:9", "21:9"}, {"window", "Fill window"}}});
            rows.push_back({"display.fullscreen", "Fullscreen", "The window fills the monitor (F11).",
                            Apply::Live, {{"0", "Off"}, {"1", "On"}}});
            rows.push_back({"display.fullscreen_mode", "Fullscreen mode",
                            "Borderless: a window over the monitor, quick to switch away from. Exclusive: the game "
                            "takes the monitor. Other windows can come in front in both.",
                            Apply::Live, {{"borderless", "Borderless"}, {"exclusive", "Exclusive"}}});
            rows.push_back({"display.filter", "Scaling", "How the picture is scaled to the window.", Apply::Live,
                            {{"bilinear", "Smooth"}, {"nearest", "Sharp"}}});
            rows.push_back({"display.framerate", "Frame rate limit",
                            "How often the window draws. The game runs at 60 frames a second in every choice.",
                            Apply::Live, {{"60", "60"}, {"120", "120"}, {"240", "240"}, {"monitor", "Monitor"}, {"uncapped", "Uncapped"}}});
            rows.push_back({"display.supersampling", "Super-sampling",
                            "Draws the 3D at a higher resolution and scales it down. The GPU's work grows with it.",
                            Apply::Live, {{"1", "Off"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}, {"16", "16x"}}});
            rows.push_back({"display.resolution", "Resolution",
                            "2x draws the picture twice as wide and sharp, still woven from its two fields.",
                            Apply::Live, {{"1", "1x"}, {"2", "2x"}}});
            rows.push_back({"display.monitor", "Monitor", "The monitor the window opens on.", Apply::NextStart,
                            {{"0", "Automatic"}, {"1", "1 (primary)"}, {"2", "2"}, {"3", "3"}, {"4", "4"}}});

            for (Row &row : rows)
            {
                const std::string value = mksm_settings::value(row.key);
                row.startValue = value;
                row.current = 0;
                bool found = false;
                for (size_t i = 0; i < row.choices.size(); ++i)
                    if (row.choices[i].value == value)
                    {
                        row.current = i;
                        found = true;
                    }
                if (!found && !value.empty())
                {
                    row.choices.push_back({value, value}); // a value set by hand keeps its place
                    row.current = row.choices.size() - 1u;
                }
            }
        }

        void setFullscreen(bool on);

        void applyRow(const Row &row)
        {
            const std::string &value = row.choices[row.current].value;
            mksm_settings::setValue(row.key, value);
            menu().dirty = true;
            const std::string key = row.key;
            if (key == "display.aspect")
                mksm_live::applyAspect(value);
            else if (key == "display.fullscreen")
                setFullscreen(value == "1");
            else if (key == "display.fullscreen_mode")
                setFullscreen(mksm_settings::value("display.fullscreen") == "1");
            else if (key == "display.filter")
                mksm_live::applyFilter(value);
            else if (key == "display.framerate")
                mksm_live::applyFramerate(value);
            else if (key == "display.supersampling" || key == "display.resolution")
                mksm_live::applyPicture();
        }

        void change(Row &row, int step, bool wrap)
        {
            const int count = static_cast<int>(row.choices.size());
            int next = static_cast<int>(row.current) + step;
            if (wrap)
                next = (next % count + count) % count;
            else
                next = std::clamp(next, 0, count - 1);
            if (next == static_cast<int>(row.current))
                return;
            row.current = static_cast<size_t>(next);
            applyRow(row);
        }

        void setStatus(const std::string &text)
        {
            menu().status = text;
            menu().statusTime = 3.0f;
        }

        void openMenu()
        {
            Menu &m = menu();
            buildRows();
            m.open = true;
            m.releasing = false;
            m.selected = std::min(m.selected, m.rows.size()); // rows.size() is the Close button
            mksm_live::holdGamePad(true);
            rl::SetExitKey(rl::KEY_NULL);
            std::fprintf(stderr, "[mksm] settings menu opened\n");
        }

        void closeMenu()
        {
            Menu &m = menu();
            m.open = false;
            m.releasing = true;
            m.releaseTime = 0.0f;
            if (m.dirty)
            {
                const bool saved = mksm_settings::save();
                std::fprintf(stderr, "[mksm] settings %s %s\n", saved ? "saved to" : "could not be saved to",
                             mksm_settings::path().string().c_str());
                m.dirty = false;
            }
        }

        // The keys and buttons the game reads (ps2_pad.cpp): the game gets its input back once none is held, so that
        // the key that closed the menu is not seen as a press, and Esc does not close the window on the way out.
        bool gameInputHeld()
        {
            static const int keys[] = {rl::KEY_UP,     rl::KEY_DOWN,       rl::KEY_LEFT,        rl::KEY_RIGHT, rl::KEY_W,
                                       rl::KEY_A,      rl::KEY_S,          rl::KEY_D,           rl::KEY_X,     rl::KEY_SPACE,
                                       rl::KEY_C,      rl::KEY_ESCAPE,     rl::KEY_Z,           rl::KEY_KP_0,  rl::KEY_V,
                                       rl::KEY_KP_1,   rl::KEY_Q,          rl::KEY_E,           rl::KEY_ENTER, rl::KEY_TAB,
                                       rl::KEY_LEFT_SHIFT, rl::KEY_RIGHT_SHIFT, rl::KEY_KP_ENTER, rl::KEY_BACKSPACE};
            for (int key : keys)
                if (rl::IsKeyDown(key))
                    return true;
            if (rl::IsGamepadAvailable(kGamepad))
                for (int button = 1; button <= rl::PAD_LAST; ++button)
                    if (rl::IsGamepadButtonDown(kGamepad, button))
                        return true;
            return false;
        }

        const rl::Font &font()
        {
            Menu &m = menu();
            if (!m.fontTried)
            {
                m.fontTried = true;
                std::vector<int> codepoints;
                for (int c = 32; c < 127; ++c)
                    codepoints.push_back(c);
                for (int c = 160; c < 256; ++c)
                    codepoints.push_back(c);
                const char *windows = std::getenv("WINDIR");
                const std::string fonts = std::string(windows ? windows : "C:\\Windows") + "\\Fonts\\";
                for (const char *name : {"georgiab.ttf", "timesbd.ttf", "arialbd.ttf"})
                {
                    const std::string file = fonts + name;
                    if (!std::filesystem::exists(file))
                        continue;
                    m.font = rl::LoadFontEx(file.c_str(), 64, codepoints.data(), static_cast<int>(codepoints.size()));
                    if (rl::IsFontValid(m.font))
                    {
                        rl::SetTextureFilter(m.font.texture, rl::kTextureFilterBilinear);
                        m.haveFont = true;
                        break;
                    }
                }
                if (!m.haveFont)
                    m.font = rl::GetFontDefault();
            }
            return m.font;
        }

        bool inside(const rl::Rectangle &rect, rl::Vector2 point)
        {
            return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y &&
                   point.y < rect.y + rect.height;
        }

        void text(const char *value, float x, float y, float size, rl::Color color)
        {
            rl::DrawTextEx(font(), value, {std::round(x), std::round(y)}, size, size * 0.04f, color);
        }

        float textWidth(const char *value, float size) { return rl::MeasureTextEx(font(), value, size, size * 0.04f).x; }

        // Frame information for the frame-rate work (docs/QOL.md, section 2), a diagnostic of that phase, removed after
        // it: MKSM_FRAME_INFO=1 shows a panel in the window's top right corner, clear of the game's health bar (F3 hides
        // and shows it). The game's frames are its display buffer flips, timed on the host (patches/0079); the window's
        // are raylib's frame times. Game: the rate over the last second, the average frame time, the 1% low (the rate of
        // the slowest 1% of the last frames), the worst frame, the late frames (an interval over 1.5 vertical blanks, a
        // step the game lost) over the ring (about 8 s) and since the start, and the game's speed (it takes one fixed step
        // per frame: frames a second over 59.94, or 50 with MKSM_VIDEO=pal). Window: rate, average and worst interval,
        // and how many monitor refreshes the frames of the last second lasted. Display: the monitor's refresh rate, the
        // pacing (patches/0080), the window's and the picture's sizes. A graph of the last intervals of both.
        namespace frame_info
        {
            constexpr size_t kSamples = 240;   // the window's frames kept
            constexpr size_t kGraph = 180;     // intervals in the graph
            struct State
            {
                bool enabled = false, shown = true, fontTried = false;
                rl::Font font{};
                float window[kSamples] = {};
                double windowTime[kSamples] = {};
                size_t windowCount = 0;
                double clock = 0.0;
                uint64_t lastFlips = 0, lateTotal = 0, lastCountedFlip = 0;
                double nominal = 1.0 / 59.94;
            };

            State &state()
            {
                static State s = [] {
                    State made;
                    const char *flag = std::getenv("MKSM_FRAME_INFO");
                    made.enabled = flag && *flag && *flag != '0';
                    if (made.enabled)
                        host_stats::start(); // CPU, RAM and GPU use for the panel
                    const char *video = std::getenv("MKSM_VIDEO");
                    if (video && std::string(video) == "pal")
                        made.nominal = 1.0 / 50.0;
                    return made;
                }();
                return s;
            }

            const rl::Font &numbers()
            {
                State &s = state();
                if (!s.fontTried)
                {
                    s.fontTried = true;
                    const char *windows = std::getenv("WINDIR");
                    const std::string fonts = std::string(windows ? windows : "C:\\Windows") + "\\Fonts\\";
                    s.font = rl::GetFontDefault();
                    for (const char *name : {"consola.ttf", "arial.ttf"})
                    {
                        const std::string file = fonts + name;
                        if (!std::filesystem::exists(file))
                            continue;
                        rl::Font loaded = rl::LoadFontEx(file.c_str(), 32, nullptr, 0);
                        if (rl::IsFontValid(loaded))
                        {
                            rl::SetTextureFilter(loaded.texture, rl::kTextureFilterBilinear);
                            s.font = loaded;
                            break;
                        }
                    }
                }
                return s.font;
            }

            constexpr float kLine = 16.0f;
            void label(const char *value, float x, float y, rl::Color color)
            {
                rl::DrawTextEx(numbers(), value, {std::round(x), std::round(y)}, 14.0f, 0.0f, color);
            }

            // the rate of the slowest 1% of the intervals (at least one interval)
            float onePercentLow(std::vector<float> intervals)
            {
                if (intervals.empty())
                    return 0.0f;
                std::sort(intervals.begin(), intervals.end(), std::greater<float>());
                const size_t count = std::max<size_t>(1, intervals.size() / 100);
                float sum = 0.0f;
                for (size_t i = 0; i < count; ++i)
                    sum += intervals[i];
                return sum > 0.0f ? 1000.0f * static_cast<float>(count) / sum : 0.0f;
            }

            void draw(float windowWidth, float windowHeight, const Ps2HostPictureRect &picture)
            {
                State &s = state();
                if (!s.enabled)
                    return;
                if (rl::IsKeyPressed(rl::KEY_F3))
                    s.shown = !s.shown;
                const float dt = rl::GetFrameTime();
                s.clock += dt;
                s.window[s.windowCount % kSamples] = dt * 1000.0f;
                s.windowTime[s.windowCount % kSamples] = s.clock;
                ++s.windowCount;

                // the game's frames over the ring
                uint64_t flips[ps2_frame_counter::kFlipTimeCount];
                const size_t n = ps2_frame_counter::recentFlipTimes(flips, ps2_frame_counter::kFlipTimeCount);
                const uint64_t now = ps2_frame_counter::steadyNanoseconds();
                const float nominalMs = static_cast<float>(s.nominal * 1000.0);
                std::vector<float> game;
                game.reserve(n);
                int gameLastSecond = 0, lateRing = 0;
                float gameWorst = 0.0f, gameSum = 0.0f;
                int gameSumCount = 0;
                for (size_t i = 0; i < n; ++i)
                {
                    const bool recent = now - flips[i] <= 1000000000ull;
                    gameLastSecond += recent ? 1 : 0;
                    if (i == 0)
                        continue;
                    const float ms = static_cast<float>(flips[i] - flips[i - 1]) / 1.0e6f;
                    game.push_back(ms);
                    const bool late = ms > nominalMs * 1.5f && ms < 1000.0f; // a second's gap is a load, not a lost step
                    lateRing += late ? 1 : 0;
                    if (late && flips[i] > s.lastCountedFlip)
                        ++s.lateTotal;
                    if (recent)
                    {
                        gameWorst = std::max(gameWorst, ms);
                        gameSum += ms;
                        ++gameSumCount;
                    }
                }
                if (n > 0)
                    s.lastCountedFlip = std::max(s.lastCountedFlip, flips[n - 1]);
                const bool stalled = n == 0 || now - flips[n - 1] > 250000000ull;
                const float gameAverage = gameSumCount ? gameSum / static_cast<float>(gameSumCount) : 0.0f;
                const float speed = std::min(999.0f, static_cast<float>(gameLastSecond) * nominalMs / 10.0f);

                // the window's frames over the last second, and the monitor refreshes each lasted
                const int refresh = std::max(1, rl::GetMonitorRefreshRate(rl::GetCurrentMonitor()));
                const float refreshMs = 1000.0f / static_cast<float>(refresh);
                const size_t windowSamples = std::min(s.windowCount, kSamples);
                int windowLastSecond = 0;
                float windowWorst = 0.0f, windowSum = 0.0f;
                int cadence[5] = {}; // 1, 2, 3, 4, 5+ refreshes
                for (size_t i = 0; i < windowSamples; ++i)
                {
                    const size_t at = (s.windowCount - 1 - i) % kSamples;
                    if (s.clock - s.windowTime[at] > 1.0)
                        break;
                    ++windowLastSecond;
                    windowWorst = std::max(windowWorst, s.window[at]);
                    windowSum += s.window[at];
                    const int refreshes = std::clamp(static_cast<int>(std::lround(s.window[at] / refreshMs)), 1, 5);
                    ++cadence[refreshes - 1];
                }
                const float windowAverage = windowLastSecond ? windowSum / static_cast<float>(windowLastSecond) : 0.0f;
                if (!s.shown)
                    return;

                const rl::Color ink{235, 235, 235, 255}, soft{185, 185, 185, 255}, faint{130, 130, 130, 255};
                const rl::Color grid{255, 255, 255, 45}, warn{255, 196, 87, 255};
                const rl::Color gameColour{86, 156, 255, 255}, windowColour{255, 159, 64, 255};
                const host_stats::Snapshot use = host_stats::latest();
                // the resources' lines and graph, and the PC's lines
                const float usage = use.valid ? 5.0f * kLine + 4.0f + 74.0f + 3.0f * kLine + 4.0f : 0.0f;
                const float width = use.valid ? 580.0f : 410.0f, height = 262.0f + usage;
                const float x = std::max(8.0f, windowWidth - width - 8.0f), y = 8.0f;
                rl::DrawRectangleRec({x, y, width, height}, {0, 0, 0, 185});
                char line[128];
                float ty = y + 6.0f;
                const float col = x + 10.0f, val = x + 96.0f;

                // game
                rl::DrawRectangleRec({col, ty + 6.0f, 10.0f, 3.0f}, gameColour);
                label("GAME", col + 16.0f, ty, ink);
                std::snprintf(line, sizeof(line), "%3d fps  %5.1f ms avg  speed %3.0f%%%s", gameLastSecond, gameAverage, speed,
                              stalled ? "  no new frame" : "");
                label(line, val, ty, stalled || speed < 98.0f ? warn : ink);
                ty += kLine;
                std::snprintf(line, sizeof(line), "1%% low %3.0f fps  worst %5.1f ms", onePercentLow(game), gameWorst);
                label(line, val, ty, soft);
                ty += kLine;
                std::snprintf(line, sizeof(line), "late frames %d (last %.0f s)  %llu since start", lateRing,
                              n > 1 ? static_cast<double>(flips[n - 1] - flips[0]) / 1.0e9 : 0.0,
                              static_cast<unsigned long long>(s.lateTotal));
                label(line, val, ty, lateRing ? warn : soft);
                ty += kLine;
                if (use.valid)
                {
                    // what the game has of the PC: the threads it may run on (and how many it keeps busy), RAM, VRAM
                    const unsigned usable = use.usableThreads ? use.usableThreads : use.processors;
                    char vramText[48];
                    if (!use.gpuKnown)
                        std::snprintf(vramText, sizeof(vramText), "VRAM ?");
                    else if (use.vramTotal)
                        std::snprintf(vramText, sizeof(vramText), "VRAM %llu of %llu MB",
                                      static_cast<unsigned long long>(use.vram >> 20),
                                      static_cast<unsigned long long>(use.vramTotal >> 20));
                    else
                        std::snprintf(vramText, sizeof(vramText), "VRAM %llu MB", static_cast<unsigned long long>(use.vram >> 20));
                    std::snprintf(line, sizeof(line), "%u of %u threads (%.1f busy)  RAM %llu MB  %s", usable, use.processors,
                                  use.cpuProcess * static_cast<float>(use.processors) / 100.0f,
                                  static_cast<unsigned long long>(use.privateBytes >> 20), vramText);
                    label(line, val, ty, ink);
                    ty += kLine;
                }
                ty += 4.0f;

                // window
                rl::DrawRectangleRec({col, ty + 6.0f, 10.0f, 3.0f}, windowColour);
                label("WINDOW", col + 16.0f, ty, ink);
                std::snprintf(line, sizeof(line), "%3d fps  %5.1f ms avg  worst %5.1f ms", windowLastSecond, windowAverage,
                              windowWorst);
                label(line, val, ty, ink);
                ty += kLine;
                std::snprintf(line, sizeof(line), "refreshes a frame  1:%d  2:%d  3:%d  4+:%d", cadence[0], cadence[1],
                              cadence[2], cadence[3] + cadence[4]);
                label(line, val, ty, soft);
                ty += kLine + 4.0f;

                // display
                label("DISPLAY", col + 16.0f, ty, ink);
                {
                    const int cap = ps2HostFrameCap().load();
                    char limit[48];
                    if (ps2HostPaceToGame().load())
                        std::snprintf(limit, sizeof(limit), "paced to the game");
                    else if (cap > 0)
                        std::snprintf(limit, sizeof(limit), "cap %d", cap);
                    else
                        std::snprintf(limit, sizeof(limit), "no cap");
                    std::snprintf(line, sizeof(line), "%d Hz  %s, %s", refresh, limit,
                                  ps2HostPaceToGame().load() || (ps2HostVsync().load() && (cap == 0 || cap <= refresh)) ? "vsync" : "no vsync");
                }
                label(line, val, ty, soft);
                ty += kLine;
                std::snprintf(line, sizeof(line), "window %.0fx%.0f  picture %.0fx%.0f", windowWidth, windowHeight,
                              picture.width, picture.height);
                label(line, val, ty, soft);
                ty += kLine + 6.0f;

                // resources: CPU (the process, the machine, the port's threads in % of one processor), GPU, RAM
                const rl::Color cpuColour{120, 220, 120, 255}, gpuColour{230, 110, 200, 255}, ramColour{200, 200, 90, 255};
                if (use.valid)
                {
                    rl::DrawRectangleRec({col, ty + 6.0f, 10.0f, 3.0f}, cpuColour);
                    label("CPU", col + 16.0f, ty, ink);
                    std::snprintf(line, sizeof(line), "%3.0f%% of %u threads  (machine %3.0f%%); by thread, %% of one:",
                                  use.cpuProcess, use.processors, use.cpuMachine);
                    label(line, val, ty, ink);
                    ty += kLine;
                    std::string threads;
                    for (size_t i = 0; i < use.threadCount; ++i)
                    {
                        if (i && use.threads[i].percent < 1.0f) // idle (the game thread is always shown)
                            continue;
                        char one[40];
                        std::snprintf(one, sizeof(one), "%s%s %.0f", threads.empty() ? "" : "  ", use.threads[i].name,
                                      use.threads[i].percent);
                        threads += one;
                    }
                    const bool gameBusy = use.threadCount && use.threads[0].percent > 90.0f; // the game thread bounds the rate
                    label(threads.c_str(), val, ty, gameBusy ? warn : soft);
                    ty += kLine;
                    rl::DrawRectangleRec({col, ty + 6.0f, 10.0f, 3.0f}, gpuColour);
                    label("GPU", col + 16.0f, ty, ink);
                    if (use.gpuKnown)
                        std::snprintf(line, sizeof(line), "%3.0f%%  (3D %3.0f%%)  video memory %llu MB", use.gpu, use.gpu3d,
                                      static_cast<unsigned long long>(use.vram >> 20));
                    else
                        std::snprintf(line, sizeof(line), "not measured (no GPU counters)");
                    label(line, val, ty, use.gpu > 95.0f ? warn : ink);
                    ty += kLine;
                    rl::DrawRectangleRec({col, ty + 6.0f, 10.0f, 3.0f}, ramColour);
                    label("RAM", col + 16.0f, ty, ink);
                    std::snprintf(line, sizeof(line), "%llu MB in use (private %llu MB)  PC %llu of %llu GB",
                                  static_cast<unsigned long long>(use.workingSet >> 20),
                                  static_cast<unsigned long long>(use.privateBytes >> 20),
                                  static_cast<unsigned long long>((use.systemTotal - use.systemAvailable + (1ull << 29)) >> 30),
                                  static_cast<unsigned long long>((use.systemTotal + (1ull << 29)) >> 30));
                    label(line, val, ty, ink);
                    ty += kLine + 4.0f;

                    // their graph: 0 to 100%, the last minute, newest on the right
                    const float ux = x + 34.0f, uy = ty, uw = width - 44.0f, uh = 64.0f;
                    auto toU = [&](float percent) { return uy + uh - std::clamp(percent, 0.0f, 100.0f) / 100.0f * uh; };
                    rl::DrawLineEx({ux, uy + uh}, {ux + uw, uy + uh}, 1.0f, grid);
                    rl::DrawLineEx({ux, toU(50.0f)}, {ux + uw, toU(50.0f)}, 1.0f, grid);
                    rl::DrawLineEx({ux, uy}, {ux + uw, uy}, 1.0f, grid);
                    label("100", x + 4.0f, uy - 8.0f, faint);
                    label("50", x + 8.0f, toU(50.0f) - 8.0f, faint);
                    label("%", x + 8.0f, uy + 8.0f, faint);
                    auto usageSeries = [&](const float *values, size_t count, rl::Color colour) {
                        if (count < 2)
                            return;
                        const float step = uw / static_cast<float>(host_stats::kHistory - 1);
                        const float start = ux + uw - step * static_cast<float>(count - 1);
                        for (size_t i = 1; i < count; ++i)
                            rl::DrawLineEx({start + step * (i - 1), toU(values[i - 1])}, {start + step * i, toU(values[i])},
                                           2.0f, colour);
                    };
                    usageSeries(use.ramHistory, use.historyCount, ramColour);
                    if (use.gpuKnown)
                        usageSeries(use.gpuHistory, use.historyCount, gpuColour);
                    usageSeries(use.cpuHistory, use.historyCount, cpuColour);
                    ty += uh + 10.0f;

                    // the PC, to read a report or a stress test by: processor, GPU, memory, Windows, renderer, textures
                    label("SYSTEM", col + 16.0f, ty, ink);
                    std::snprintf(line, sizeof(line), "%s  %u cores, %u threads", use.cpuName[0] ? use.cpuName : "CPU ?",
                                  use.cores, use.processors);
                    label(line, val, ty, soft);
                    ty += kLine;
                    std::snprintf(line, sizeof(line), "%s  %llu MB video memory", use.gpuName[0] ? use.gpuName : "GPU ?",
                                  static_cast<unsigned long long>(use.vramTotal >> 20));
                    label(line, val, ty, soft);
                    ty += kLine;
                    const char *backend = std::getenv("PS2X_GS_BACKEND");
                    std::snprintf(line, sizeof(line), "%llu GB RAM  %s  %s, %s textures",
                                  static_cast<unsigned long long>((use.systemTotal + (1ull << 29)) >> 30), use.osText,
                                  backend && *backend ? backend : "parallel", std::getenv("PS2X_HD_TEXTURES") ? "HD" : "classic");
                    label(line, val, ty, soft);
                    ty += kLine + 4.0f;
                }

                // the graph: 0 to 50 ms, newest on the right
                const float gx = x + 34.0f, gy = ty, gw = width - 44.0f, gh = y + height - 10.0f - ty;
                const float top = 50.0f;
                auto toY = [&](float ms) { return gy + gh - std::min(ms, top) / top * gh; };
                rl::DrawLineEx({gx, gy + gh}, {gx + gw, gy + gh}, 1.0f, grid);
                for (float mark : {nominalMs, nominalMs * 2.0f})
                {
                    rl::DrawLineEx({gx, toY(mark)}, {gx + gw, toY(mark)}, 1.0f, grid);
                    std::snprintf(line, sizeof(line), "%.1f", mark);
                    label(line, x + 4.0f, toY(mark) - 8.0f, faint);
                }
                label("ms", x + 8.0f, gy - 2.0f, faint);
                auto series = [&](const float *values, size_t count, rl::Color colour) {
                    count = std::min(count, kGraph);
                    if (count < 2)
                        return;
                    const float step = gw / static_cast<float>(kGraph - 1);
                    const float start = gx + gw - step * static_cast<float>(count - 1);
                    for (size_t i = 1; i < count; ++i)
                        rl::DrawLineEx({start + step * (i - 1), toY(values[i - 1])}, {start + step * i, toY(values[i])},
                                       2.0f, colour);
                };
                const size_t windowGraph = std::min(windowSamples, kGraph);
                std::vector<float> windowOrdered(windowGraph);
                for (size_t i = 0; i < windowGraph; ++i)
                    windowOrdered[i] = s.window[(s.windowCount - windowGraph + i) % kSamples];
                series(windowOrdered.data(), windowOrdered.size(), windowColour);
                const size_t gameGraph = std::min(game.size(), kGraph);
                series(game.data() + (game.size() - gameGraph), gameGraph, gameColour);
            }
        }

        void arrow(float x, float y, float size, bool right, rl::Color color)
        {
            const float h = size * 0.5f;
            if (right) // counter-clockwise for raylib
                rl::DrawTriangle({x, y - h}, {x, y + h}, {x + h, y}, color);
            else
                rl::DrawTriangle({x + h, y - h}, {x, y}, {x + h, y + h}, color);
        }

        // One frame of the open menu: input, then drawing. picture is where the game's picture is in the window.
        void frame(const Ps2HostPictureRect &picture)
        {
            Menu &m = menu();
            const float dt = rl::GetFrameTime();
            const size_t closeIndex = m.rows.size();
            const size_t count = m.rows.size() + 1u;

            // the layout, scaled with the picture (a 480-line design)
            const float s = std::max(picture.height / 480.0f, 0.5f);
            const float panelWidth = std::min(560.0f * s, picture.width * 0.94f);
            const float rowHeight = 30.0f * s;
            const float titleSize = 30.0f * s;
            const float rowSize = 19.0f * s;
            const float smallSize = 14.0f * s;
            const float panelHeight = 64.0f * s + rowHeight * static_cast<float>(m.rows.size()) + 112.0f * s;
            const rl::Rectangle panel{picture.x + (picture.width - panelWidth) * 0.5f,
                                      picture.y + (picture.height - panelHeight) * 0.5f, panelWidth, panelHeight};
            const float rowsTop = panel.y + 64.0f * s;
            const float valueCenter = panel.x + panel.width * 0.72f;
            const float valueHalf = panel.width * 0.17f;
            auto rowRect = [&](size_t i)
            { return rl::Rectangle{panel.x + 12.0f * s, rowsTop + rowHeight * static_cast<float>(i), panel.width - 24.0f * s, rowHeight}; };
            const rl::Rectangle closeButton{panel.x + (panel.width - 140.0f * s) * 0.5f,
                                            rowsTop + rowHeight * static_cast<float>(m.rows.size()) + 52.0f * s, 140.0f * s,
                                            30.0f * s};

            // keyboard and gamepad
            const bool pad = rl::IsGamepadAvailable(kGamepad);
            auto pressed = [&](int key, int alternate, int button)
            {
                return rl::IsKeyPressed(key) || rl::IsKeyPressedRepeat(key) ||
                       (alternate && (rl::IsKeyPressed(alternate) || rl::IsKeyPressedRepeat(alternate))) ||
                       (pad && button && rl::IsGamepadButtonPressed(kGamepad, button));
            };
            int vertical = 0;
            int horizontal = 0;
            if (pressed(rl::KEY_UP, rl::KEY_W, rl::PAD_UP))
                vertical = -1;
            if (pressed(rl::KEY_DOWN, rl::KEY_S, rl::PAD_DOWN))
                vertical = 1;
            if (pressed(rl::KEY_LEFT, rl::KEY_A, rl::PAD_LEFT))
                horizontal = -1;
            if (pressed(rl::KEY_RIGHT, rl::KEY_D, rl::PAD_RIGHT))
                horizontal = 1;
            if (pad) // the left stick, with a repeat
            {
                const float x = rl::GetGamepadAxisMovement(kGamepad, rl::kGamepadAxisLeftX);
                const float y = rl::GetGamepadAxisMovement(kGamepad, rl::kGamepadAxisLeftY);
                int direction = 0;
                if (std::fabs(y) > 0.6f && std::fabs(y) >= std::fabs(x))
                    direction = y < 0.0f ? 1 : 2;
                else if (std::fabs(x) > 0.6f)
                    direction = x < 0.0f ? 3 : 4;
                if (direction != m.stickDirection)
                {
                    m.stickDirection = direction;
                    m.stickRepeat = 0.4f;
                }
                else if (direction != 0 && (m.stickRepeat -= dt) <= 0.0f)
                    m.stickRepeat = 0.12f;
                else
                    direction = 0;
                if (direction == 1)
                    vertical = -1;
                else if (direction == 2)
                    vertical = 1;
                else if (direction == 3)
                    horizontal = -1;
                else if (direction == 4)
                    horizontal = 1;
            }
            const bool confirm = rl::IsKeyPressed(rl::KEY_ENTER) || rl::IsKeyPressed(rl::KEY_KP_ENTER) ||
                                 rl::IsKeyPressed(rl::KEY_SPACE) || rl::IsKeyPressed(rl::KEY_X) ||
                                 (pad && rl::IsGamepadButtonPressed(kGamepad, rl::PAD_CROSS));
            const bool back = rl::IsKeyPressed(rl::KEY_ESCAPE) || rl::IsKeyPressed(rl::KEY_BACKSPACE) ||
                              rl::IsKeyPressed(rl::KEY_F2) || rl::IsKeyPressed(rl::KEY_C) ||
                              (pad && (rl::IsGamepadButtonPressed(kGamepad, rl::PAD_CIRCLE) ||
                                       rl::IsGamepadButtonPressed(kGamepad, rl::PAD_START)));
            if (vertical != 0)
                m.selected = (m.selected + count + static_cast<size_t>(vertical + static_cast<int>(count))) % count;
            if (horizontal != 0 && m.selected < closeIndex)
                change(m.rows[m.selected], horizontal, false);

            // the mouse
            const rl::Vector2 mouse = rl::GetMousePosition();
            const bool click = rl::IsMouseButtonPressed(rl::kMouseLeft);
            int hovered = -1;
            for (size_t i = 0; i < m.rows.size(); ++i)
                if (inside(rowRect(i), mouse))
                    hovered = static_cast<int>(i);
            if (inside(closeButton, mouse))
                hovered = static_cast<int>(closeIndex);
            static rl::Vector2 lastMouse{-1.0f, -1.0f};
            const bool mouseMoved = mouse.x != lastMouse.x || mouse.y != lastMouse.y;
            lastMouse = mouse;
            if (hovered >= 0 && (mouseMoved || click))
                m.selected = static_cast<size_t>(hovered);
            bool closing = back;
            if (hovered >= 0 && static_cast<size_t>(hovered) < closeIndex)
            {
                Row &row = m.rows[static_cast<size_t>(hovered)];
                const float wheel = rl::GetMouseWheelMove();
                if (wheel != 0.0f)
                    change(row, wheel > 0.0f ? 1 : -1, false);
                // the left arrow goes back; anywhere else on the row goes forward, round to the first value
                const bool leftArrow = mouse.x >= valueCenter - valueHalf - 20.0f * s && mouse.x < valueCenter - valueHalf * 0.5f;
                if (click)
                    change(row, leftArrow ? -1 : 1, !leftArrow);
            }
            if (hovered == static_cast<int>(closeIndex) && click)
                closing = true;
            if (confirm)
            {
                if (m.selected == closeIndex)
                    closing = true;
                else
                    change(m.rows[m.selected], 1, true);
            }

            // drawing
            rl::DrawRectangleRec({picture.x, picture.y, picture.width, picture.height}, kShade);
            rl::DrawRectangleRounded(panel, 0.04f, 8, kPanel);
            rl::DrawRectangleRoundedLinesEx(panel, 0.04f, 8, 2.0f * s, kGold);
            const rl::Rectangle inner{panel.x + 5.0f * s, panel.y + 5.0f * s, panel.width - 10.0f * s, panel.height - 10.0f * s};
            rl::DrawRectangleRoundedLinesEx(inner, 0.04f, 8, 1.0f, kGoldDim);
            const char *title = "PC SETTINGS";
            text(title, panel.x + (panel.width - textWidth(title, titleSize)) * 0.5f, panel.y + 16.0f * s, titleSize, kGold);
            rl::DrawRectangleRec({panel.x + panel.width * 0.2f, panel.y + 52.0f * s, panel.width * 0.6f, 1.0f * s}, kGoldDim);

            for (size_t i = 0; i < m.rows.size(); ++i)
            {
                const Row &row = m.rows[i];
                const rl::Rectangle rect = rowRect(i);
                if (i == m.selected)
                {
                    rl::DrawRectangleRec(rect, kSelected);
                    rl::DrawRectangleRec({rect.x, rect.y, 3.0f * s, rect.height}, kGold);
                }
                else if (static_cast<int>(i) == hovered)
                    rl::DrawRectangleRec(rect, kHover);
                const float textY = rect.y + (rect.height - rowSize) * 0.5f;
                text(row.label, rect.x + 14.0f * s, textY, rowSize, i == m.selected ? kText : kTextDim);
                const std::string &label = row.choices[row.current].label;
                const rl::Color valueColor = i == m.selected ? kGold : kText;
                text(label.c_str(), valueCenter - textWidth(label.c_str(), rowSize) * 0.5f, textY, rowSize, valueColor);
                const float arrowY = rect.y + rect.height * 0.5f;
                const rl::Color arrowColor = i == m.selected ? kGold : kGoldDim;
                if (row.current > 0)
                    arrow(valueCenter - valueHalf - 10.0f * s, arrowY, 11.0f * s, false, arrowColor);
                if (row.current + 1u < row.choices.size())
                    arrow(valueCenter + valueHalf + 4.5f * s, arrowY, 11.0f * s, true, arrowColor);
                if (row.apply == Apply::NextStart && row.choices[row.current].value != row.startValue)
                    text("*", rect.x + rect.width - 14.0f * s, textY, rowSize, kGold);
            }

            // the help line for the selected row
            const float helpY = rowsTop + rowHeight * static_cast<float>(m.rows.size()) + 10.0f * s;
            std::string help;
            if (m.selected < closeIndex)
            {
                const Row &row = m.rows[m.selected];
                help = row.help;
                if (mksm_settings::overriddenByEnvironment(row.key))
                    help += " An environment variable sets it at the start.";
                else if (row.apply == Apply::NextStart)
                    help += " Applies at the next start.";
            }
            else
                help = "Saves the settings and returns to the game.";
            if (m.statusTime > 0.0f)
            {
                help = m.status;
                m.statusTime -= dt;
            }
            // in two lines when it is wider than the panel
            std::string lines[2] = {help, {}};
            const float helpWidth = panel.width - 40.0f * s;
            if (textWidth(help.c_str(), smallSize) > helpWidth)
                for (size_t cut = help.rfind(' '); cut != std::string::npos && cut > 0; cut = help.rfind(' ', cut - 1u))
                    if (textWidth(help.substr(0, cut).c_str(), smallSize) <= helpWidth)
                    {
                        lines[0] = help.substr(0, cut);
                        lines[1] = help.substr(cut + 1u);
                        break;
                    }
            for (int line = 0; line < 2; ++line)
                if (!lines[line].empty())
                    text(lines[line].c_str(), panel.x + (panel.width - textWidth(lines[line].c_str(), smallSize)) * 0.5f,
                         helpY + static_cast<float>(line) * 17.0f * s, smallSize, kTextDim);

            const bool closeSelected = m.selected == closeIndex;
            rl::DrawRectangleRounded(closeButton, 0.3f, 6, closeSelected ? kSelected : rl::Color{40, 26, 20, 230});
            rl::DrawRectangleRoundedLinesEx(closeButton, 0.3f, 6, 1.5f * s, closeSelected ? kGold : kGoldDim);
            const char *closeLabel = "Close";
            text(closeLabel, closeButton.x + (closeButton.width - textWidth(closeLabel, rowSize)) * 0.5f,
                 closeButton.y + (closeButton.height - rowSize) * 0.5f, rowSize, closeSelected ? kGold : kText);
            const char *keys = "Arrows: choose     Enter: change     Esc: close";
            text(keys, panel.x + (panel.width - textWidth(keys, smallSize)) * 0.5f, panel.y + panel.height - 22.0f * s,
                 smallSize, kGoldDim);

            if (closing)
                closeMenu();
        }

        // Fullscreen, in one of two modes (display.fullscreen_mode): borderless, a window without borders over the whole
        // monitor (raylib's borderless windowed mode, which keeps the desktop's resolution and switches away quickly),
        // or exclusive, a window that takes the monitor (raylib's fullscreen, at the monitor's resolution). The setting
        // display.fullscreen opens the game that way, F11 switches and saves the choice. raylib and GLFW make both
        // windows topmost; neither is kept on top here, so other windows can be brought in front of the game (Alt+Tab,
        // a click on the taskbar). GLFW does not minimize the exclusive window when it loses the focus (raylib sets
        // GLFW_AUTO_ICONIFY off).
        bool isExclusive() { return rl::IsWindowFullscreen(); }
        bool isFullscreen() { return isExclusive() || rl::IsWindowState(rl::kFlagBorderlessWindowedMode); }

        int g_windowedWidth = 0; // the window's size before the exclusive mode, given back when it ends
        int g_windowedHeight = 0;

        void leaveFullscreen()
        {
            if (isExclusive())
            {
                rl::ToggleFullscreen();
                if (g_windowedWidth > 0 && g_windowedHeight > 0)
                    rl::SetWindowSize(g_windowedWidth, g_windowedHeight);
            }
            if (rl::IsWindowState(rl::kFlagBorderlessWindowedMode))
                rl::ToggleBorderlessWindowed();
        }

        void setFullscreen(bool on)
        {
            const bool exclusive = mksm_settings::value("display.fullscreen_mode") == "exclusive";
            const bool right = on ? (exclusive ? isExclusive() : rl::IsWindowState(rl::kFlagBorderlessWindowedMode))
                                  : !isFullscreen();
            if (!right)
            {
                leaveFullscreen();
                if (on && exclusive)
                {
                    // raylib's fullscreen keeps the window's size as the screen mode: the monitor's size first
                    g_windowedWidth = rl::GetScreenWidth();
                    g_windowedHeight = rl::GetScreenHeight();
                    const int monitor = rl::GetCurrentMonitor();
                    rl::SetWindowSize(rl::GetMonitorWidth(monitor), rl::GetMonitorHeight(monitor));
                    rl::ToggleFullscreen();
                }
                else if (on)
                    rl::ToggleBorderlessWindowed();
            }
            if (!on)
                return;
            // Not topmost. The exclusive window is topmost without raylib's flag: set the flag, then clear it, which
            // makes GLFW take the window off the topmost list.
            if (!rl::IsWindowState(rl::kFlagWindowTopmost))
                rl::SetWindowState(rl::kFlagWindowTopmost);
            rl::ClearWindowState(rl::kFlagWindowTopmost);
        }

        // A short notice in the picture's top left corner, for the keys below that change the picture.
        struct Notice
        {
            std::string text;
            float time = 0.0f;
        };
        Notice &notice()
        {
            static Notice value;
            return value;
        }

        void drawNotice(const Ps2HostPictureRect &picture)
        {
            Notice &n = notice();
            if (n.time <= 0.0f)
                return;
            n.time -= rl::GetFrameTime();
            const float s = std::max(picture.height / 720.0f, 0.75f);
            const float size = 24.0f * s;
            const float alpha = std::min(n.time / 0.4f, 1.0f);
            const rl::Rectangle box{picture.x + 16.0f * s, picture.y + 16.0f * s,
                                    textWidth(n.text.c_str(), size) + 24.0f * s, size + 14.0f * s};
            rl::DrawRectangleRounded(box, 0.3f, 6, {kPanel.r, kPanel.g, kPanel.b, static_cast<unsigned char>(kPanel.a * alpha)});
            rl::DrawRectangleRoundedLinesEx(box, 0.3f, 6, 1.5f * s, {kGoldDim.r, kGoldDim.g, kGoldDim.b, static_cast<unsigned char>(255 * alpha)});
            text(n.text.c_str(), box.x + 12.0f * s, box.y + 7.0f * s, size, {kText.r, kText.g, kText.b, static_cast<unsigned char>(255 * alpha)});
        }

        void showNotice(const std::string &text)
        {
            notice().text = text;
            notice().time = 2.0f;
        }

        // Classic mode keeps the picture 4:3 (z_settings.cpp)
        bool classicMode()
        {
            const char *classic = std::getenv("MKSM_CLASSIC");
            return classic && *classic == '1';
        }

        // Keys outside the menu, for debugging only (MKSM_DEBUG_KEYS=1; a player's game has no function keys, the user,
        // 2026-12-14): F4 steps through the aspect ratios (as the menu's Aspect ratio row; not in Classic mode), F11
        // switches fullscreen. Both are saved to settings.ini at once.
        void stepAspect();

        void pictureKeys()
        {
            static bool started = false;
            if (!started)
            {
                started = true;
                if (mksm_settings::value("display.fullscreen") == "1")
                    setFullscreen(true);
            }
            // the test switch MKSM_ASPECT_STEP=<seconds>: F4's step made on a timer, for pad-script runs
            static const double stepEvery = [] {
                const char *setting = std::getenv("MKSM_ASPECT_STEP");
                return setting ? std::atof(setting) : 0.0;
            }();
            if (stepEvery > 0.0 && !classicMode())
            {
                using Clock = std::chrono::steady_clock;
                static Clock::time_point next = Clock::now() + std::chrono::duration_cast<Clock::duration>(
                                                                    std::chrono::duration<double>(stepEvery));
                if (Clock::now() >= next)
                {
                    next = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(stepEvery));
                    stepAspect();
                    std::fprintf(stderr, "[mksm-aspect] stepped to %s\n", mksm_settings::value("display.aspect").c_str());
                }
            }
            static const bool debugKeys = [] {
                const char *setting = std::getenv("MKSM_DEBUG_KEYS");
                return setting && std::strcmp(setting, "1") == 0;
            }();
            if (!debugKeys)
                return;
            if (rl::IsKeyPressed(rl::KEY_F11))
            {
                const bool on = !isFullscreen();
                setFullscreen(on);
                mksm_settings::setValue("display.fullscreen", on ? "1" : "0");
                mksm_settings::save();
                showNotice(on ? "Fullscreen" : "Windowed");
            }
            if (rl::IsKeyPressed(rl::KEY_F4) && classicMode())
                showNotice("Classic mode: 4:3");
            else if (rl::IsKeyPressed(rl::KEY_F4))
                stepAspect();
        }

        // F4's step through the aspect ratios (saved), also made every n seconds by the test switch MKSM_ASPECT_STEP=<n>
        void stepAspect()
        {
            static const std::pair<const char *, const char *> kAspects[] = {
                {"4:3", "4:3"}, {"16:10", "16:10"}, {"16:9", "16:9"}, {"21:9", "21:9"}, {"window", "Fill window"}};
            const std::string current = mksm_settings::value("display.aspect");
            size_t next = 0;
            for (size_t i = 0; i < std::size(kAspects); ++i)
                if (current == kAspects[i].first)
                    next = (i + 1) % std::size(kAspects);
            if (mksm_live::applyAspect(kAspects[next].first))
            {
                mksm_settings::setValue("display.aspect", kAspects[next].first);
                mksm_settings::save();
                showNotice(std::string("Aspect ratio: ") + kAspects[next].second);
            }
        }

        void menuOverlay(const Ps2HostPictureRect &picture)
        {
            Menu &m = menu();
            if (!m.open)
                pictureKeys();
            if (m.open)
            {
                frame(picture);
                return;
            }
            if (m.releasing)
            {
                m.releaseTime += rl::GetFrameTime();
                if (!gameInputHeld() || m.releaseTime > 2.0f)
                {
                    m.releasing = false;
                    mksm_live::holdGamePad(false);
                    rl::SetExitKey(rl::KEY_NULL); // Esc is the pad's (patches/0099)
                }
                return;
            }
            // the overlay menu is a developer's tool (MKSM_SETTINGS_MENU=1): players change the settings in the
            // launcher and in the game's own menus (the user, 2026-12-11)
            static const bool allowed = [] {
                const char *setting = std::getenv("MKSM_SETTINGS_MENU");
                return setting && std::strcmp(setting, "1") == 0;
            }();
            if (allowed && rl::IsKeyPressed(rl::KEY_F2))
                openMenu();
        }

        void overlay(float windowWidth, float windowHeight, const Ps2HostPictureRect &picture)
        {
            menuOverlay(picture);
            drawNotice(picture);
            frame_info::draw(windowWidth, windowHeight, picture);
        }
    }
}

void mksmInstallSettingsMenu() { ps2SetHostOverlay(mksm_settings_menu::overlay); }
