// Checks the button mapping table (src/button_map.h) and writes it out as docs/CONTROLS.md.
//   cl /std:c++17 /EHsc /I src /I ps2x-toolkit\ps2xRuntime\include /I ps2x-toolkit\ps2xRuntime\include\runtime
//      /I launcher\src tools\tests\button_map_test.cpp
//   g++ -std=c++17 -I src -I ps2x-toolkit/ps2xRuntime/include -I ps2x-toolkit/ps2xRuntime/include/runtime
//      -I launcher/src tools/tests/button_map_test.cpp
// Run from the repository's root: button_map_test checks the table and that docs/CONTROLS.md holds it as written;
// button_map_test --write writes the table into docs/CONTROLS.md (between its markers).

#include "button_map.h"
#include "control_actions.h"

#include <cstdio>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    int g_failed = 0, g_checks = 0;

    void check(bool ok, const std::string &what)
    {
        ++g_checks;
        if (!ok)
        {
            ++g_failed;
            std::printf("FAILED: %s\n", what.c_str());
        }
    }

    const char *kBegin = "<!-- button-map:begin (written by tools/tests/button_map_test.cpp --write) -->";
    const char *kEnd = "<!-- button-map:end -->";

    std::vector<std::string> words(const char *list)
    {
        std::vector<std::string> out;
        std::istringstream in(list ? list : "");
        for (std::string w; in >> w;)
            out.push_back(w);
        return out;
    }

    // the keyboard keys and mouse buttons of a binding list, as the launcher shows them
    std::string keysOf(const char *list)
    {
        std::string out;
        for (const std::string &w : words(list))
        {
            if (w.rfind("PAD_", 0) == 0)
                continue;
            // LEFT_SHIFT: Left Shift; KP_0: Num 0
            std::string name = w.rfind("KP_", 0) == 0 ? "Num " + w.substr(3) : w;
            bool first = true;
            for (char &c : name)
            {
                if (c == '_' || c == ' ')
                    c = ' ', first = true;
                else
                {
                    c = first ? c : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    first = false;
                }
            }
            if (w == "GRAVE")
                name += " (below Esc)";
            out += (out.empty() ? "" : ", ") + name;
        }
        return out.empty() ? "-" : out;
    }

    std::string icon(const char *style, const char *file)
    {
        if (!file)
            return "";
        return std::string("<img src=\"../assets/prompts/") + style + "/" + file + ".png\" height=\"24\" alt=\"" + file +
               "\"> ";
    }

    // the game's actions of a button (or of a stick's four directions), in play or in menus
    std::string actionsOf(const button_map::Row &row, bool menu)
    {
        std::string out;
        for (const control_actions::Action &a : control_actions::kActions)
        {
            bool match = false;
            if (row.button >= 0)
                match = a.index == row.button &&
                        (menu ? a.kind == control_actions::Menu : a.kind == control_actions::Button);
            else
                match = !menu && a.kind == control_actions::Stick && a.index >= row.stick && a.index < row.stick + 4;
            if (match)
                out += (out.empty() ? "" : "; ") + std::string(a.label);
        }
        return out.empty() ? "-" : out;
    }

    std::string table()
    {
        std::string t;
        t += "| PS2 button | PlayStation | Xbox | Nintendo (by place) | Gamepad binding | Keyboard in play | Keyboard in menus "
             "| In play | In menus |\n";
        t += "|---|---|---|---|---|---|---|---|---|\n";
        for (const button_map::Row &row : button_map::kRows)
        {
            std::string ps2 = row.button >= 0 ? PS2PadBindings::kButtons[row.button].label : row.playstation;
            // the glyph as a code span: a pipe escaped (a table's cell), the backtick between double backticks
            if (row.glyph == '|')
                ps2 += " (`\\|`)";
            else if (row.glyph == '`')
                ps2 += " (`` ` ``)";
            else if (row.glyph)
                ps2 += std::string(" (`") + row.glyph + "`)";
            std::string play, menu;
            if (row.button >= 0)
            {
                const PS2PadBindings::ButtonInfo &b = PS2PadBindings::kButtons[row.button];
                play = keysOf(b.defaults);
                menu = keysOf(b.menuDefaults ? b.menuDefaults : b.defaults);
            }
            else
            {
                // up, down, left, right
                for (int i = 0; i < 4; ++i)
                    play += (i ? " / " : "") + keysOf(PS2PadBindings::kSticks[row.stick + i].defaults);
                menu = "-";
            }
            const std::string pad = row.button >= 0 ? std::string("`") + row.pad + "`" : std::string("the ") + row.pad;
            t += "| " + ps2 + " | " + icon("playstation", row.playstationIcon) + row.playstation + " | " +
                 icon("xbox", row.xboxIcon) + row.xbox + " | " + icon("nintendo", row.nintendoIcon) +
                 row.nintendo + " | " + pad + " | " + play + " | " + menu + " | " + actionsOf(row, false) + " | " +
                 actionsOf(row, true) + " |\n";
        }
        return t;
    }

    void checkTable()
    {
        std::set<int> buttons;
        std::set<char> glyphs;
        for (const button_map::Row &row : button_map::kRows)
        {
            check((row.button >= 0) != (row.stick >= 0), std::string("a button or a stick: ") + row.playstation);
            if (row.button >= 0)
            {
                check(buttons.insert(row.button).second, std::string("one row per button: ") + row.playstation);
                bool known = false;
                for (const PS2PadBindings::Name &n : PS2PadBindings::kPadButtons)
                    known = known || row.pad == std::string(n.name);
                check(known, std::string("a gamepad button name: ") + row.pad);
                check(words(PS2PadBindings::kButtons[row.button].defaults).back() == row.pad,
                      std::string("the binding's default gamepad button: ") + row.pad);
                check(button_map::byButton(row.button) == &row, std::string("byButton: ") + row.playstation);
            }
            if (row.glyph)
            {
                check(glyphs.insert(row.glyph).second, std::string("one row per glyph: ") + row.glyph);
                check(button_map::byGlyph(row.glyph) == &row, std::string("byGlyph: ") + row.glyph);
            }
            const bool icons = row.playstationIcon != nullptr;
            check(icons == (row.xboxIcon != nullptr) && icons == (row.nintendoIcon != nullptr),
                  std::string("an icon in every style or none: ") + row.playstation);
            if (icons)
            {
                check(row.glyph != 0, std::string("icons for a prompt glyph: ") + row.playstation);
                for (const auto &[style, file] : {std::pair<const char *, const char *>{"playstation", row.playstationIcon},
                                                  {"xbox", row.xboxIcon},
                                                  {"nintendo", row.nintendoIcon}})
                {
                    const std::string path = std::string("assets/prompts/") + style + "/" + file + ".png";
                    check(std::filesystem::is_regular_file(path), "the icon exists: " + path);
                }
            }
        }
        check(buttons.size() == PS2PadBindings::Count, "every PS2 button has a row");
        for (const char c : std::string("=|*~@$#^`]")) // the prompt characters of the game's fonts
            check(glyphs.count(c) == 1, std::string("the prompt glyph has a row: ") + c);
        check(button_map::byGlyph('a') == nullptr && button_map::byGlyph(0) == nullptr, "no row for other characters");
    }
}

int main(int argc, char **argv)
{
    const bool write = argc > 1 && std::string(argv[1]) == "--write";
    checkTable();
    const char *docPath = "docs/CONTROLS.md";
    std::ifstream in(docPath, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    std::string doc = buffer.str();
    const size_t begin = doc.find(kBegin), end = doc.find(kEnd);
    check(begin != std::string::npos && end != std::string::npos && begin < end, "docs/CONTROLS.md has the markers");
    if (begin != std::string::npos && end != std::string::npos && begin < end)
    {
        const size_t from = begin + std::string(kBegin).size();
        const std::string written = "\n" + table();
        if (write)
        {
            doc = doc.substr(0, from) + written + doc.substr(end);
            std::ofstream(docPath, std::ios::binary) << doc;
            std::printf("docs/CONTROLS.md written\n");
        }
        else
            check(doc.substr(from, end - from) == written, "docs/CONTROLS.md holds the table (button_map_test --write)");
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
