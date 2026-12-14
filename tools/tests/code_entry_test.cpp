// Standalone test of launcher/src/code_entry.h (the launcher's code entry for the hook menu's switch); the same cases
// are in launcher/tests/launcher_tests.cpp. Plain C++17:
//   g++ -std=c++17 -I launcher/src tools/tests/code_entry_test.cpp -o /tmp/code_entry_test && /tmp/code_entry_test
#include "code_entry.h"

#include <cstdio>

static int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                     \
    do                                                                  \
    {                                                                   \
        ++g_checks;                                                     \
        if (!(cond))                                                    \
        {                                                               \
            ++g_failures;                                               \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

static bool enter(code_entry::Matcher &m, std::initializer_list<int> tokens, double start, double step)
{
    bool done = false;
    double now = start;
    for (int token : tokens)
    {
        done = m.feed(token, now) || done;
        now += step;
    }
    return done;
}

int main()
{
    // the launcher's own cases
    {
        code_entry::Matcher m{{1, 2, 3, 3, 4}, 2.0};
        CHECK(!m.feed(1, 0.0) && !m.feed(2, 0.5) && !m.feed(3, 1.0) && !m.feed(3, 1.5) && m.feed(4, 2.0));
        CHECK(m.matched == 0);
        CHECK(!m.feed(1, 10.0) && !m.feed(2, 10.5) && !m.feed(3, 13.0) && !m.feed(3, 13.5) && !m.feed(4, 14.0));
        CHECK(!m.feed(1, 20.0) && !m.feed(2, 20.1) && !m.feed(0, 20.2) && m.matched == 0);
        CHECK(!m.feed(1, 21.0) && !m.feed(2, 21.1) && !m.feed(1, 21.2) && m.matched == 1);
        CHECK(!m.feed(2, 21.3) && !m.feed(3, 21.4) && !m.feed(3, 21.5) && m.feed(4, 21.6));
        code_entry::Matcher empty;
        CHECK(!empty.feed(1, 0.0));
    }
    // each input within the window of the one before: exactly the window is still in time, a hair over is not
    {
        code_entry::Matcher m{{1, 2}, 2.0};
        CHECK(!m.feed(1, 0.0) && m.feed(2, 2.0));
        CHECK(!m.feed(1, 10.0) && !m.feed(2, 12.001));
    }
    // the window runs from the last input, a wrong one included
    {
        code_entry::Matcher m{{1, 2, 3}, 2.0};
        CHECK(!m.feed(1, 0.0) && !m.feed(2, 1.5) && !m.feed(9, 3.0) && !m.feed(1, 4.5) && !m.feed(2, 6.0) && m.feed(3, 7.5));
    }
    // a one-input code, and a code that repeats an input
    {
        code_entry::Matcher one{{5}, 2.0};
        CHECK(one.feed(5, 0.0) && one.feed(5, 0.1) && !one.feed(4, 0.2));
        code_entry::Matcher twice{{1, 1, 2}, 2.0};
        CHECK(enter(twice, {1, 1, 1, 2}, 0.0, 0.1)); // an extra 1 first: the code is still found
        CHECK(!enter(twice, {1, 2}, 5.0, 0.1));
    }
    // a code that begins with a copy of its own end: a wrong input inside it keeps what still counts
    {
        code_entry::Matcher m{{1, 2, 1, 3}, 2.0};
        CHECK(enter(m, {1, 2, 1, 2, 1, 3}, 0.0, 0.1));
        CHECK(m.matched == 0);
        code_entry::Matcher n{{1, 1, 1, 2}, 2.0};
        CHECK(enter(n, {1, 1, 1, 1, 1, 2}, 0.0, 0.1));
        code_entry::Matcher o{{1, 2, 3}, 2.0};
        CHECK(!enter(o, {1, 2, 1, 3}, 0.0, 0.1)); // 1 2 1 3 is not 1 2 3
        CHECK(!enter(o, {1, 3, 2}, 5.0, 0.1));
    }
    // the hook menu's code: down, forward, back, back, kick
    {
        enum { Other, Down, Forward, Back, Kick };
        code_entry::Matcher m{{Down, Forward, Back, Back, Kick}, 2.0};
        CHECK(!enter(m, {Other, Down, Forward, Back, Kick, Kick}, 0.0, 0.2));
        CHECK(enter(m, {Down, Forward, Back, Back, Kick}, 5.0, 0.2));
        CHECK(enter(m, {Back, Down, Down, Forward, Back, Back, Kick}, 10.0, 0.2)); // a repeated first input
    }
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
