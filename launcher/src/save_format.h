// The layout of a game's save file, as the launcher's Saves and Sound pages need it. One description per game, in
// `GameProfile::saveFormat` (nullptr: the game has none, and the launcher shows neither page). The numbers of a game
// are also written in config/save_format.json, which tools/save_tool.py reads; a test compares the two
// (tools/tests/save_format_test.cpp, tools/tests/test_save_tool.py). No Windows dependencies.
#pragma once

#include <cstdint>

namespace launcher
{
    struct SaveFormat
    {
        // the file: its size, and a CRC-32 (reflected, initial value 0, no final xor) in its first word that covers
        // everything from crcCoversFrom to the end
        uint32_t fileSize;
        uint32_t crcCoversFrom;
        // the saved games: slotCount records of slotSize bytes from slotsOffset
        uint32_t slotsOffset;
        uint32_t slotSize;
        uint32_t slotCount;
        // inside a record (little-endian words): used is 1 when the record holds a saved game; an empty record is zeros
        // with 0xFFFFFFFF at emptyMark
        uint32_t used, coop, map, player, emptyMark, progress, experience;
        // a saved game in a file of its own: the header's size (magic, version, CRC of the record; see saves.h)
        uint32_t slotFileHeader;
        // the sound settings: three floats (0 to 1) and the output's byte (0 Mono, 1 Stereo, 2 Surround, 3 Digital);
        // all 0 for a game with none
        uint32_t music, effects, speech, output;
        // a record's play time: a word counting the game's frames (60 a second)
        uint32_t time;
        // the parts of the file shown on the Saves page (name, offset, size); at most 4
        struct Part
        {
            const char *name;
            uint32_t offset;
            uint32_t size;
        };
        Part parts[4];
        uint32_t partCount;
        // the names of the rooms in the game's executable: a table of pointers to records, the record's pointer to the
        // name at nameOffset; 0 when the game has no such table
        uint32_t roomTable;
        uint32_t roomNameOffset;
        // the characters a record's player number names
        const char *characters[8];
        uint32_t characterCount;
        // the unlocks: a bit table at unlocksOffset, its groups (ranges of bits, counted as unlocked out of all) and
        // words that are flags (not zero: on); none for a game without
        struct UnlockRange
        {
            uint32_t first;
            uint32_t count;
        };
        struct UnlockGroup
        {
            const char *name;
            UnlockRange ranges[2];
            uint32_t rangeCount;
        };
        struct UnlockFlag
        {
            const char *name;
            uint32_t offset; // in the file
        };
        uint32_t unlocksOffset;
        UnlockGroup unlockGroups[8];
        uint32_t unlockGroupCount;
        UnlockFlag unlockFlags[4];
        uint32_t unlockFlagCount;
    };

    // Wu Shi Recomp's game (the PAL release SLES-53524). The same numbers as config/save_format.json.
    inline constexpr SaveFormat kMksmSaveFormat = {
        198876u, 4u,
        0x1328u, 0x5430u, 9u,
        0x84u, 0x88u, 0xC8u, 0xCCu, 0xD8u, 0xDCu, 0x4BA0u + 4u,
        16u,
        0x48u, 0x4Cu, 0x50u, 0x54u,
        0x0u,
        {{"Unlocks", 0x4u, 0x40u}, {"Options", 0x44u, 0x660u}, {"Opened objects", 0x6A4u, 0xC84u}, {nullptr, 0u, 0u}},
        3u,
        0x004E1260u, 0x1Cu,
        {"Liu Kang", "Kung Lao", nullptr, nullptr, nullptr, nullptr, nullptr, nullptr},
        2u,
        // docs/research/2026-12-18-save-time-and-unlocks.md
        0x4u,
        {{"Versus fighters", {{82u, 3u}, {88u, 3u}}, 2u},
         {"Versus arenas", {{360u, 15u}, {0u, 0u}}, 1u},
         {"Movies", {{92u, 8u}, {0u, 0u}}, 1u},
         {"Arena art", {{101u, 64u}, {0u, 0u}}, 1u},
         {"Concept art", {{166u, 176u}, {0u, 0u}}, 1u},
         {"Photos", {{343u, 16u}, {0u, 0u}}, 1u},
         {"Survival Mode", {{383u, 1u}, {0u, 0u}}, 1u},
         {nullptr, {{0u, 0u}, {0u, 0u}}, 0u}},
        7u,
        {{"Klassic MK2", 52u}, {"Scorpion in the story", 56u}, {"Sub-Zero in the story", 60u}, {"Ko-op with the same fighter", 64u}},
        4u,
    };
}
