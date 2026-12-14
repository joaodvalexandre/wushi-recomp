#pragma once

// A short sequence of inputs entered in order (keys or gamepad buttons, mapped by the caller to the sequence's
// tokens), each within `window` seconds of the one before; a wrong input starts over (or starts the sequence again
// when it is its first token). No raylib dependency: tested by launcher/tests.

#include <cstddef>
#include <vector>

namespace code_entry
{
    struct Matcher
    {
        std::vector<int> sequence;
        double window = 2.0;
        size_t matched = 0;
        double lastAt = 0.0;

        // one input at time `now` (seconds); true when it completes the sequence (which then starts over)
        bool feed(int token, double now)
        {
            if (sequence.empty())
                return false;
            if (matched > 0 && now - lastAt > window)
                matched = 0;
            lastAt = now;
            if (token == sequence[matched])
            {
                if (++matched == sequence.size())
                {
                    matched = 0;
                    return true;
                }
                return false;
            }
            // a wrong input: start over, but keep the longest end of what was entered that is also the start of the
            // sequence (a sequence that begins with a copy of its own end, 1 2 1 3, entered as 1 2 1 2 1 3)
            size_t keep = 0;
            for (size_t length = matched; length >= 1u && keep == 0u; --length)
            {
                bool same = sequence[length - 1u] == token;
                for (size_t i = 0; same && i + 1u < length; ++i)
                    same = sequence[i] == sequence[matched - length + 1u + i];
                if (same)
                    keep = length;
            }
            matched = keep;
            if (matched == 0u && token == sequence[0])
                matched = 1u;
            return false;
        }
    };
}
