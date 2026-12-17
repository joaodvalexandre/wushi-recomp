#pragma once

// The mouse in the game's menus (docs/research/2026-12-16-mouse-menus.md): hovering a row moves the menu's cursor to
// it, a left click on a row accepts it, a right click goes back, the wheel moves up and down. The cursor is never
// written: the mouse presses pad buttons for the game (PSPadBackend::pulse), one step at a time, and watches the
// highlight move, so each menu's own code does the move, with its sounds and animations. No dependencies: tested by
// tools/tests/menu_mouse_test.cpp (g++ -std=c++17 -I src -I ps2x-toolkit/ps2xRuntime/include ...).

#include "runtime/ps2_host_pointer.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace menu_mouse
{
    constexpr uint16_t kUp = 0x0010u;
    constexpr uint16_t kDown = 0x0040u;
    constexpr uint16_t kLeft = 0x0080u;
    constexpr uint16_t kRight = 0x0020u;
    constexpr uint16_t kL1 = 0x0400u;
    constexpr uint16_t kR1 = 0x0800u;
    constexpr uint16_t kCross = 0x4000u;
    constexpr uint16_t kTriangle = 0x1000u;

    // a row of a menu in the game's 2D canvas (640 wide, 4:3, before the wide 2D squeeze)
    struct Row
    {
        float left = 0.0f, top = 0.0f, right = 0.0f, bottom = 0.0f;
        bool contains(float x, float y) const { return x >= left && x < right && y >= top && y < bottom; }
    };

    // the pointer (0..1 over the picture) in the canvas: x through the inverse of the wide 2D squeeze
    // (x' = k x + 320 (1 - k), k = (4/3) / aspect, 1 at 4:3), y over the 448 lines shown of the 480-line canvas
    // (canvas line 16 is the picture's first)
    inline void canvasPoint(float u, float v, float k, float &x, float &y)
    {
        if (!(k > 0.0f))
            k = 1.0f;
        x = (640.0f * u - 320.0f * (1.0f - k)) / k;
        y = 16.0f + 448.0f * v;
    }

    inline int hitRow(const std::vector<Row> &rows, float x, float y)
    {
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].contains(x, y))
                return static_cast<int>(i);
        return -1;
    }

    // a label row of the front end: its capitals' left edge, right edge, centre line and height. Labels on one line
    // (Continue and its save details) are one row; a row reaches half way to the rows above and below it (the main
    // menu's are 1.4 capital heights apart), 0.7 capital heights at most; across, all the rows reach as far as the
    // widest one, half a capital height past its ends (a short word is pointed at past its end too).
    struct Label
    {
        std::string text;
        float left = 0.0f, right = 0.0f, centre = 0.0f, height = 0.0f;
        unsigned alpha = 0u;
    };

    struct LabelRows
    {
        std::vector<Row> rows;
        std::vector<unsigned> alpha;  // the most opaque label of each row
        std::vector<std::string> text; // its first label's text
        int lead = -1;                 // the one row more opaque than all the others (the highlighted one), else -1
    };

    inline LabelRows labelRows(const std::vector<Label> &labels)
    {
        LabelRows out;
        std::vector<float> centres, heights;
        for (const Label &l : labels)
        {
            if (l.height <= 0.0f)
                continue;
            size_t i = 0;
            for (; i < centres.size(); ++i)
                if (std::fabs(centres[i] - l.centre) < 0.3f * l.height)
                    break;
            const float reachX = 0.5f * l.height;
            if (i == centres.size())
            {
                centres.push_back(l.centre);
                heights.push_back(l.height);
                out.rows.push_back(Row{l.left - reachX, l.centre, l.right + reachX, l.centre});
                out.alpha.push_back(l.alpha);
                out.text.push_back(l.text);
                continue;
            }
            Row &r = out.rows[i];
            r.left = std::min(r.left, l.left - reachX);
            r.right = std::max(r.right, l.right + reachX);
            out.alpha[i] = std::max(out.alpha[i], l.alpha);
        }
        for (size_t i = 0; i < centres.size(); ++i)
        {
            float up = 0.7f * heights[i], down = up;
            for (size_t j = 0; j < centres.size(); ++j)
            {
                const float d = centres[j] - centres[i];
                if (j != i && d < 0.0f)
                    up = std::min(up, -d * 0.5f);
                else if (j != i && d > 0.0f)
                    down = std::min(down, d * 0.5f);
            }
            out.rows[i].top = centres[i] - up;
            out.rows[i].bottom = centres[i] + down;
        }
        float left = 0.0f, right = 0.0f;
        for (size_t i = 0; i < out.rows.size(); ++i)
        {
            left = i == 0 ? out.rows[i].left : std::min(left, out.rows[i].left);
            right = i == 0 ? out.rows[i].right : std::max(right, out.rows[i].right);
        }
        for (Row &r : out.rows)
            r.left = left, r.right = right;
        bool unique = false;
        for (size_t i = 0; i < out.alpha.size(); ++i)
            if (out.lead < 0 || out.alpha[i] > out.alpha[static_cast<size_t>(out.lead)])
                out.lead = static_cast<int>(i), unique = true;
            else if (out.alpha[i] == out.alpha[static_cast<size_t>(out.lead)])
                unique = false;
        if (!unique)
            out.lead = -1;
        return out;
    }

    // rows of text lines (a list drawn in the font, a dialog's options) from their centres, in order: each reaches half
    // way to its neighbours, maxReach at most, from left to right
    inline std::vector<Row> lineRows(const std::vector<float> &centres, float left, float right, float maxReach)
    {
        std::vector<Row> rows;
        for (size_t i = 0; i < centres.size(); ++i)
        {
            float up = maxReach, down = maxReach;
            for (size_t j = 0; j < centres.size(); ++j)
            {
                const float d = centres[j] - centres[i];
                if (j != i && d < 0.0f)
                    up = std::min(up, -d * 0.5f);
                else if (j != i && d > 0.0f)
                    down = std::min(down, d * 0.5f);
            }
            rows.push_back(Row{left, centres[i] - up, right, centres[i] + down});
        }
        return rows;
    }

    // the highlighted line of a list whose highlight is drawn in a colour of its own (the font's colour word 0xAABBGGRR):
    // the one line whose colour no other line has, the others sharing one; of two lines, the more saturated (the
    // pause menu's yellow against white), else the brighter (the statue's white against grey). -1 when none stands out.
    inline int oddColour(const std::vector<uint32_t> &colours)
    {
        const auto count = [&](uint32_t c) { return std::count(colours.begin(), colours.end(), c); };
        int odd = -1;
        for (size_t i = 0; i < colours.size(); ++i)
            if (count(colours[i]) == 1)
            {
                if (odd >= 0 && colours.size() > 2u)
                    return -1; // two lines stand out: a change under way
                if (odd < 0)
                    odd = static_cast<int>(i);
            }
        if (odd < 0 || colours.size() < 2u)
            return -1;
        if (colours.size() > 2u)
            return static_cast<size_t>(count(colours[odd == 0 ? 1 : 0])) == colours.size() - 1u ? odd : -1;
        const auto score = [](uint32_t c) {
            const int r = c & 0xFF, g = (c >> 8) & 0xFF, b = (c >> 16) & 0xFF;
            const int hi = std::max({r, g, b}), lo = std::min({r, g, b});
            return std::pair<int, int>{hi - lo, r + g + b};
        };
        return score(colours[0]) > score(colours[1]) ? 0 : score(colours[1]) > score(colours[0]) ? 1 : -1;
    }

    // rows are stable once they keep their places for kStableFrames frames (a screen change slides them)
    constexpr int kStableFrames = 3;

    struct Stability
    {
        std::vector<Row> last;
        int frames = 0;

        bool step(const std::vector<Row> &rows)
        {
            bool same = rows.size() == last.size();
            for (size_t i = 0; same && i < rows.size(); ++i)
                same = std::fabs(rows[i].top - last[i].top) < 1.0f && std::fabs(rows[i].left - last[i].left) < 1.0f;
            frames = same ? frames + 1 : 0;
            last = rows;
            return frames >= kStableFrames;
        }
    };

    // a string of the game's font as queued: its place (the top left corner) and its colour
    struct Text
    {
        float x = 0.0f, y = 0.0f;
        uint32_t colour = 0u;
    };

    // a question's two options side by side (Yes and No): the line holding exactly two strings, in two colours (the
    // highlighted one stands out), at least 40 pixels apart; the lowest such line. A title line holds one string, a
    // list row or a footer several in one colour. The two indices, the left one first, or -1, -1.
    inline std::pair<int, int> optionPair(const std::vector<Text> &texts)
    {
        std::pair<int, int> best{-1, -1};
        for (size_t i = 0; i < texts.size(); ++i)
        {
            int count = 0, other = -1;
            for (size_t j = 0; j < texts.size(); ++j)
                if (std::fabs(texts[j].y - texts[i].y) < 2.0f)
                {
                    ++count;
                    if (j != i)
                        other = static_cast<int>(j);
                }
            if (count != 2 || texts[static_cast<size_t>(other)].colour == texts[i].colour ||
                std::fabs(texts[static_cast<size_t>(other)].x - texts[i].x) < 40.0f)
                continue;
            const int a = texts[static_cast<size_t>(other)].x < texts[i].x ? other : static_cast<int>(i);
            const int b = a == other ? static_cast<int>(i) : other;
            if (best.first < 0 || texts[i].y > texts[static_cast<size_t>(best.first)].y)
                best = {a, b};
        }
        return best;
    }

    // the two options' rows: each reaches half way to the other (the strings start at x and run right, so the middle
    // is taken 15 pixels right of the halfway point), and as far out on its own side; a line 26 pixels high around it
    inline std::vector<Row> optionRows(const Text &left, const Text &right)
    {
        const float mid = (left.x + right.x) * 0.5f + 15.0f;
        const float out = std::max(40.0f, mid - left.x);
        return {Row{left.x - 40.0f, left.y - 4.0f, mid, left.y + 22.0f},
                Row{mid, right.y - 4.0f, right.x + out, right.y + 22.0f}};
    }

    // one frame of a menu, as the game's override sees it
    struct Frame
    {
        bool open = false;          // a menu that the mouse drives is on screen
        bool stable = false;        // its rows are in place
        std::vector<Row> rows;      // canvas pixels
        int highlight = -1;         // the row with the cursor, -1 unknown
        bool clickAnywhere = false; // a waiting message box: a click anywhere is Cross
        float x = 0.0f, y = 0.0f;   // the pointer in the canvas
        int64_t now = 0;            // PSPadBackend::clockMs()
        int64_t lastInputMs = 0;    // PSPadBackend::lastHostInputMs()
        bool pulsesIdle = true;     // PSPadBackend::pulsesIdle()
        bool across = false;        // the rows side by side (a Yes/No pair, tabs): the step's direction is chosen by x
        uint16_t prev = kUp;        // the step to the row above (left when across)
        uint16_t next = kDown;      // the step to the row below (right when across)
        bool hover = true;          // hovering a row moves the cursor to it (tabs: only a click switches)
        bool wheel = true;          // the wheel steps prev/next
        bool back = true;           // a right click is Triangle
        bool accept = true;         // a click on a row presses Cross once the cursor is on it (tabs: only switch)
        uint16_t press = kCross;    // the button that click presses (a settings page: Right, the row's next value)
    };

    // the pointer's events turned into pad presses. Each step returns the buttons to press, in order (each one a
    // pulse). Hover is edge-triggered (a move onto another row), so a pointer at rest never pulls the highlight back
    // after the keyboard moved it; a key or pad press after the mouse's last event wins.
    // a press the menu took no step for (busy with the last step's animation) is made again after kRetryMs, up to
    // kRetries times; one passing of the target (two steps taken for one press) is turned back once
    constexpr int64_t kGiveUpMs = 500;
    constexpr int64_t kRetryMs = 300;
    // the next press waits kSettleMs after the highlight moved: the highlight (the most opaque row) changes half way
    // through the menu's step, and the menu takes no press until the step is over
    constexpr int64_t kSettleMs = 150;
    constexpr int kRetries = 3;
    constexpr int64_t kResyncMs = 250;

    class Driver
    {
    public:
        std::vector<uint16_t> step(const Ps2HostPointer &p, const Frame &f)
        {
            std::vector<uint16_t> out;
            const bool live = p.enabled && p.active && f.open;
            const bool moved = p.moveSeq != m_moveSeq;
            const bool left = p.clickSeq[0] != m_click[0];
            const bool right = p.clickSeq[1] != m_click[1];
            const int wheel = p.wheel - m_wheel;
            m_moveSeq = p.moveSeq;
            m_click[0] = p.clickSeq[0];
            m_click[1] = p.clickSeq[1];
            m_wheel = p.wheel;
            const bool resumed = f.now - m_lastStepMs > kResyncMs; // events from while no menu was watched
            m_lastStepMs = f.now;
            if (!live || resumed)
            {
                m_target = -1;
                m_hovered = -1;
                return out;
            }
            if (!f.stable)
                m_hovered = -1; // new rows (another screen): the row under the pointer is new too
            const int hovered = p.inside && f.stable ? hitRow(f.rows, f.x, f.y) : -1;
            if (moved)
            {
                if (f.hover && hovered >= 0 && hovered != m_hovered)
                    aim(hovered, false, f);
                m_hovered = hovered;
            }
            if (left)
            {
                if (hovered >= 0)
                    aim(hovered, f.accept, f);
                else if (f.clickAnywhere && p.inside)
                    out.push_back(kCross);
            }
            if (f.back && right && p.inside)
            {
                m_target = -1;
                out.push_back(kTriangle);
            }
            for (int i = 0; f.wheel && i < std::abs(wheel) && i < 4; ++i)
            {
                m_target = -1;
                out.push_back(wheel > 0 ? f.prev : f.next);
            }
            if (!out.empty() || m_target < 0 || !f.pulsesIdle || !f.stable)
                return out;
            if (f.lastInputMs > m_eventMs || m_target >= static_cast<int>(f.rows.size()))
            {
                m_target = -1; // the keyboard or the pad pressed since: it wins
                return out;
            }
            if (f.highlight != m_seenHighlight)
            {
                m_seenHighlight = f.highlight;
                m_seenMs = f.now;
            }
            if (m_pulsed && f.highlight != m_pulseFrom && f.now - m_seenMs < kSettleMs)
                return out; // the menu's step is still under way
            if (f.highlight == m_target)
            {
                if (m_accept)
                    out.push_back(m_press);
                m_target = -1;
                return out;
            }
            if (f.highlight < 0 || f.highlight >= static_cast<int>(f.rows.size()))
            {
                if (f.now - m_pulseMs > kGiveUpMs)
                    m_target = -1;
                return out;
            }
            if (m_pulsed && f.highlight == m_pulseFrom)
            {
                if (f.now - m_pulseMs <= kRetryMs)
                    return out;
                if (++m_retries > kRetries)
                {
                    m_target = -1; // the menu takes no step: the row cannot have the cursor, or the menu is elsewhere
                    return out;
                }
                m_pulseMs = f.now;
                out.push_back(m_direction);
                return out;
            }
            m_retries = 0;
            const Row &to = f.rows[static_cast<size_t>(m_target)], &from = f.rows[static_cast<size_t>(f.highlight)];
            const uint16_t towards = (f.across ? to.left < from.left : to.top < from.top) ? f.prev : f.next;
            if (m_pulsed && towards != m_direction && ++m_reversals > 1)
            {
                m_target = -1; // passed it again: the cursor skips the row (greyed out)
                return out;
            }
            m_pulsed = true;
            m_direction = towards;
            m_pulseFrom = f.highlight;
            m_pulseMs = f.now;
            out.push_back(towards);
            return out;
        }

        int target() const { return m_target; }

    private:
        void aim(int row, bool accept, const Frame &f)
        {
            m_target = row;
            m_accept = accept;
            m_press = f.press;
            m_eventMs = f.now;
            m_pulsed = false;
            m_pulseMs = f.now;
            m_pulseFrom = -1;
            m_retries = 0;
            m_reversals = 0;
        }

        uint32_t m_moveSeq = 0, m_click[2] = {0u, 0u};
        int64_t m_lastStepMs = -1000000;
        int32_t m_wheel = 0;
        int m_hovered = -1;
        int m_target = -1;
        bool m_accept = false;
        uint16_t m_press = kCross;
        int64_t m_eventMs = 0;
        bool m_pulsed = false;
        uint16_t m_direction = 0;
        int m_pulseFrom = -1;
        int64_t m_pulseMs = 0;
        int m_retries = 0;
        int m_reversals = 0;
        int m_seenHighlight = -1;
        int64_t m_seenMs = 0;
    };
}
