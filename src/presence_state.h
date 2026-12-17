// What the game is doing, for Discord's Rich Presence (src/z_discord_presence.cpp, docs/QOL.md): the front end or
// play, the level, the game mode, the heroes, Versus' score, the boss being fought. Written by the game's side (the room watcher's host
// thread in mksm_overrides.cpp), read by the presence's own thread: a mutex-guarded state with
// a version that changes with it. presenceText() is the wording, a pure function. No Windows and no runtime
// dependencies, so that tools/tests/presence_test.cpp builds it alone; included by mksm_overrides.cpp and
// z_discord_presence.cpp (not compiled on its own).
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>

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

    struct State
    {
        bool frontEnd = true;      // the front end's menus (and the boot, until the front end was seen once)
        std::string area;          // the room's level or arena ("Wu-Shi Academy"), empty when unknown
        uint32_t room = 0;         // the room manager's map number
        Mode mode = Mode::Story;
        std::string hero1, hero2;  // the heroes' names (UTF-8), empty when unknown; hero2 only in two-player modes
        int wins1 = -1, wins2 = -1; // Versus: the rounds each fighter won, -1 unknown
        std::string boss;          // the boss being fought (UTF-8), empty when none

        bool operator==(const State &o) const
        {
            return frontEnd == o.frontEnd && area == o.area && room == o.room && mode == o.mode && hero1 == o.hero1 &&
                   hero2 == o.hero2 && wins1 == o.wins1 && wins2 == o.wins2 &&
                   boss == o.boss;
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
        // the place on the first line, the characters on the second (the user, 2026-12-17): player one first, then
        // player two; Versus with the score, "Scorpion 1 - 0 Sub-Zero"
        const bool twoHeroes = (s.mode == Mode::Koop || s.mode == Mode::Versus) && !s.hero2.empty();
        std::string heroes = s.hero1;
        if (twoHeroes && s.hero1.empty())
            heroes = s.hero2;
        else if (twoHeroes && s.mode == Mode::Versus && s.wins1 >= 0 && s.wins2 >= 0)
            heroes = s.hero1 + " " + std::to_string(s.wins1) + " - " + std::to_string(s.wins2) + " " + s.hero2;
        else if (twoHeroes)
            heroes = s.hero1 + (s.mode == Mode::Versus ? " vs " : " & ") + s.hero2;
        // Discord's lines: the application's name (its own), the characters, the level; no mode, no pause (the user)
        const int level = survivalLevel(s.room);
        t.details = heroes;
        t.state = level > 0 ? "Survival - Level " + std::to_string(level) : s.area;
        if (t.state.empty())
            t.state = "Playing";
        // a boss while the fight is on (the user: the boss's room alone is not enough, it may be beaten)
        if (!s.boss.empty() && level == 0)
            t.state += " - Fighting " + s.boss;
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
                        const std::string &boss = std::string())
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
            next.boss = boss;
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
