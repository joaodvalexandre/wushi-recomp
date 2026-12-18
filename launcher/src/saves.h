// The saved games for the launcher's Saves page: the save file (the same layout as tools/save_tool.py and the game's
// own code, docs/MKSM.md), its backups, and the import from a PCSX2 memory card image (tools/mc_import.py).
// No Windows dependencies (tested by launcher/tests).
#pragma once

#include "game_profile.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace saves
{
    // The layout of the game's save file: the profile's SaveFormat (save_format.h; a game without one has no Saves page).
    inline constexpr const launcher::SaveFormat &kFormat = *launcher::kProfile.saveFormat;
    constexpr uint32_t kFileSize = kFormat.fileSize; // 0x308DC
    constexpr uint32_t kSlotsOffset = kFormat.slotsOffset;
    constexpr uint32_t kSlotSize = kFormat.slotSize;
    constexpr uint32_t kSlotCount = kFormat.slotCount;
    constexpr const char *kSaveName = launcher::kProfile.saveName; // the PAL game's save folder and file
    constexpr const char *kUsSaveName = launcher::kProfile.otherSaveName; // a US save, which the PAL game reads under its own name

    // The game's CRC (0x20CC20): reflected CRC-32, initial value 0, no final xor.
    uint32_t crc(const uint8_t *data, size_t size);

    struct Slot
    {
        bool used = false;
        bool coop = false;
        uint32_t map = 0;      // the room (the room table's number)
        uint32_t player = 0;   // the character
        uint32_t progress = 0; // percent, as Load Game shows it
        uint32_t experience = 0;
        uint32_t time = 0;     // play time in the game's frames (60 a second)
    };

    // a group of unlocks (Versus fighters, Concept art, ...): how many of its bits are set
    struct UnlockCount
    {
        const char *name = nullptr;
        uint32_t unlocked = 0;
        uint32_t total = 0;
    };

    struct UnlockFlag
    {
        const char *name = nullptr;
        bool on = false;
    };

    struct SaveFile
    {
        bool exists = false;
        bool sizeOk = false;
        bool crcOk = false;
        std::array<Slot, kSlotCount> slots{};
        std::vector<UnlockCount> unlocks; // the file's, shared by every saved game
        std::vector<UnlockFlag> flags;
        int usedCount() const;
    };

    // The save file inside the card folder (game\mc0): mc0\BESLES-53524\BESLES-53524.
    std::filesystem::path saveFilePath(const std::filesystem::path &mc0);
    SaveFile read(const std::filesystem::path &file);
    // The character's name ("Liu Kang", "Kung Lao"); empty when unknown.
    std::string characterName(uint32_t player);
    // A play time as the game's Load Game list shows it ("2h 5m") and in full ("2:05:09").
    std::string playTime(uint32_t frames);
    std::string playTimeFull(uint32_t frames);

    // Backups go to their own folder (saves\backups), never beside the save: the game takes any other file in the
    // save's folder for damaged save data. Returns the copy's path; empty with error set on failure.
    std::filesystem::path backup(const std::filesystem::path &file, const std::filesystem::path &backupFolder, std::string &error);
    struct BackupInfo
    {
        std::filesystem::path file;
        std::string name;
        uint64_t size = 0;
    };
    std::vector<BackupInfo> listBackups(const std::filesystem::path &backupFolder);
    // Puts a backup back (the current file is backed up first).
    bool restore(const std::filesystem::path &backupFile, const std::filesystem::path &file, const std::filesystem::path &backupFolder,
                 std::string &error);
    // Empties a saved game (1 to 9) and writes the CRC again, after a backup.
    bool deleteSlot(const std::filesystem::path &file, int slot, const std::filesystem::path &backupFolder, std::string &error);

    // Copies saved game `fromSlot` (1 to 9) of `from` over saved game `toSlot` of `to` (the same file or another save; a
    // saved game is self-contained, also a Ko-op one) and writes the CRC again, after a backup of `to`. The caller asks
    // before overwriting a used slot. Refuses an empty source or files of the wrong size.
    bool copySlot(const std::filesystem::path &from, int fromSlot, const std::filesystem::path &to, int toSlot,
                  const std::filesystem::path &backupFolder, std::string &error);

    // One saved game in a file of its own (.mksmslot), to keep it apart or give it to someone: "MKSMSLOT", a version
    // (1, little endian), the record's CRC-32 (crc() of the record), then the record (kSlotSize bytes).
    constexpr const char *kSlotFileExtension = launcher::kProfile.slotFileExtension;
    constexpr uint32_t kSlotFileHeader = kFormat.slotFileHeader;
    // Writes saved game `slot` (1 to 9) of `file` to `out`; refuses an empty one.
    bool exportSlot(const std::filesystem::path &file, int slot, const std::filesystem::path &out, std::string &error);
    // Reads a .mksmslot file's record (checked: header, size, CRC, used) and describes it.
    bool readSlotFile(const std::filesystem::path &in, Slot &slot, std::string &error);
    // Puts the saved game of a .mksmslot file into saved game `toSlot` of `file`, after a backup of it.
    bool importSlot(const std::filesystem::path &in, const std::filesystem::path &file, int toSlot,
                    const std::filesystem::path &backupFolder, std::string &error);

    // The parts of the save file (docs/research/2026-12-12-save-manager.md), for the page and bug reports: each part's
    // CRC-32 (crc()) and whether it is all zeros.
    struct Part
    {
        const char *name;
        uint32_t offset, size;
        uint32_t crc = 0;
        bool empty = true;
    };
    std::vector<Part> parts(const std::filesystem::path &file);

    // The game's sound settings, in its options block at the start of the save file (0x44 to 0x6A3, copied to and
    // from RAM 0x5C3F80; docs/research/2026-12-11-sound-options-and-language.md). The game applies them at boot.
    constexpr uint32_t kMusicOffset = kFormat.music;     // float, 0 to 1
    constexpr uint32_t kEffectsOffset = kFormat.effects; // float, 0 to 1
    constexpr uint32_t kSpeechOffset = kFormat.speech;   // float, 0 to 1
    constexpr uint32_t kOutputOffset = kFormat.output;   // byte: 0 Mono, 1 Stereo, 2 Surround, 3 Digital
    struct Sound
    {
        float music = 0.9f, effects = 0.9f, speech = 0.9f; // the game's defaults
        uint8_t output = 1;
        bool operator==(const Sound &other) const
        {
            return music == other.music && effects == other.effects && speech == other.speech && output == other.output;
        }
    };
    // false when the save file is missing or not of the right size (the game writes it on its first start)
    bool readSound(const std::filesystem::path &file, Sound &sound);
    // Writes them (volumes clamped to 0..1, the output to 0..3) and the CRC again; a backup first when backupFolder is
    // not empty.
    bool writeSound(const std::filesystem::path &file, const Sound &sound, const std::filesystem::path &backupFolder, std::string &error);

    // A PCSX2 memory card image (.ps2): its top-level folders and their files.
    struct CardFolder
    {
        std::string name;
        std::vector<std::pair<std::string, std::vector<uint8_t>>> files;
    };
    bool readCard(const std::filesystem::path &card, std::vector<CardFolder> &folders, std::string &error);
    // Copies a card folder into mc0, renamed to the PAL name (the folder and the file that bears its name), after a
    // backup of the save it replaces.
    bool importFolder(const CardFolder &folder, const std::filesystem::path &mc0, const std::filesystem::path &backupFolder,
                      std::string &error);

    // The rooms' names from the game's executable (the room table at 0x4E1260: a record pointer per map number, the
    // name's pointer at +0x1C), e.g. "Wu Shi - Map 06"; empty when the executable cannot be read.
    std::map<uint32_t, std::string> roomNames(const std::filesystem::path &elf);
}
