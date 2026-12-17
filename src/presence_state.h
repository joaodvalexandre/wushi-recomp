// What the game is doing, for Discord's Rich Presence (src/z_discord_presence.cpp, docs/QOL.md): the front end or
// play, the area, the game mode, the heroes, paused, Photo Mode. Written by the game's side (the room watcher's host
// thread and the Photo Mode hooks of mksm_overrides.cpp), read by the presence's own thread: a mutex-guarded state with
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

    // The area of a room's name as the room table has it ("Wu Shi - Map 06" -> "Wu Shi"): the last " - Map ..." part
    // taken away, spaces trimmed.
    inline std::string areaOfRoom(const std::string &roomName)
    {
        std::string area = roomName;
        const size_t at = area.rfind(" - ");
        if (at != std::string::npos && area.compare(at + 3, 3, "Map") == 0)
            area.erase(at);
        const size_t first = area.find_first_not_of(' ');
        if (first == std::string::npos)
            return {};
        const size_t last = area.find_last_not_of(' ');
        return area.substr(first, last - first + 1);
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
        std::string area;          // the room's area ("Wu Shi"), empty when unknown
        uint32_t room = 0;         // the room manager's map number
        Mode mode = Mode::Story;
        std::string hero1, hero2;  // the heroes' names (UTF-8), empty when unknown; hero2 only in two-player modes
        bool paused = false;       // a menu of play is up (the pause menu, the Start menu, a box waiting)
        bool photo = false;        // Photo Mode

        bool operator==(const State &o) const
        {
            return frontEnd == o.frontEnd && area == o.area && room == o.room && mode == o.mode && hero1 == o.hero1 &&
                   hero2 == o.hero2 && paused == o.paused && photo == o.photo;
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
        const bool twoHeroes = (s.mode == Mode::Koop || s.mode == Mode::Versus) && !s.hero2.empty();
        std::string heroes = s.hero1;
        if (twoHeroes)
            heroes = s.hero1.empty() ? s.hero2 : s.hero1 + (s.mode == Mode::Versus ? " vs " : " & ") + s.hero2;
        const int level = survivalLevel(s.room);
        if (level > 0)
        {
            t.details = heroes.empty() ? std::string("Survival Mode") : heroes;
            t.state = "Survival - Level " + std::to_string(level);
            t.smallImage = "survival";
            t.smallText = s.mode == Mode::Koop ? "Survival, Ko-op" : "Survival";
        }
        else
        {
            t.details = s.area.empty() ? std::string("Playing") : s.area;
            t.state = heroes.empty() ? std::string(modeName(s.mode)) : heroes + " - " + modeName(s.mode);
            t.smallImage = s.mode == Mode::Koop ? "koop" : s.mode == Mode::Story ? "story" : "versus";
            t.smallText = modeName(s.mode);
        }
        if (s.photo)
            t.state = "Photo Mode";
        else if (s.paused)
            t.state += " (paused)";
        return t;
    }

    // The shared state. The writers change their own parts; the reader takes a copy when the version moved.
    class Store
    {
    public:
        // What the room watcher reads from the game's memory (everything but Photo Mode).
        void setWatched(bool frontEnd, uint32_t room, const std::string &area, Mode mode, const std::string &hero1,
                        const std::string &hero2, bool paused)
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            State next = m_state;
            next.frontEnd = frontEnd;
            next.room = room;
            next.area = area;
            next.mode = mode;
            next.hero1 = hero1;
            next.hero2 = hero2;
            next.paused = paused;
            set(next);
        }

        void setPhoto(bool on)
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            State next = m_state;
            next.photo = on;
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
