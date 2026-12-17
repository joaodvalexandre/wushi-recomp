// Standalone test of src/menu_mouse.h (the mouse in the game's menus). Plain C++17, no dependencies:
//   g++ -std=c++17 -I src -I ps2x-toolkit/ps2xRuntime/include tools/tests/menu_mouse_test.cpp -o /tmp/menu_mouse_test
//   && /tmp/menu_mouse_test
#include "menu_mouse.h"

#include <cstdio>

using namespace menu_mouse;

static int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                                                  \
    do                                                                                               \
    {                                                                                                \
        ++g_checks;                                                                                  \
        if (!(cond))                                                                                 \
        {                                                                                            \
            ++g_failures;                                                                            \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                              \
        }                                                                                            \
    } while (0)

static bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

// a menu of five rows, 40 pixels apart from y 100
static Frame menu(int highlight, int64_t now)
{
    Frame f;
    f.open = f.stable = true;
    for (int i = 0; i < 5; ++i)
        f.rows.push_back(Row{100.0f, 100.0f + 40.0f * i, 300.0f, 140.0f + 40.0f * i});
    f.highlight = highlight;
    f.now = now;
    return f;
}

// steps every 16 ms until the driver presses something (a second at most); waited: how long that took
static std::vector<uint16_t> next(Driver &d, const Ps2HostPointer &p, Frame &f, int64_t *waited = nullptr)
{
    const int64_t from = f.now;
    std::vector<uint16_t> out;
    for (int i = 0; i < 64; ++i)
    {
        f.now += 16;
        out = d.step(p, f);
        if (!out.empty())
            break;
    }
    if (waited)
        *waited = f.now - from;
    return out;
}

static void at(Frame &f, int row)
{
    f.x = 200.0f;
    f.y = 120.0f + 40.0f * row;
}

int main()
{
    // the canvas
    float x = 0.0f, y = 0.0f;
    canvasPoint(0.5f, 0.0f, 1.0f, x, y);
    CHECK(near(x, 320.0f) && near(y, 16.0f));
    canvasPoint(1.0f, 1.0f, 1.0f, x, y);
    CHECK(near(x, 640.0f) && near(y, 464.0f));
    canvasPoint(0.125f, 0.5f, 0.75f, x, y); // 16:9: the 4:3 box from u 0.125 to 0.875
    CHECK(near(x, 0.0f) && near(y, 240.0f));
    canvasPoint(0.875f, 0.5f, 0.75f, x, y);
    CHECK(near(x, 640.0f));
    canvasPoint(0.5f, 0.5f, 0.0f, x, y); // no scale read yet: 4:3
    CHECK(near(x, 320.0f));

    // label rows: Continue and its details on one line, the lead
    {
        std::vector<Label> labels = {{"CONTINUE", 100, 220, 200, 20, 128},
                                     {"SCORPION 50%", 240, 330, 202, 15, 128},
                                     {"SINGLE PLAYER", 100, 260, 223, 20, 60},
                                     {"OPTIONS", 100, 200, 246, 20, 60}};
        const LabelRows r = labelRows(labels);
        CHECK(r.rows.size() == 3u);
        CHECK(r.lead == 0);
        CHECK(near(r.rows[0].right, 337.5f) && near(r.rows[0].left, 90.0f));
        CHECK(near(r.rows[0].bottom, r.rows[1].top) || r.rows[0].bottom <= r.rows[1].top + 0.5f);
        CHECK(hitRow(r.rows, 300.0f, 200.0f) == 0); // the details are part of Continue's row
        CHECK(hitRow(r.rows, 150.0f, 224.0f) == 1);
        CHECK(hitRow(r.rows, 500.0f, 224.0f) == -1);
        CHECK(hitRow(r.rows, 320.0f, 246.0f) == 2); // past the end of OPTIONS: as wide as the widest row
        CHECK(near(r.rows[0].bottom, 211.5f) && near(r.rows[1].top, 211.5f)); // half way between the rows
        CHECK(near(r.rows[0].top, 186.0f) && near(r.rows[2].bottom, 260.0f)); // 0.7 capitals at the ends
        // rows 28 px apart (the main menu): no gap between them
        std::vector<Label> spaced = {{"A", 90, 200, 194.3f, 20, 38}, {"B", 90, 200, 222.4f, 20, 38}};
        const LabelRows s2 = labelRows(spaced);
        CHECK(hitRow(s2.rows, 100.0f, 208.0f) == 0 && hitRow(s2.rows, 100.0f, 208.5f) == 1);
        labels[2].alpha = 128;
        CHECK(labelRows(labels).lead == -1); // two rows as opaque: no lead
    }

    // text lines: Load Game's rows (26 px apart), a dialog's two options
    {
        const std::vector<Row> rows = lineRows({165.0f, 191.0f, 217.0f}, 95.0f, 580.0f, 14.0f);
        CHECK(rows.size() == 3u && near(rows[0].top, 151.0f) && near(rows[0].bottom, 178.0f) &&
              near(rows[1].top, 178.0f) && near(rows[2].bottom, 231.0f));
        CHECK(hitRow(rows, 500.0f, 190.0f) == 1 && hitRow(rows, 600.0f, 190.0f) == -1);
        CHECK(lineRows({}, 0.0f, 1.0f, 1.0f).empty());
    }

    // the highlight by colour
    CHECK(oddColour({0x807F7F7Fu, 0x80505050u, 0x80505050u, 0x80505050u}) == 0); // the statue's slots
    CHECK(oddColour({0x807F7F7Fu, 0x80006464u, 0x807F7F7Fu, 0x807F7F7Fu}) == 1); // the pause menu
    CHECK(oddColour({0x807F7F7Fu, 0x807F7F7Fu, 0x80505050u, 0x80505050u}) == -1); // a change under way
    CHECK(oddColour({0x807F7F7Fu, 0x807F7F7Fu, 0x807F7F7Fu}) == -1);
    CHECK(oddColour({0x807F7F7Fu, 0x80006464u}) == 1 && oddColour({0x80505050u, 0x807F7F7Fu}) == 1);
    CHECK(oddColour({0x807F7F7Fu}) == -1 && oddColour({}) == -1);

    // stability
    {
        Stability s;
        const Frame f = menu(0, 0);
        CHECK(!s.step(f.rows) && !s.step(f.rows) && !s.step(f.rows) && s.step(f.rows));
        Frame g = f;
        g.rows[2].top += 5.0f;
        CHECK(!s.step(g.rows));
    }

    // hover: one step at a time towards the hovered row, waiting for the highlight
    {
        Driver d;
        Ps2HostPointer p;
        p.enabled = p.active = p.inside = true;
        Frame f = menu(0, 1000);
        at(f, 2);
        CHECK(d.step(p, f).empty()); // no event yet
        ++p.moveSeq;
        f.now = 1016;
        std::vector<uint16_t> out = d.step(p, f);
        CHECK(out.size() == 1u && out[0] == kDown);
        f.now = 1032;
        f.pulsesIdle = false;
        CHECK(d.step(p, f).empty()); // the press is under way
        f.pulsesIdle = true;
        f.now = 1048;
        CHECK(d.step(p, f).empty()); // the highlight has not moved yet
        f.highlight = 1;
        int64_t waited = 0;
        out = next(d, p, f, &waited);
        CHECK(out.size() == 1u && out[0] == kDown && waited >= kSettleMs); // after the menu's step settled
        f.highlight = 2;
        CHECK(next(d, p, f).empty() && d.target() == -1); // there: nothing more, no Cross for a hover
        // the keyboard moves the highlight; the pointer at rest does not pull it back
        f.highlight = 4;
        CHECK(next(d, p, f).empty());
        // a small move over the same row: no new target
        ++p.moveSeq;
        f.y += 3.0f;
        CHECK(next(d, p, f).empty());
    }

    // a click: move there, then Cross; upwards
    {
        Driver d;
        Ps2HostPointer p;
        p.enabled = p.active = p.inside = true;
        Frame f = menu(3, 2000);
        at(f, 1);
        d.step(p, f);
        ++p.clickSeq[0];
        f.now = 2016;
        std::vector<uint16_t> out = d.step(p, f);
        CHECK(out.size() == 1u && out[0] == kUp);
        f.highlight = 2;
        out = next(d, p, f);
        CHECK(out.size() == 1u && out[0] == kUp);
        f.highlight = 1;
        int64_t waited = 0;
        out = next(d, p, f, &waited);
        CHECK(out.size() == 1u && out[0] == kCross && waited >= kSettleMs); // Cross once the step is over
        // a click on the highlighted row: Cross at once
        ++p.clickSeq[0];
        f.now = 2064;
        out = d.step(p, f);
        CHECK(out.size() == 1u && out[0] == kCross);
        // on a settings page the click presses Right (the row's next value) instead
        f.press = kRight;
        ++p.clickSeq[0];
        f.now = 2072;
        out = d.step(p, f);
        CHECK(out.size() == 1u && out[0] == kRight);
        f.press = kCross;
        // a click off the rows: nothing; with a waiting box: Cross
        f.x = 600.0f;
        ++p.clickSeq[0];
        f.now = 2080;
        CHECK(d.step(p, f).empty());
        f.clickAnywhere = true;
        ++p.clickSeq[0];
        f.now = 2096;
        out = d.step(p, f);
        CHECK(out.size() == 1u && out[0] == kCross);
        // right click: Triangle; the wheel: Up and Down per notch
        ++p.clickSeq[1];
        p.wheel -= 2;
        f.now = 2112;
        out = d.step(p, f);
        CHECK(out.size() == 3u && out[0] == kTriangle && out[1] == kDown && out[2] == kDown);
    }

    // giving up: the keyboard pressed, the menu took no step, a greyed row skipped
    {
        Driver d;
        Ps2HostPointer p;
        p.enabled = p.active = p.inside = true;
        Frame f = menu(0, 3000);
        at(f, 3);
        d.step(p, f);
        ++p.moveSeq;
        f.now = 3016;
        CHECK(d.step(p, f).size() == 1u);
        f.lastInputMs = 3020;
        f.highlight = 1;
        f.now = 3032;
        CHECK(d.step(p, f).empty() && d.target() == -1);

        ++p.moveSeq;
        at(f, 4);
        f.now = 3048;
        CHECK(d.step(p, f).size() == 1u); // Down from 1
        int retries = 0;
        for (f.now = 3064; f.now < 3048 + (kRetries + 1) * kRetryMs + 64; f.now += 16)
        {
            const std::vector<uint16_t> again = d.step(p, f);
            retries += static_cast<int>(again.size());
            CHECK(again.empty() || again[0] == kDown); // the press made again while the menu takes no step
        }
        CHECK(retries == kRetries && d.target() == -1); // then given up

        // a dropped press made again, then the step taken
        ++p.moveSeq;
        at(f, 3);
        f.highlight = 1;
        f.now += 16;
        CHECK(d.step(p, f).size() == 1u);
        const int64_t sent = f.now;
        for (f.now += 16; f.now <= sent + kRetryMs; f.now += 16)
            CHECK(d.step(p, f).empty());
        f.now += 16;
        std::vector<uint16_t> again = d.step(p, f);
        CHECK(again.size() == 1u && again[0] == kDown);
        f.highlight = 2;
        again = next(d, p, f);
        CHECK(again.size() == 1u && again[0] == kDown && d.target() == 3);
        f.highlight = 3;
        CHECK(next(d, p, f).empty() && d.target() == -1);
        const int64_t later = f.now;

        ++p.moveSeq;
        at(f, 2);
        f.highlight = 0;
        f.now = later + 16;
        CHECK(d.step(p, f).size() == 1u); // Down from 0
        f.highlight = 3;                  // the cursor skipped row 2
        std::vector<uint16_t> back = next(d, p, f);
        CHECK(back.size() == 1u && back[0] == kUp); // turned back once
        f.highlight = 1;                            // and skipped it again
        CHECK(next(d, p, f).empty() && d.target() == -1);
    }

    // events while no menu was watched are dropped; outside the picture nothing; not while the rows move
    {
        Driver d;
        Ps2HostPointer p;
        p.enabled = p.active = p.inside = true;
        Frame f = menu(0, 5000);
        at(f, 2);
        d.step(p, f);
        ++p.clickSeq[0];
        ++p.moveSeq;
        f.now = 6000; // a second later
        CHECK(d.step(p, f).empty());
        p.inside = false;
        ++p.clickSeq[1];
        f.now = 6016;
        CHECK(d.step(p, f).empty());
        p.inside = true;
        f.stable = false;
        ++p.moveSeq;
        at(f, 3);
        f.now = 6032;
        CHECK(d.step(p, f).empty());
        f.open = false;
        ++p.clickSeq[0];
        f.now = 6048;
        CHECK(d.step(p, f).empty());
    }

    // side by side (the statue's Yes/No): the step is chosen by x, Left/Right; the wheel steps the same way
    {
        Driver d;
        Ps2HostPointer p;
        p.enabled = p.active = p.inside = true;
        Frame f;
        f.open = f.stable = true;
        f.across = true;
        f.prev = kLeft;
        f.next = kRight;
        f.rows = {Row{219.0f, 280.0f, 300.0f, 302.0f}, Row{348.0f, 280.0f, 420.0f, 302.0f}};
        f.highlight = 1;
        f.now = 1000;
        f.x = 380.0f;
        f.y = 290.0f;
        CHECK(d.step(p, f).empty());
        f.x = 240.0f;
        ++p.moveSeq;
        ++p.clickSeq[0];
        f.now += 16;
        auto out = d.step(p, f);
        CHECK(out.size() == 1 && out[0] == kLeft);
        f.highlight = 0;
        out = next(d, p, f);
        CHECK(out.size() == 1 && out[0] == kCross);
        ++p.wheel;
        f.now += 16;
        out = d.step(p, f);
        CHECK(out.size() == 1 && out[0] == kLeft);
        p.wheel -= 2;
        f.now += 16;
        out = d.step(p, f);
        CHECK(out.size() == 2 && out[0] == kRight && out[1] == kRight);
    }

    // tabs: no hover, no wheel, no right click, no accept; a click steps L1/R1 until the tab is the highlighted one
    {
        Driver d;
        Ps2HostPointer p;
        p.enabled = p.active = p.inside = true;
        Frame f;
        f.open = f.stable = true;
        f.across = true;
        f.prev = kL1;
        f.next = kR1;
        f.hover = f.wheel = f.back = f.accept = false;
        f.rows = {Row{70.0f, 36.0f, 230.0f, 70.0f}, Row{230.0f, 36.0f, 370.0f, 70.0f}};
        f.highlight = 0;
        f.now = 1000;
        f.x = 300.0f;
        f.y = 50.0f;
        CHECK(d.step(p, f).empty());
        ++p.moveSeq;
        f.now += 16;
        CHECK(d.step(p, f).empty());
        CHECK(next(d, p, f).empty()); // hovering the other tab switches nothing
        ++p.wheel;
        ++p.clickSeq[1];
        f.now += 16;
        CHECK(d.step(p, f).empty());
        ++p.clickSeq[0];
        f.now += 16;
        auto out = d.step(p, f);
        CHECK(out.size() == 1 && out[0] == kR1);
        f.highlight = 1;
        CHECK(next(d, p, f).empty()); // there: no Cross (Main's Cross toggles the map)
        CHECK(d.target() < 0);
    }

    // the options of a question: the line of two strings in two colours, under the title's lines; not a footer
    {
        std::vector<Text> t = {
            {216.0f, 165.0f, 0x807F7F7Fu}, {228.0f, 188.0f, 0x807F7F7Fu}, {234.0f, 211.0f, 0x807F7F7Fu},
            {358.0f, 282.0f, 0x80006464u}, {229.0f, 282.0f, 0x80808080u},
            {117.0f, 400.0f, 0x80606060u}, {273.0f, 400.0f, 0x80606060u}, {472.0f, 400.0f, 0x80606060u},
        };
        const auto pair = optionPair(t);
        CHECK(pair.first == 4 && pair.second == 3);
        const auto rows = optionRows(t[4], t[3]);
        CHECK(rows.size() == 2u && hitRow(rows, 250.0f, 290.0f) == 0 && hitRow(rows, 375.0f, 290.0f) == 1);
        CHECK(hitRow(rows, 250.0f, 211.0f) < 0 && hitRow(rows, 600.0f, 290.0f) < 0);
        t[3].colour = t[4].colour; // one colour: no highlight, not a question's line
        CHECK(optionPair(t).first < 0);
        CHECK(optionPair({{100.0f, 100.0f, 1u}, {120.0f, 100.0f, 2u}}).first < 0); // too close
        CHECK(optionPair({}).first < 0);
    }

    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
