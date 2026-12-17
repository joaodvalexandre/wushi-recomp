// Standalone test of src/presence_state.h (what Discord's Rich Presence shows). Plain C++17, no dependencies:
//   g++ -std=c++17 -I src tools/tests/presence_test.cpp -o /tmp/presence_test && /tmp/presence_test
//   (MSVC: cl /std:c++17 /EHsc /I src tools\tests\presence_test.cpp)
#include "presence_state.h"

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
    // Versus: the score, when known
    {
        State v = play("Rooftops", Mode::Versus, "Scorpion", "Sub-Zero");
        EQ(presenceText(v).details, "Scorpion vs Sub-Zero");
        EQ(presenceText(v).state, "Rooftops");
        v.wins1 = 1;
        v.wins2 = 0;
        EQ(presenceText(v).details, "Scorpion 1 - 0 Sub-Zero");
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
    // a boss while the fight is on
    {
        State s = play("Living Forest", Mode::Story, "Kung Lao");
        s.boss = "Reptile";
        EQ(presenceText(s).state, "Living Forest - Fighting Reptile");
        EQ(presenceText(s).details, "Kung Lao");
        s.boss.clear();
        EQ(presenceText(s).state, "Living Forest");
    }

    // the store: a version per change, none for the same state
    {
        Store store;
        CHECK(store.version() == 0u);
        store.setWatched(false, 6u, "Wu-Shi Academy", Mode::Story, "Kung Lao", "");
        CHECK(store.version() == 1u);
        store.setWatched(false, 6u, "Wu-Shi Academy", Mode::Story, "Kung Lao", "");
        CHECK(store.version() == 1u);
        store.setWatched(false, 180u, "Rooftops", Mode::Versus, "Scorpion", "Sub-Zero", 1, 0);
        CHECK(store.version() == 2u);
        const State s = store.get();
        CHECK(s.wins1 == 1 && s.wins2 == 0);
        EQ(s.area, "Rooftops");
        store.setWatched(true, 6u, "Wu-Shi Academy", Mode::Story, "Kung Lao", "");
        CHECK(store.version() == 3u);
        EQ(presenceText(store.get()).details, "In the menus");
    }

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
