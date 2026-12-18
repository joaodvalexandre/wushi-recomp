// Standalone test of src/presence_state.h (what Discord's Rich Presence shows). Plain C++17, no dependencies:
//   g++ -std=c++17 -I src tools/tests/presence_test.cpp -o /tmp/presence_test && /tmp/presence_test
//   (MSVC: cl /std:c++17 /EHsc /I src tools\tests\presence_test.cpp)
#include "presence_state.h"

#include <algorithm>
#include <cstdio>
#include <string>

using namespace mksm_presence;

static int g_failures = 0, g_checks = 0;

static void checkEq(const std::string &got, const std::string &want, const char *what, int line)
{
    ++g_checks;
    if (got != want)
    {
        ++g_failures;
        std::printf("FAIL line %d: %s: got \"%s\", want \"%s\"\n", line, what, got.c_str(), want.c_str());
    }
}
#define EQ(got, want) checkEq((got), (want), #got, __LINE__)
#define CHECK(cond) checkEq((cond) ? "true" : "false", "true", #cond, __LINE__)

static State play(const char *area, Mode mode, const char *hero1, const char *hero2 = "", uint32_t room = 6u)
{
    State s;
    s.frontEnd = false;
    s.area = area;
    s.room = room;
    s.mode = mode;
    s.hero1 = hero1;
    s.hero2 = hero2;
    return s;
}

int main()
{
    // the level of a story room, by the Load Game list's ranges
    EQ(levelOfRoom(0x00u), "Soul Tombs");
    EQ(levelOfRoom(0x1Eu), "Soul Tombs");
    EQ(levelOfRoom(0x21u), "Wasteland");
    EQ(levelOfRoom(0x4Au), "Foundry");
    EQ(levelOfRoom(0x65u), "Goro's Lair"); // "Wu Shi - Map 06" in the room table
    EQ(levelOfRoom(0x67u), "Wu-Shi Academy");
    EQ(levelOfRoom(0x93u), "Living Forest");
    EQ(levelOfRoom(0xA0u), "Netherrealm");
    EQ(levelOfRoom(0xA1u), "");                       // Survival 2
    EQ(levelOfRoom(0xC3u), "Evil Monastery");
    EQ(levelOfRoom(180u), "");                        // Rooftops, an arena

    // the game's text as UTF-8
    EQ(fromGameText("Kung Lao"), "Kung Lao");
    EQ(fromGameText(std::string("Liu\nKang")), "Liu Kang");
    EQ(fromGameText(std::string("Sh\xE3o Kahn ")), "Sh\xC3\xA3o Kahn");
    EQ(titleCase("KUNG LAO"), "Kung Lao");
    EQ(titleCase("SUB-ZERO"), "Sub-Zero");
    EQ(titleCase("Liu Kang"), "Liu Kang");
    EQ(titleCase("SH\xC3\x83O KAHN"), "Sh\xC3\x83o Kahn");
    EQ(fromGameText(std::string(80, 'x')), std::string(48, 'x'));

    // the Survival arenas
    CHECK(survivalLevel(161u) == 1);
    CHECK(survivalLevel(166u) == 6);
    CHECK(survivalLevel(187u) == 7);
    CHECK(survivalLevel(190u) == 9);
    CHECK(survivalLevel(6u) == 0);

    // the map's name
    EQ(placeOfRoom("Wu Shi - Map 06"), "Wu Shi - Map 6");
    EQ(placeOfRoom("Forest - Map 10"), "Forest - Map 10");
    EQ(placeOfRoom("Rooftops"), "Rooftops");
    EQ(placeOfRoom("Survival 2 -"), "Survival 2");
    EQ(placeOfRoom("  Foundry - Map 1 "), "Foundry - Map 1");
    EQ(placeOfRoom(""), "");

    // the menus
    {
        const Text t = presenceText(State{});
        EQ(t.details, "In the menus");
        EQ(t.state, "");
        EQ(t.smallImage, "");
    }
    // the characters, then the map; no mode
    {
        const Text t = presenceText(play("Wu-Shi Academy", Mode::Story, "Kung Lao"));
        EQ(t.details, "Kung Lao");
        EQ(t.state, "Wu-Shi Academy");
        EQ(t.smallImage, "story");
    }
    // one hero in one-player play, even when the second slot holds the unseen monk
    EQ(presenceText(play("Wu-Shi Academy", Mode::Story, "Kung Lao", "Liu Kang")).details, "Kung Lao");
    // Ko-op: player one first
    EQ(presenceText(play("Goro's Lair", Mode::Koop, "Liu Kang", "Kung Lao")).details, "Liu Kang & Kung Lao");
    EQ(presenceText(play("Goro's Lair", Mode::Koop, "", "Kung Lao")).details, "Kung Lao");
    // Versus (the user, 2026-12-17): the rounds on the first line, a finisher between the names, the winner, and
    // the matches won before the arena on the second
    {
        State v = play("Rooftops", Mode::Versus, "Scorpion", "Sub-Zero");
        EQ(presenceText(v).details, "Scorpion vs Sub-Zero");
        EQ(presenceText(v).state, "Rooftops");
        v.rounds1 = 0;
        v.rounds2 = 0;
        EQ(presenceText(v).details, "Scorpion 0 - 0 Sub-Zero");
        v.rounds1 = 2;
        EQ(presenceText(v).details, "Scorpion 2 - 0 Sub-Zero");
        v.wins1 = 1;
        v.wins2 = 0;
        EQ(presenceText(v).state, "Wins 1 - 0 \xC2\xB7 Rooftops");
        v.activity = versusLine("{1} finishes {2}", "Scorpion", "Sub-Zero");
        EQ(presenceText(v).details, "Scorpion finishes Sub-Zero");
        EQ(versusLine("{2} falls to {1}'s fatality, {1}!", "Scorpion", "Sub-Zero"),
           "Sub-Zero falls to Scorpion's fatality, Scorpion!");
        EQ(versusLine("No names", "Scorpion", "Sub-Zero"), "No names");
        EQ(versusLine("{1} and {1}", "{1}", "x"), "{1} and {1}");
        {
            ActivityLines vs;
            const std::string line = vs.line(ActivityLines::VersusBrutality, 1000u, tableLines());
            CHECK(line.find("{1}") != std::string::npos);
        }
        EQ(presenceText(v).state, "Wins 1 - 0 \xC2\xB7 Rooftops");
        v.winner = "Scorpion";
        EQ(presenceText(v).details, "Scorpion wins!");
        EQ(presenceText(play("Rooftops", Mode::Practice, "Scorpion", "Sub-Zero")).details, "Scorpion");
    }
    // no names, no map
    EQ(presenceText(play("", Mode::Story, "")).details, "");
    EQ(presenceText(play("", Mode::Story, "")).state, "Playing");
    // Survival, by its room
    {
        const Text t = presenceText(play("Survival 4", Mode::Story, "Kung Lao", "Liu Kang", 163u));
        EQ(t.details, "Kung Lao");
        EQ(t.state, "Survival - Level 3");
        EQ(t.smallImage, "survival");
        EQ(presenceText(play("Survival 31", Mode::Koop, "Liu Kang", "Kung Lao", 190u)).state, "Survival - Level 9");
    }
    // several bosses at once
    EQ(joinNames({}), "");
    EQ(joinNames({"Kitana"}), "Kitana");
    EQ(joinNames({"Kitana", "Jade"}), "Kitana & Jade");
    EQ(joinNames({"Kitana", "Mileena", "Jade"}), "Kitana, Mileena & Jade");

    // the boss tracker: the bar's fight, the defeat shown a fixed time, the ally after it, a death
    {
        using V = std::vector<std::string>;
        const V none, sub = {"Sub-Zero"};
        BossTracker t;
        EQ(t.update("Wasteland", none, false, false, true, 0), "");                       // reached, no bar
        EQ(t.update("Wasteland", sub, false, false, true, 1000), "Fighting Sub-Zero");      // the bar
        EQ(t.update("Wasteland", none, false, false, true, 2000), "Fighting Sub-Zero");     // the bar gone a moment
        EQ(t.update("Wasteland", none, true, false, true, 3000), "Defeated Sub-Zero");      // the cutscene
        EQ(t.update("Wasteland", none, false, false, true, 20000), "Defeated Sub-Zero");    // after it, still the fixed time
        EQ(t.update("Wasteland", none, false, false, true, 33000), "");                     // 30 s: gone; the ally has no bar
        EQ(t.update("Wasteland", none, false, false, true, 40000), "");
        // a death is no defeat: the fight's line stays through its scenes, until play without the bar
        BossTracker d;
        EQ(d.update("Netherrealm", {"Scorpion"}, false, false, true, 0), "Fighting Scorpion");
        EQ(d.update("Netherrealm", none, false, false, false, 1000), "Fighting Scorpion");
        EQ(d.update("Netherrealm", none, true, false, true, 2000), "Fighting Scorpion");    // the death's cutscene
        EQ(d.update("Netherrealm", none, false, false, true, 8000), "Fighting Scorpion");   // before its scene
        EQ(d.update("Netherrealm", none, true, false, true, 15000), "Fighting Scorpion");   // the retry's scene
        EQ(d.update("Netherrealm", none, false, false, true, 20000), "");                   // play, no bar yet
        EQ(d.update("Netherrealm", none, true, false, true, 21000), "");                    // no defeat after it
        EQ(d.update("Netherrealm", {"Scorpion"}, false, false, true, 30000), "Fighting Scorpion");
        // the bar hidden a while after the last hit, the boss still standing and hit: the fight goes on; won,
        // its scene the defeat; the ally after it, standing and hit, is no fight
        BossTracker h;
        EQ(h.update("Wasteland", sub, false, false, true, 0, sub), "Fighting Sub-Zero");
        EQ(h.update("Wasteland", none, false, false, true, 20000, sub), "Fighting Sub-Zero");
        EQ(h.update("Wasteland", none, false, false, true, 40000, sub), "Fighting Sub-Zero");
        EQ(h.update("Wasteland", sub, false, false, true, 41000, sub), "Fighting Sub-Zero");
        EQ(h.update("Wasteland", none, true, true, true, 42000, sub), "Defeated Sub-Zero");
        EQ(h.update("Wasteland", none, false, true, true, 80000, sub), "");
        EQ(h.update("Wasteland", sub, false, true, true, 90000, sub), "");
        // a fight left by another room: its scene is no defeat; a defeat shown stays over a room change
        BossTracker r;
        const V sisters = {"Kitana", "Mileena", "Jade"};
        EQ(r.update("Evil Monastery", sisters, false, false, true, 0, sisters), "Fighting Kitana, Mileena & Jade");
        r.roomChanged();
        EQ(r.update("Evil Monastery", none, true, false, true, 4000), "");
        BossTracker r2;
        EQ(r2.update("Wasteland", sub, false, false, true, 0, sub), "Fighting Sub-Zero");
        EQ(r2.update("Wasteland", none, true, false, true, 1000, sub), "Defeated Sub-Zero");
        r2.roomChanged();
        EQ(r2.update("Wasteland", none, false, false, true, 5000), "Defeated Sub-Zero");
        // a fight without a cutscene after it ends 5 s after the bar
        BossTracker q;
        EQ(q.update("Foundry", {"Kintaro"}, false, false, true, 0), "Fighting Kintaro");
        EQ(q.update("Foundry", none, false, false, true, 4000), "Fighting Kintaro");
        EQ(q.update("Foundry", none, false, false, true, 6000), "");
        // a script's battle (Sub-Zero's): fighting from its start, defeated when its flag drops, the ally after it
        BossTracker s;
        EQ(s.update("Wasteland", sub, false, true, true, 0), "Fighting Sub-Zero");
        EQ(s.update("Wasteland", sub, false, true, true, 9000), "Fighting Sub-Zero");
        EQ(s.update("Wasteland", none, false, false, true, 10000), "Defeated Sub-Zero");
        EQ(s.update("Wasteland", none, true, false, true, 12000), "Defeated Sub-Zero"); // its cutscene
        EQ(s.update("Wasteland", none, false, false, true, 41000), "");                 // 30 s
        // the death as the game makes it: the health 0, then 1 for the boss's finishing scene while its bar is
        // still drawn, the scene, the Game Over; no defeat, and the retried fight counts again
        BossTracker k;
        EQ(k.update("Wasteland", sub, false, false, true, 0), "Fighting Sub-Zero");
        EQ(k.update("Wasteland", sub, false, false, false, 500), "Fighting Sub-Zero");
        EQ(k.update("Wasteland", sub, false, false, true, 1000), "Fighting Sub-Zero");      // health 1, the bar drawn
        CHECK(k.down());
        EQ(k.update("Wasteland", none, false, false, true, 1500), "Fighting Sub-Zero");
        EQ(k.update("Wasteland", none, true, false, true, 2000), "Fighting Sub-Zero");      // the finishing scene
        EQ(k.update("Wasteland", sub, false, false, true, 30000), "Fighting Sub-Zero");      // the retry, bar at once
        CHECK(!k.down());
        EQ(k.update("Wasteland", none, true, false, true, 31000), "Defeated Sub-Zero");
        // as the user's win went: the bar's fight, the script's flag set with the scene after it, the defeat for
        // 30 s, the flag still set in play with the ally Sub-Zero: no new fight with him; his bar would be one
        BossTracker w;
        EQ(w.update("Wasteland", sub, false, false, true, 0), "Fighting Sub-Zero");
        EQ(w.update("Wasteland", sub, true, true, true, 1000), "Defeated Sub-Zero");
        EQ(w.update("Wasteland", none, true, true, true, 20000), "Defeated Sub-Zero");
        EQ(w.update("Wasteland", none, true, true, true, 31500), "");
        EQ(w.update("Wasteland", sub, false, true, true, 40000), "");
        EQ(w.update("Wasteland", sub, false, true, true, 90000), "");
        EQ(w.update("Wasteland", none, false, false, true, 92000), "");                     // the next room: flag cleared
        EQ(w.update("Wasteland", sub, false, false, true, 95000), "Fighting Sub-Zero");
        // a death in a script's battle: no defeat, the flag cleared by the room's reload
        BossTracker sd;
        EQ(sd.update("Wasteland", sub, false, true, true, 0), "Fighting Sub-Zero");
        EQ(sd.update("Wasteland", sub, false, true, false, 1000), "Fighting Sub-Zero");
        EQ(sd.update("Wasteland", none, false, false, true, 12000), "");
        // three at once
        BossTracker m;
        EQ(m.update("Evil Monastery", {"Kitana", "Mileena", "Jade"}, false, false, true, 0), "Fighting Kitana, Mileena & Jade");
        EQ(m.update("Evil Monastery", {"Kitana", "Jade"}, false, false, true, 1000), "Fighting Kitana & Jade");
        EQ(m.update("Evil Monastery", none, true, false, true, 2000), "Defeated Kitana, Mileena & Jade");
    }

    // the lines of the cutscenes and the play: kept while the state lasts, a new one at each change, never the same
    // twice running, play's changed every 5 min
    {
        ActivityLines l;
        const std::string a = l.line(false, 0);
        EQ(l.line(false, 1000), a);
        const std::string c = l.line(true, 2000);
        bool inTable = false;
        for (const char *s : kCutsceneLines)
            inTable = inTable || c == s;
        CHECK(inTable);
        EQ(l.line(true, 60000), c);
        const std::string b = l.line(false, 61000);
        CHECK(b != a);
        CHECK(l.line(false, 61000 + ActivityLines::kExploringMs) != b);
        std::string last = c;
        for (int i = 0; i < 20; ++i)
        {
            l.line(false, 70000u * (i + 2));
            const std::string next = l.line(true, 70000u * (i + 2) + 10);
            CHECK(next != last);
            last = next;
        }
    }

    // the lists of config/discord_lines.json as the build writes them: trimmed, long lines cut, empty ones skipped,
    // the tables for an empty list
    {
        const char *const list[] = {"  The gods speak  ", "", "   ", "Kahn laughs", nullptr};
        const std::vector<std::string> l = linesOf(list, {"fallback"});
        CHECK(l.size() == 2u);
        EQ(l[0], "The gods speak");
        EQ(l[1], "Kahn laughs");
        const char *const none[] = {nullptr};
        CHECK(linesOf(none, {"fallback"}) == std::vector<std::string>{"fallback"});
        EQ(keptLine(std::string(70, 'a') + " " + std::string(30, 'b')), std::string(70, 'a'));
        EQ(keptLine(std::string(90, 'c')), std::string(80, 'c'));
        CHECK(gameLines().cutscene == tableLines().cutscene); // no discord_lines.h here: the tables
        CHECK(gameLines().fatality == tableLines().fatality);
        CHECK(gameLines().multality == tableLines().multality);
        CHECK(gameLines().brutality == tableLines().brutality);
        {
            // each finisher from its own list
            ActivityLines k;
            const std::string m = k.line(ActivityLines::Multality, 0);
            CHECK(std::find(std::begin(kMultalityLines), std::end(kMultalityLines), m) != std::end(kMultalityLines));
            const std::string b = k.line(ActivityLines::Brutality, 1000);
            CHECK(std::find(std::begin(kBrutalityLines), std::end(kBrutalityLines), b) != std::end(kBrutalityLines));
        }
        {
            // a fatality's line: from its list, kept while it lasts, play's line again after it
            ActivityLines f;
            const std::string play = f.line(ActivityLines::Play, 0);
            const std::string fat = f.line(ActivityLines::Fatality, 1000);
            CHECK(std::find(std::begin(kFatalityLines), std::end(kFatalityLines), fat) != std::end(kFatalityLines));
            EQ(f.line(ActivityLines::Fatality, 4000), fat);
            const std::string after = f.line(ActivityLines::Play, 6000);
            CHECK(std::find(std::begin(kExploringLines), std::end(kExploringLines), after) != std::end(kExploringLines));
            CHECK(!play.empty());
        }
        ActivityLines one;
        LineTables single;
        single.exploring = {"Only one"};
        single.cutscene = {"Scene"};
        EQ(one.line(false, 0, single), "Only one");
        EQ(one.line(false, ActivityLines::kExploringMs, single), "Only one");
        EQ(one.line(true, ActivityLines::kExploringMs + 1, single), "Scene");
    }

    // a boss while the fight is on
    {
        State s = play("Living Forest", Mode::Story, "Kung Lao");
        s.activity = "Fighting Reptile";
        EQ(presenceText(s).state, "Living Forest - Fighting Reptile");
        EQ(presenceText(s).details, "Kung Lao");
        s.activity.clear();
        EQ(presenceText(s).state, "Living Forest");
        s.activity = "Exploring";
        EQ(presenceText(s).state, "Living Forest - Exploring");
        s.room = 163u; // Survival keeps its line
        EQ(presenceText(s).state, "Survival - Level 3");
    }

    // the store: a version per change, none for the same state
    {
        Store store;
        CHECK(store.version() == 0u);
        store.setWatched(false, 6u, "Wu-Shi Academy", Mode::Story, "Kung Lao", "");
        CHECK(store.version() == 1u);
        store.setWatched(false, 6u, "Wu-Shi Academy", Mode::Story, "Kung Lao", "");
        CHECK(store.version() == 1u);
        store.setWatched(false, 180u, "Rooftops", Mode::Versus, "Scorpion", "Sub-Zero", 1, 0, "", 2, 1, "Scorpion");
        CHECK(store.version() == 2u);
        const State s = store.get();
        CHECK(s.wins1 == 1 && s.wins2 == 0 && s.rounds1 == 2 && s.rounds2 == 1);
        EQ(s.winner, "Scorpion");
        EQ(s.area, "Rooftops");
        store.setWatched(true, 6u, "Wu-Shi Academy", Mode::Story, "Kung Lao", "");
        CHECK(store.version() == 3u);
        EQ(presenceText(store.get()).details, "In the menus");
    }

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
