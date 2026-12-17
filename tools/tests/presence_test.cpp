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
    // the area of a room's name
    EQ(areaOfRoom("Wu Shi - Map 06"), "Wu Shi");
    EQ(areaOfRoom("Tombs - Map 1"), "Tombs");
    EQ(areaOfRoom("Goro's Lair"), "Goro's Lair");
    EQ(areaOfRoom("Shao Kahn - Arena - Map 2"), "Shao Kahn - Arena");
    EQ(areaOfRoom("  Foundry - Map 1 "), "Foundry");
    EQ(areaOfRoom(""), "");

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

    // the menus
    {
        const Text t = presenceText(State{});
        EQ(t.details, "In the menus");
        EQ(t.state, "");
        EQ(t.smallImage, "");
    }
    // Story
    {
        const Text t = presenceText(play("Wu Shi", Mode::Story, "Kung Lao"));
        EQ(t.details, "Wu Shi");
        EQ(t.state, "Kung Lao - Story");
        EQ(t.smallImage, "story");
        EQ(t.smallText, "Story");
    }
    // Story keeps one hero even when the second slot holds the unseen monk
    EQ(presenceText(play("Wu Shi", Mode::Story, "Kung Lao", "Liu Kang")).state, "Kung Lao - Story");
    // Ko-op
    {
        const Text t = presenceText(play("Wu Shi", Mode::Koop, "Liu Kang", "Kung Lao"));
        EQ(t.state, "Liu Kang & Kung Lao - Ko-op");
        EQ(t.smallImage, "koop");
        EQ(t.smallText, "Ko-op");
    }
    // Versus and Practice
    {
        const Text t = presenceText(play("The Wastelands", Mode::Versus, "Scorpion", "Sub-Zero"));
        EQ(t.details, "The Wastelands");
        EQ(t.state, "Scorpion vs Sub-Zero - Versus");
        EQ(t.smallImage, "versus");
        const Text p = presenceText(play("The Wastelands", Mode::Practice, "Scorpion", "Sub-Zero"));
        EQ(p.state, "Scorpion - Practice");
        EQ(p.smallImage, "versus");
        EQ(p.smallText, "Practice");
    }
    // no names known: the mode alone; no area: "Playing"
    EQ(presenceText(play("", Mode::Story, "")).details, "Playing");
    EQ(presenceText(play("Wu Shi", Mode::Story, "")).state, "Story");
    EQ(presenceText(play("Wu Shi", Mode::Koop, "", "Kung Lao")).state, "Kung Lao - Ko-op");
    // Survival, by its room
    {
        const Text t = presenceText(play("Survival", Mode::Story, "Kung Lao", "Liu Kang", 163u));
        EQ(t.details, "Kung Lao");
        EQ(t.state, "Survival - Level 3");
        EQ(t.smallImage, "survival");
        EQ(t.smallText, "Survival");
        const Text k = presenceText(play("Survival", Mode::Koop, "Liu Kang", "Kung Lao", 190u));
        EQ(k.details, "Liu Kang & Kung Lao");
        EQ(k.state, "Survival - Level 9");
        EQ(k.smallText, "Survival, Ko-op");
        EQ(presenceText(play("Survival", Mode::Story, "", "", 161u)).details, "Survival Mode");
    }
    // paused, Photo Mode
    {
        State s = play("Wu Shi", Mode::Story, "Kung Lao");
        s.paused = true;
        EQ(presenceText(s).state, "Kung Lao - Story (paused)");
        s.photo = true;
        EQ(presenceText(s).state, "Photo Mode");
        EQ(presenceText(s).details, "Wu Shi");
    }

    // the store: a version per change, none for the same state
    {
        Store store;
        CHECK(store.version() == 0u);
        store.setWatched(false, 6u, "Wu Shi", Mode::Story, "Kung Lao", "", false);
        CHECK(store.version() == 1u);
        store.setWatched(false, 6u, "Wu Shi", Mode::Story, "Kung Lao", "", false);
        CHECK(store.version() == 1u);
        store.setPhoto(true);
        CHECK(store.version() == 2u);
        const State s = store.get();
        CHECK(s.photo);
        EQ(s.area, "Wu Shi");
        store.setWatched(true, 6u, "Wu Shi", Mode::Story, "Kung Lao", "", false);
        CHECK(store.get().photo); // the watcher leaves Photo Mode's part alone
        EQ(presenceText(store.get()).details, "In the menus");
    }

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
