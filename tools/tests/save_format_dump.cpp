// Prints the launcher's SaveFormat for the game (launcher/src/save_format.h, through the profile and saves.h) as JSON
// with the keys of config/save_format.json, for test_save_tool.py to compare with that file.
#include "saves.h"

#include <cstdio>

int main()
{
    const launcher::SaveFormat &f = saves::kFormat;
    std::printf("{\"file_size\": %u, \"crc_covers_from\": %u, \"slots_offset\": %u, \"slot_size\": %u, \"slot_count\": %u,\n",
                f.fileSize, f.crcCoversFrom, f.slotsOffset, f.slotSize, f.slotCount);
    std::printf(" \"slot\": {\"used\": %u, \"coop\": %u, \"map\": %u, \"player\": %u, \"empty_mark\": %u, \"progress\": %u, \"experience\": %u, \"time\": %u},\n",
                f.used, f.coop, f.map, f.player, f.emptyMark, f.progress, f.experience, f.time);
    std::printf(" \"slot_file_header\": %u,\n", f.slotFileHeader);
    std::printf(" \"sound\": {\"music\": %u, \"effects\": %u, \"speech\": %u, \"output\": %u},\n", f.music, f.effects, f.speech, f.output);
    std::printf(" \"parts\": [");
    for (uint32_t i = 0; i < f.partCount; ++i)
        std::printf("%s[\"%s\", %u, %u]", i ? ", " : "", f.parts[i].name, f.parts[i].offset, f.parts[i].size);
    std::printf("],\n \"room_table\": %u, \"room_name_offset\": %u,\n \"characters\": [", f.roomTable, f.roomNameOffset);
    for (uint32_t i = 0; i < f.characterCount; ++i)
        std::printf("%s\"%s\"", i ? ", " : "", f.characters[i]);
    std::printf("],\n \"unlocks\": {\"offset\": %u, \"groups\": [", f.unlocksOffset);
    for (uint32_t i = 0; i < f.unlockGroupCount; ++i)
    {
        std::printf("%s[\"%s\", [", i ? ", " : "", f.unlockGroups[i].name);
        for (uint32_t r = 0; r < f.unlockGroups[i].rangeCount; ++r)
            std::printf("%s[%u, %u]", r ? ", " : "", f.unlockGroups[i].ranges[r].first, f.unlockGroups[i].ranges[r].count);
        std::printf("]]");
    }
    std::printf("], \"flags\": [");
    for (uint32_t i = 0; i < f.unlockFlagCount; ++i)
        std::printf("%s[\"%s\", %u]", i ? ", " : "", f.unlockFlags[i].name, f.unlockFlags[i].offset);
    std::printf("]}}\n");
    return 0;
}
