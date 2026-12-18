// What the game is doing, for Discord's Rich Presence (src/z_discord_presence.cpp, docs/QOL.md): the front end or
// play, the level, the game mode, the heroes, Versus' score, the boss being fought. Written by the game's side (the room watcher's host
// thread in mksm_overrides.cpp), read by the presence's own thread: a mutex-guarded state with
// a version that changes with it. presenceText() is the wording, a pure function. No Windows and no runtime
// dependencies, so that tools/tests/presence_test.cpp builds it alone; included by mksm_overrides.cpp and
// z_discord_presence.cpp (not compiled on its own).
#pragma once

#if __has_include("discord_lines.h")
#include "discord_lines.h" // config/discord_lines.json as C++ arrays, written by scripts/build.ps1
#endif

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

namespace mksm_presence
{
    // The game's mode word (the record *0x4D8E70, +0x88): 0 one player, 1 Ko-op, 2 Versus, 3 Practice.
    enum class Mode : uint32_t
    {
        Story = 0,
        Koop = 1,
        Versus = 2,
        Practice = 3,
    };

    // Survival's nine arenas, in order (the rooms of AGENTS.md's Survival Mode, as survival::kArenas lists them):
    // a room among them is "Survival - Level n", whichever way it was reached (the port's Survival Mode or the
    // Foundry's portal).
    constexpr uint32_t kSurvivalRooms[] = {161u, 162u, 163u, 164u, 165u, 166u, 187u, 191u, 190u};

    // 1..9 for a Survival arena, 0 for any other room
    inline int survivalLevel(uint32_t room)
    {
        for (size_t i = 0; i < sizeof(kSurvivalRooms) / sizeof(kSurvivalRooms[0]); ++i)
            if (kSurvivalRooms[i] == room)
                return static_cast<int>(i) + 1;
        return 0;
    }

    // A room outside the levels by the room table's name: an arena's name as it is ("Rooftops"), "Map 06" -> "Map 6",
    // the trailing " -" of the unfinished names dropped
    inline std::string placeOfRoom(const std::string &roomName)
    {
        std::string place = roomName;
        const size_t first = place.find_first_not_of(' ');
        if (first == std::string::npos)
            return {};
        place = place.substr(first, place.find_last_not_of(' ') - first + 1);
        if (place.size() >= 2u && place.compare(place.size() - 2u, 2u, " -") == 0)
            place.erase(place.size() - 2u);
        const size_t map = place.rfind("Map 0");
        if (map != std::string::npos && map + 5u < place.size())
            place.erase(map + 4u, 1u);
        return place;
    }

    // The level a story room belongs to, as the player knows it: the Load Game list's Level column (0x12E528) groups
    // the rooms by these ranges (mksm_overrides.cpp, mapAreaText), named here by the game's own level names (game
    // text 52..61, as the Outworld map's level list has them); the room table's names do not say it ("Wu Shi - Map 06"
    // is in Goro's Lair, on Shang Tsung's island). Empty for any other room (the arenas, Survival).
    inline const char *levelOfRoom(uint32_t room)
    {
        struct Range { uint32_t first, count; const char *name; };
        static constexpr Range kLevels[] = {
            {0x00u, 0x1Fu, "Soul Tombs"},     {0x20u, 0x11u, "Wasteland"},     {0x40u, 0x0Bu, "Foundry"},
            {0x60u, 0x07u, "Goro's Lair"}, {0x67u, 0x0Du, "Wu-Shi Academy"}, {0x80u, 0x14u, "Living Forest"},
            {0xA0u, 0x01u, "Netherrealm"},    {0xC0u, 0x08u, "Evil Monastery"}};
        for (const Range &range : kLevels)
            if (room - range.first < range.count)
                return range.name;
        return "";
    }

    // A name from the game's text (one byte a character, Latin-1) as UTF-8 for Discord: control characters (the
    // text's line breaks) become spaces, the spaces are trimmed, at most 48 bytes are kept.
    inline std::string fromGameText(const std::string &latin1)
    {
        std::string out;
        for (const unsigned char c : latin1)
        {
            if (out.size() >= 48u)
                break;
            if (c < 0x20u || c == 0x7Fu)
            {
                if (!out.empty() && out.back() != ' ')
                    out.push_back(' ');
            }
            else if (c < 0x80u)
            {
                if (c != ' ' || (!out.empty() && out.back() != ' '))
                    out.push_back(static_cast<char>(c));
            }
            else
            {
                out.push_back(static_cast<char>(0xC0u | (c >> 6)));
                out.push_back(static_cast<char>(0x80u | (c & 0x3Fu)));
            }
        }
        while (!out.empty() && out.back() == ' ')
            out.pop_back();
        return out;
    }

    // The game's names are capitals ("KUNG LAO", "SUB-ZERO"): each word's first letter kept, the rest lower case
    inline std::string titleCase(std::string text)
    {
        bool first = true;
        for (char &c : text)
        {
            const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
            if (letter && !first && c >= 'A' && c <= 'Z')
                c = static_cast<char>(c - 'A' + 'a');
            first = !letter && c != '\'' && (c & 0x80) == 0;
        }
        return text;
    }

    // Names as a list: "Kitana", "Kitana & Jade", "Kitana, Mileena & Jade"
    inline std::string joinNames(const std::vector<std::string> &names)
    {
        std::string out;
        for (size_t i = 0; i < names.size(); ++i)
            out += (i == 0 ? "" : i + 1 == names.size() ? " & " : ", ") + names[i];
        return out;
    }

    // What the boss line says, from one poll to the next (the user, 2026-12-17): "Fighting <names>" while a fight is
    // on (the game's boss bar drawn, or for the bosses fought without it, one of them hit), every boss of it named;
    // when the fight stops (the bar gone a moment at "finish him") and a cutscene starts (its black bars), or a
    // script's battle ("inbossbattle") ends with the player alive, "Defeated
    // <names>" for kDefeatedMs, then nothing (the user: a fixed time); a fight with no cutscene after it ends 5 s after
    // its last sight; the player's death ends it with nothing. A new level forgets it.
    class BossTracker
    {
    public:
        static constexpr uint64_t kDefeatedMs = 30000u; // Discord shows a change within 15 s: at least 15 s seen
        static constexpr uint64_t kDownMs = 10000u;     // the death's scenes begin within this time of it
        std::string update(const std::string &level, const std::vector<std::string> &fighting, bool cutscene,
                           bool scripted, bool playerAlive, uint64_t nowMs,
                           const std::vector<std::string> &present = {})
        {
            if (level != m_level)
            {
                *this = BossTracker();
                m_level = level;
            }
            // the player down keeps the fight's line, never a defeat (the user, 2026-12-17: "Fighting Sub-Zero"
            // kept when the player dies): through the health at 0, then 1 for the boss's finishing scene while its
            // bar is still drawn, the scene, the Game Over and the retry's scenes; it ends in play at least
            // kDownMs after the death, the fight going on if the bar is back, over until it is if not
            if (!playerAlive)
            {
                m_down = true;
                m_downAt = nowMs;
            }
            else if (m_down && !cutscene && nowMs - m_downAt >= kDownMs)
            {
                m_down = false;
                if (fighting.empty())
                    m_fought.clear();
            }
            if (m_down)
            {
                m_defeated = false;
                m_scripted = scripted;
                return m_fought.empty() ? std::string() : "Fighting " + joinNames(m_fought);
            }
            // a script's battle ends when its flag drops with the player alive: the bosses are beaten
            const bool scriptEnded = m_scripted && !scripted;
            m_scripted = scripted;
            // the flag alone does not fight a boss beaten in this level again: it stays set after Sub-Zero's
            // defeat, with him alive beside the player as an ally (a bar drawn for him still counts)
            std::vector<std::string> fightingNow;
            for (const std::string &name : fighting)
                if (!scripted || std::find(m_beaten.begin(), m_beaten.end(), name) == m_beaten.end())
                    fightingNow.push_back(name);
            if (!fightingNow.empty() && !cutscene)
            {
                m_defeated = false;
                m_lastFight = nowMs;
                for (const std::string &name : fightingNow)
                    if (std::find(m_fought.begin(), m_fought.end(), name) == m_fought.end())
                        m_fought.push_back(name);
                return "Fighting " + joinNames(fightingNow);
            }
            if (!m_defeated && !m_fought.empty())
            {
                if (cutscene || scriptEnded)
                {
                    m_defeated = true;
                    m_defeatedAt = nowMs;
                    for (const std::string &name : m_fought)
                        if (std::find(m_beaten.begin(), m_beaten.end(), name) == m_beaten.end())
                            m_beaten.push_back(name);
                }
                else if (nowMs - m_lastFight < 5000u || standing(present))
                {
                    // the bar hides a while after the last hit: the fight goes on while a boss fought stands, hit
                    if (standing(present))
                        m_lastFight = nowMs;
                    return "Fighting " + joinNames(m_fought);
                }
                else
                    m_fought.clear();
            }
            if (m_defeated)
            {
                if (nowMs - m_defeatedAt >= kDefeatedMs)
                {
                    m_defeated = false;
                    m_fought.clear();
                    return {};
                }
                return "Defeated " + joinNames(m_fought);
            }
            return {};
        }

        // another room (the Map Select, a door): a fight left behind ends without a defeat (the user, 2026-12-17,
        // left the three sisters' fight by the Map Select: the next room's scene read as their defeat); a defeat
        // already shown keeps its time
        void roomChanged()
        {
            if (!m_defeated)
                m_fought.clear();
            m_down = false;
        }

        // a boss fought in this level is in the list (shown, alive, hit)
        bool standing(const std::vector<std::string> &present) const
        {
            for (const std::string &name : m_fought)
                if (std::find(present.begin(), present.end(), name) != present.end())
                    return true;
            return false;
        }

        // the player down: from the death to play without a fight (the boss's finishing scene, the Game Over)
        bool down() const { return m_down; }

    private:
        std::string m_level;
        std::vector<std::string> m_fought, m_beaten;
        bool m_defeated = false, m_scripted = false, m_down = false;
        uint64_t m_lastFight = 0, m_defeatedAt = 0, m_downAt = 0;
    };

    // The lines for what the player is doing outside a boss fight (the user, 2026-12-17: a dynamic text for the
    // cutscenes and the play), kept in config/discord_lines.json: scripts/build.ps1 writes its lists as the arrays
    // mksm_presence_lines::kCutscene and kExploring into discord_lines.h beside the override module, which
    // gameLines() reads; the tables below only when there is no header (the standalone tests) or a list is empty. One is picked when the state begins, never
    // the one just shown of its kind; a cutscene keeps its line to its end, play changes it every kExploringMs.
    inline constexpr const char *kCutsceneLines[] = {
        "Fate unfolds",          "Watching a scene",       "The story continues",   "Destiny calls",
        "A new chapter begins",  "The plot thickens",      "Secrets are revealed",  "The Elder Gods watch",
        "Outworld stirs",        "Legends are written",    "A pause before battle", "The tale goes on",
    };
    inline constexpr const char *kExploringLines[] = {
        "Exploring",                 "Searching for secrets",  "Venturing onward",       "Pressing forward",
        "Scouting ahead",            "Seeking the way out",    "Clearing the path",      "Hunting for relics",
        "Treading carefully",        "Ready for kombat",       "Following the trail",    "Fighting through the horde",
        "Looking for a way through", "Roaming the realm",      "Keeping the guard up",   "On the move",
    };
    // while the player performs a fatality, a multality, a brutality (the user, 2026-12-17: three lists)
    inline constexpr const char *kFatalityLines[] = {
        "Performing a fatality", "Finishing them", "Flawless execution", "No mercy", "Fatality!",
    };
    inline constexpr const char *kMultalityLines[] = {
        "Performing a multality", "Finishing them all", "None left standing", "Multality!",
    };
    inline constexpr const char *kBrutalityLines[] = {
        "Performing a brutality", "Tearing them apart", "Blow after blow", "Brutality!",
    };
    // Versus (the user, 2026-12-17): a finisher between two fighters, {1} the one performing it, {2} the other
    inline constexpr const char *kVersusFatalityLines[] = {
        "{1} finishes {2}", "{1} shows {2} no mercy", "{2} falls to {1}'s fatality", "{1} delivers the final blow to {2}",
        "Fatality! {1} over {2}",
    };
    inline constexpr const char *kVersusBrutalityLines[] = {
        "{1} brutalizes {2}", "{1} tears {2} apart", "{2} takes {1}'s brutality", "Brutality! {1} over {2}",
    };
    // the longest line kept (Discord's state line holds 128 bytes, the level and " - " come before it)
    constexpr size_t kMaxLineBytes = 80u;

    struct LineTables
    {
        std::vector<std::string> cutscene, exploring, fatality, multality, brutality, versusFatality, versusBrutality;
    };

    // A Versus line with its fighters: {1} the one performing the finisher, {2} the other
    inline std::string versusLine(std::string line, const std::string &performer, const std::string &other)
    {
        for (const auto &[mark, name] : {std::pair<std::string, const std::string &>{"{1}", performer},
                                         std::pair<std::string, const std::string &>{"{2}", other}})
            for (size_t at = line.find(mark); at != std::string::npos; at = line.find(mark, at + name.size()))
                line.replace(at, mark.size(), name);
        return line;
    }

    inline LineTables tableLines()
    {
        LineTables t;
        t.cutscene.assign(std::begin(kCutsceneLines), std::end(kCutsceneLines));
        t.exploring.assign(std::begin(kExploringLines), std::end(kExploringLines));
        t.fatality.assign(std::begin(kFatalityLines), std::end(kFatalityLines));
        t.multality.assign(std::begin(kMultalityLines), std::end(kMultalityLines));
        t.brutality.assign(std::begin(kBrutalityLines), std::end(kBrutalityLines));
        t.versusFatality.assign(std::begin(kVersusFatalityLines), std::end(kVersusFatalityLines));
        t.versusBrutality.assign(std::begin(kVersusBrutalityLines), std::end(kVersusBrutalityLines));
        return t;
    }

    // A line as kept: spaces trimmed, cut at its last space before kMaxLineBytes when longer
    inline std::string keptLine(std::string line)
    {
        const size_t first = line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos)
            return {};
        line = line.substr(first, line.find_last_not_of(" \t\r\n") - first + 1);
        if (line.size() > kMaxLineBytes)
        {
            const size_t space = line.rfind(' ', kMaxLineBytes);
            line.resize(space != std::string::npos && space > 0 ? space : kMaxLineBytes);
        }
        return line;
    }

    // The lines of a list ending with nullptr (discord_lines.h), empty ones skipped; the fallback when none is left
    inline std::vector<std::string> linesOf(const char *const *list, const std::vector<std::string> &fallback)
    {
        std::vector<std::string> lines;
        for (; list && *list; ++list)
            if (std::string line = keptLine(*list); !line.empty())
                lines.push_back(std::move(line));
        return lines.empty() ? fallback : lines;
    }

    // The lines the game uses: config/discord_lines.json as the build compiled it in, else the tables
    inline const LineTables &gameLines()
    {
#ifdef MKSM_DISCORD_LINES
        static const LineTables lines = [] {
            const LineTables tables = tableLines();
            LineTables built;
            built.cutscene = linesOf(mksm_presence_lines::kCutscene, tables.cutscene);
            built.exploring = linesOf(mksm_presence_lines::kExploring, tables.exploring);
            built.fatality = linesOf(mksm_presence_lines::kFatality, tables.fatality);
            built.multality = linesOf(mksm_presence_lines::kMultality, tables.multality);
            built.brutality = linesOf(mksm_presence_lines::kBrutality, tables.brutality);
            built.versusFatality = linesOf(mksm_presence_lines::kVersusFatality, tables.versusFatality);
            built.versusBrutality = linesOf(mksm_presence_lines::kVersusBrutality, tables.versusBrutality);
            return built;
        }();
#else
        static const LineTables lines = tableLines();
#endif
        return lines;
    }

    class ActivityLines
    {
    public:
        static constexpr uint64_t kExploringMs = 300000u;
        enum Kind
        {
            Play,
            Cutscene,
            Fatality,
            Multality,
            Brutality,
            VersusFatality, // Versus: a fatality (or a multality), with {1} and {2} for the fighters (versusLine)
            VersusBrutality,
        };

        // the line for play, a cutscene or a fatality, at nowMs (milliseconds of any steady clock), from the tables
        std::string line(Kind kind, uint64_t nowMs, const LineTables &tables)
        {
            const std::vector<std::string> &lines = kind == Cutscene    ? tables.cutscene
                                                    : kind == Fatality  ? tables.fatality
                                                    : kind == Multality ? tables.multality
                                                    : kind == Brutality ? tables.brutality
                                                    : kind == VersusFatality  ? tables.versusFatality
                                                    : kind == VersusBrutality ? tables.versusBrutality
                                                                        : tables.exploring;
            if (lines.empty())
                return {};
            if (kind != m_kind || (kind == Play && nowMs - m_since >= kExploringMs) || m_last[kind] >= lines.size())
            {
                m_seed = m_seed * 6364136223846793005ull + 1442695040888963407ull + nowMs;
                size_t pick = static_cast<size_t>((m_seed >> 33) % lines.size());
                if (pick == m_last[kind] && lines.size() > 1u)
                    pick = (pick + 1) % lines.size();
                m_last[kind] = pick;
                m_kind = kind;
                m_since = nowMs;
            }
            return lines[m_last[kind]];
        }
        std::string line(bool cutscene, uint64_t nowMs, const LineTables &tables)
        {
            return line(cutscene ? Cutscene : Play, nowMs, tables);
        }
        std::string line(Kind kind, uint64_t nowMs) { return line(kind, nowMs, gameLines()); }
        std::string line(bool cutscene, uint64_t nowMs) { return line(cutscene ? Cutscene : Play, nowMs, gameLines()); }

    private:
        int m_kind = -1;
        uint64_t m_since = 0, m_seed = 0x9E3779B97F4A7C15ull;
        size_t m_last[7] = {SIZE_MAX, SIZE_MAX, SIZE_MAX, SIZE_MAX, SIZE_MAX, SIZE_MAX, SIZE_MAX};
    };

    struct State
    {
        bool frontEnd = true;      // the front end's menus (and the boot, until the front end was seen once)
        std::string area;          // the room's level or arena ("Wu-Shi Academy"), empty when unknown
        uint32_t room = 0;         // the room manager's map number
        Mode mode = Mode::Story;
        std::string hero1, hero2;  // the heroes' names (UTF-8), empty when unknown; hero2 only in two-player modes
        int wins1 = -1, wins2 = -1; // Versus: the matches each fighter won (the HUD's "1 WIN"), -1 unknown
        int rounds1 = -1, rounds2 = -1; // Versus: the rounds each won in this match, -1 unknown
        std::string winner;        // Versus: the match's winner once it is over (after the finishing move)
        std::string activity;      // what the player does: the boss line (BossTracker), a cutscene's or play's line
                                   // (ActivityLines), in Versus a finisher's line; or empty

        bool operator==(const State &o) const
        {
            return frontEnd == o.frontEnd && area == o.area && room == o.room && mode == o.mode && hero1 == o.hero1 &&
                   hero2 == o.hero2 && wins1 == o.wins1 && wins2 == o.wins2 && rounds1 == o.rounds1 &&
                   rounds2 == o.rounds2 && winner == o.winner && activity == o.activity;
        }
        bool operator!=(const State &o) const { return !(*this == o); }
    };

    // What Discord shows: the first line, the second, and the small image's key and tooltip (the presence uses the
    // key only when the Discord application has the images).
    struct Text
    {
        std::string details, state, smallImage, smallText;
    };

    inline const char *modeName(Mode mode)
    {
        switch (mode)
        {
        case Mode::Koop: return "Ko-op";
        case Mode::Versus: return "Versus";
        case Mode::Practice: return "Practice";
        default: return "Story";
        }
    }

    inline Text presenceText(const State &s)
    {
        Text t;
        if (s.frontEnd)
        {
            t.details = "In the menus";
            return t;
        }
        // the characters on the first line, the place on the second (the user, 2026-12-17): player one first, then
        // player two; Versus (the user, 2026-12-17): the match on the first line, the rounds "Scorpion 1 - 0
        // Sub-Zero", a finisher "Scorpion finishes Sub-Zero", the end "Scorpion wins!", and the matches
        // won before the arena on the second, "Wins 1 - 0 · Rooftops"
        const bool twoHeroes = (s.mode == Mode::Koop || s.mode == Mode::Versus) && !s.hero2.empty();
        const bool versus = twoHeroes && s.mode == Mode::Versus && !s.hero1.empty();
        std::string heroes = s.hero1;
        if (twoHeroes && s.hero1.empty())
            heroes = s.hero2;
        else if (versus && !s.winner.empty())
            heroes = s.winner + " wins!";
        else if (versus && !s.activity.empty())
            heroes = s.activity; // a finisher's line with the fighters' names (versusLine)
        else if (versus && s.rounds1 >= 0 && s.rounds2 >= 0)
            heroes = s.hero1 + " " + std::to_string(s.rounds1) + " - " + std::to_string(s.rounds2) + " " + s.hero2;
        else if (twoHeroes)
            heroes = s.hero1 + (s.mode == Mode::Versus ? " vs " : " & ") + s.hero2;
        // Discord's lines: the application's name (its own), the characters, the level; no mode, no pause (the user)
        const int level = survivalLevel(s.room);
        t.details = heroes;
        t.state = level > 0 ? "Survival - Level " + std::to_string(level) : s.area;
        if (t.state.empty())
            t.state = "Playing";
        if (versus && s.wins1 >= 0 && s.wins2 >= 0)
            t.state = "Wins " + std::to_string(s.wins1) + " - " + std::to_string(s.wins2) + " \xC2\xB7 " + t.state;
        // what the player is doing (the user): fighting or having defeated a boss, a cutscene, exploring
        else if (!s.activity.empty() && level == 0)
            t.state += " - " + s.activity;
        t.smallImage = level > 0 ? "survival" : s.mode == Mode::Koop ? "koop" : s.mode == Mode::Story ? "story" : "versus";
        t.smallText = level > 0 ? "Survival" : modeName(s.mode);
        return t;
    }

    // The shared state. The writers change their own parts; the reader takes a copy when the version moved.
    class Store
    {
    public:
        // What the room watcher reads from the game's memory.
        void setWatched(bool frontEnd, uint32_t room, const std::string &area, Mode mode, const std::string &hero1,
                        const std::string &hero2, int wins1 = -1, int wins2 = -1,
                        const std::string &activity = std::string(), int rounds1 = -1, int rounds2 = -1,
                        const std::string &winner = std::string())
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            State next = m_state;
            next.frontEnd = frontEnd;
            next.room = room;
            next.area = area;
            next.mode = mode;
            next.hero1 = hero1;
            next.hero2 = hero2;
            next.wins1 = wins1;
            next.wins2 = wins2;
            next.activity = activity;
            next.rounds1 = rounds1;
            next.rounds2 = rounds2;
            next.winner = winner;
            set(next);
        }

        State get() const
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            return m_state;
        }

        uint64_t version() const
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            return m_version;
        }

        // Set by the presence when it runs (an application id and the setting on): the room watcher reads the game's
        // memory for it only then.
        void setActive(bool on) { m_active.store(on); }
        bool active() const { return m_active.load(); }

    private:
        void set(const State &next)
        {
            if (next == m_state)
                return;
            m_state = next;
            ++m_version;
        }

        mutable std::mutex m_mutex;
        State m_state;
        uint64_t m_version = 0;
        std::atomic<bool> m_active{false};
    };

    // The one store, never destroyed: the room watcher's thread and the presence's may still run while the program ends.
    inline Store &store()
    {
        static Store *const s = new Store;
        return *s;
    }

    // Starts the presence (z_discord_presence.cpp) once settings.ini was read: called by the override module's install.
    void startDiscordPresence();
}
