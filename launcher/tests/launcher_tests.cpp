// Tests of the launcher's model: the ISO 9660 reader and extraction (on a small image built here), SYSTEM.CNF's boot
// line, the settings file's text (src/settings_ini.h, shared with the game) and the game folder check.
#include "support_report.h"
#include "issue_post.h"
#include "hd_cache.h"
#include "iso9660.h"
#include "launcher_core.h"
#include "saves.h"
#include "steam_shortcuts.h"
#include "updates.h"
#include "settings_ini.h"

#include "bc7decomp.h"
#include "gs_texture_cache.h"
#include "cd_disc_map.h"
#include "control_actions.h"
#include "code_entry.h"
#include "game_profile.h"

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <compressapi.h>
#endif

namespace
{
    int g_failures = 0;
    int g_checks = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        ++g_checks;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++g_failures;                                                                                              \
            std::fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);                               \
        }                                                                                                              \
    } while (0)

    constexpr uint32_t kSector = 2048;

    void put32both(std::vector<uint8_t> &image, size_t at, uint32_t value)
    {
        for (int i = 0; i < 4; ++i)
        {
            image[at + i] = static_cast<uint8_t>(value >> (8 * i));
            image[at + 7 - i] = static_cast<uint8_t>(value >> (8 * i));
        }
    }

    // one directory record; returns its length
    size_t record(std::vector<uint8_t> &image, size_t at, uint32_t lba, uint32_t size, bool directory, const std::string &name)
    {
        const size_t length = (33 + name.size() + 1) & ~size_t(1);
        image[at] = static_cast<uint8_t>(length);
        put32both(image, at + 2, lba);
        put32both(image, at + 10, size);
        image[at + 25] = directory ? 2 : 0;
        image[at + 32] = static_cast<uint8_t>(name.size());
        std::memcpy(image.data() + at + 33, name.data(), name.size());
        return length;
    }

    // An image: SYSTEM.CNF, SLES_535.24 and IOP/A.IRX; sectors: 16 PVD, 17 terminator, 18 root, 19 IOP, 20 SYSTEM.CNF,
    // 21-22 the ELF (up to 4 KB), 23 A.IRX.
    std::vector<uint8_t> makeImage(const std::string &systemCnf, const std::string &elf, const std::string &irx)
    {
        std::vector<uint8_t> image(30 * kSector, 0);
        uint8_t *pvd = image.data() + 16 * kSector;
        pvd[0] = 1;
        std::memcpy(pvd + 1, "CD001", 5);
        pvd[6] = 1;
        pvd[128] = kSector & 0xFF;
        pvd[129] = kSector >> 8;
        record(image, 16 * kSector + 156, 18, kSector, true, std::string(1, '\0'));
        uint8_t *end = image.data() + 17 * kSector;
        end[0] = 255;
        std::memcpy(end + 1, "CD001", 5);

        size_t at = 18 * kSector;
        at += record(image, at, 18, kSector, true, std::string(1, '\0'));
        at += record(image, at, 18, kSector, true, std::string(1, '\1'));
        at += record(image, at, 19, kSector, true, "IOP");
        at += record(image, at, 21, static_cast<uint32_t>(elf.size()), false, "SLES_535.24;1");
        at += record(image, at, 20, static_cast<uint32_t>(systemCnf.size()), false, "SYSTEM.CNF;1");

        at = 19 * kSector;
        at += record(image, at, 19, kSector, true, std::string(1, '\0'));
        at += record(image, at, 18, kSector, true, std::string(1, '\1'));
        at += record(image, at, 23, static_cast<uint32_t>(irx.size()), false, "A.IRX;1");

        std::memcpy(image.data() + 20 * kSector, systemCnf.data(), systemCnf.size());
        std::memcpy(image.data() + 21 * kSector, elf.data(), elf.size());
        std::memcpy(image.data() + 23 * kSector, irx.data(), irx.size());
        return image;
    }

    std::string readAll(const std::filesystem::path &path)
    {
        std::ifstream file(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    }

    void testIso(const std::filesystem::path &scratch)
    {
        const std::string cnf = "BOOT2 = cdrom0:\\SLES_535.24;1\r\nVER = 1.00\r\nVMODE = PAL\r\n";
        const std::string elf(3000, 'E'); // crosses a sector
        const std::vector<uint8_t> bytes = makeImage(cnf, elf, "irx");
        const std::filesystem::path iso = scratch / "disc.iso";
        {
            std::ofstream file(iso, std::ios::binary);
            file.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        iso9660::Image image;
        CHECK(image.open(iso));
        CHECK(image.entries().size() == 4);
        CHECK(image.find("system.cnf") != nullptr);
        CHECK(image.find("IOP/A.IRX") != nullptr);
        CHECK(image.find("IOP") && image.find("IOP")->directory);
        std::string content;
        CHECK(image.read(*image.find("SYSTEM.CNF"), content) && content == cnf);
        CHECK(iso9660::bootExecutable(content) == "SLES_535.24");

        const std::filesystem::path game = scratch / "game";
        iso9660::Progress progress;
        std::string error;
        CHECK(iso9660::extractAll(image, game, progress, error));
        CHECK(readAll(game / "SLES_535.24") == elf);
        CHECK(readAll(game / "IOP" / "A.IRX") == "irx");
        CHECK(progress.done == progress.total && progress.total == cnf.size() + elf.size() + 3);
        CHECK(!std::filesystem::exists(game / "SLES_535.24.part"));
        CHECK(launcher::gameInstalled(game));

        // a cancelled copy leaves no partial file
        iso9660::Progress cancelled;
        cancelled.cancel = true;
        CHECK(!iso9660::extractAll(image, scratch / "game2", cancelled, error) && error == "cancelled");
        CHECK(!std::filesystem::exists(scratch / "game2" / "SLES_535.24.part"));

        // the installer refuses another disc
        const std::vector<uint8_t> other = makeImage("BOOT2 = cdrom0:\\SLUS_210.87;1\r\n", elf, "irx");
        const std::filesystem::path otherIso = scratch / "other.iso";
        {
            std::ofstream file(otherIso, std::ios::binary);
            file.write(reinterpret_cast<const char *>(other.data()), static_cast<std::streamsize>(other.size()));
        }
        launcher::Installer installer;
        CHECK(!installer.start(otherIso, scratch / "game3", error) && error.find("SLUS_210.87") != std::string::npos);
        CHECK(installer.start(iso, scratch / "game3", error));
        while (installer.state() == launcher::Installer::State::Running)
            ;
        CHECK(installer.state() == launcher::Installer::State::Done);
        CHECK(launcher::gameInstalled(scratch / "game3"));

        // the install writes the disc's map: the game reads the disc's own sectors without the image
        CHECK(image.sectors() == 30);
        std::string why;
        CHECK(launcher::discMapVerified(scratch / "game3", &why));
        {
            std::ifstream in(PS2DiscMap::Map::pathFor(scratch / "game3"));
            PS2DiscMap::Map map;
            CHECK(map.read(in) && map.totalSectors == 30);
            CHECK(map.find(21) && map.find(21)->path == "SLES_535.24" && map.find(23) && map.find(23)->path == "IOP/A.IRX");
            std::vector<uint8_t> sectors(8 * 2048);
            CHECK(map.readSectors(scratch / "game3", 16, 8, sectors.data()));
            CHECK(std::memcmp(sectors.data(), bytes.data() + 16 * 2048, sectors.size()) == 0); // descriptors, directories, files
        }
        CHECK(!launcher::discMapVerified(game, &why) && why.find("map") != std::string::npos); // extracted alone: no map
        CHECK(launcher::writeDiscMap(image, game, error) && launcher::discMapVerified(game));
        {
            std::ofstream shorter(game / "IOP" / "A.IRX", std::ios::binary | std::ios::trunc);
            shorter << "ir";
        }
        CHECK(!launcher::discMapVerified(game, &why) && why.find("A.IRX") != std::string::npos);

        // not an image
        const std::filesystem::path junk = scratch / "junk.iso";
        {
            std::ofstream file(junk, std::ios::binary);
            file << std::string(40000, 'x');
        }
        iso9660::Image bad;
        CHECK(!bad.open(junk));
        why.clear();
        CHECK(!launcher::gameInstalled(scratch / "nothing", &why) && !why.empty());
    }

    // the settings table's controls rows are the Controls page's actions, each the runtime's binding of its button
    // (the menu ones its menu binding), with the same defaults
    void testControls()
    {
        std::set<std::string> keys;
        for (const control_actions::Action &action : control_actions::kActions)
        {
            CHECK(keys.insert(action.key).second);
            const mksm_settings::Setting *setting = mksm_settings::findSetting(control_actions::settingKey(action));
            CHECK(setting && std::string(setting->environment) == control_actions::environment(action) &&
                  std::string(setting->defaultValue) == control_actions::defaults(action));
            CHECK(action.kind != control_actions::Menu || PS2PadBindings::menuButton(action.index));
            PS2PadBindings::Binding b;
            CHECK(PS2PadBindings::parse(control_actions::defaults(action), b) &&
                  PS2PadBindings::format(b) == control_actions::defaults(action));
        }
        // every controls row is an action, besides player2, the prompts, the input devices, the mouse and the mouse in menus
        for (const mksm_settings::Setting &setting : mksm_settings::kSettings)
        {
            const std::string key = setting.key;
            if (key.rfind("controls.", 0) == 0 && key != "controls.player2" && key != "controls.prompts" && key != "controls.input_devices" &&
                key.rfind("controls.mouse_", 0) != 0 && key != "controls.menu_mouse")
                CHECK(keys.count(key.substr(9)) == 1);
        }
        CHECK(control_actions::liveIn(control_actions::kActions[0], false) &&
              !control_actions::liveIn(control_actions::kActions[0], true)); // move forward: keys on the sticks work in play only
        CHECK(mksm_settings::findSetting("controls.player2") != nullptr);
    }

    // a code entered in order, each input within the window of the last; a wrong input starts over
    void testCodeEntry()
    {
        code_entry::Matcher m{{1, 2, 3, 3, 4}, 2.0};
        CHECK(!m.feed(1, 0.0) && !m.feed(2, 0.5) && !m.feed(3, 1.0) && !m.feed(3, 1.5) && m.feed(4, 2.0));
        CHECK(m.matched == 0); // starts over once entered
        // too slow between two inputs
        CHECK(!m.feed(1, 10.0) && !m.feed(2, 10.5) && !m.feed(3, 13.0) && !m.feed(3, 13.5) && !m.feed(4, 14.0));
        // a wrong input resets; the first token starts again
        CHECK(!m.feed(1, 20.0) && !m.feed(2, 20.1) && !m.feed(0, 20.2) && m.matched == 0);
        CHECK(!m.feed(1, 21.0) && !m.feed(2, 21.1) && !m.feed(1, 21.2) && m.matched == 1);
        CHECK(!m.feed(2, 21.3) && !m.feed(3, 21.4) && !m.feed(3, 21.5) && m.feed(4, 21.6));
        // the settings it unlocks
        CHECK(mksm_settings::findSetting("launcher.hook_unlocked") &&
              *mksm_settings::findSetting("launcher.hook_unlocked")->environment == 0);
        CHECK(mksm_settings::findSetting("mods.mksmhook") &&
              std::string(mksm_settings::findSetting("mods.mksmhook")->environment) == "MKSM_HOOK" &&
              std::string(mksm_settings::findSetting("mods.mksmhook")->defaultValue) == "0");
        code_entry::Matcher empty;
        CHECK(!empty.feed(1, 0.0));
        // exactly the window is in time, a hair over is not; the window runs from the last input, a wrong one too
        code_entry::Matcher edge{{1, 2}, 2.0};
        CHECK(!edge.feed(1, 0.0) && edge.feed(2, 2.0));
        CHECK(!edge.feed(1, 10.0) && !edge.feed(2, 12.001));
        // a code that begins with a copy of its own end keeps what still counts after a wrong input
        code_entry::Matcher overlap{{1, 2, 1, 3}, 2.0};
        bool found = false;
        double at = 30.0;
        for (int token : {1, 2, 1, 2, 1, 3})
            found = overlap.feed(token, at += 0.1) || found;
        CHECK(found);
        code_entry::Matcher twice{{1, 1, 2}, 2.0};
        found = false;
        for (int token : {1, 1, 1, 2})
            found = twice.feed(token, at += 0.1) || found;
        CHECK(found);
    }

    // the game's names in one place (src/game_profile.h): the constants the launcher uses come from it, and a profile
    // for another game must keep the same shape
    void testGameProfile()
    {
        const launcher::GameProfile &p = launcher::kProfile;
        CHECK(std::string(launcher::kGameElf) == p.gameElf && std::string(saves::kSaveName) == p.saveName &&
              std::string(saves::kUsSaveName) == p.otherSaveName &&
              std::string(saves::kSlotFileExtension) == p.slotFileExtension &&
              std::string(updates::kRepository) == p.repository && std::string(updates::kPackageName) == p.packageName &&
              std::string(updates::kHdPackRepository) == p.hdPackRepository &&
              std::string(support::kIssueUrl) == p.issueUrl);
        // the shapes the code relies on
        CHECK(std::strlen(p.slotFileMagic) == 8);                 // written and compared as 8 bytes
        CHECK(p.slotFileExtension[0] == '.' && std::strlen(p.slotFileExtension) > 1);
        CHECK(std::string(p.repository).find('/') != std::string::npos);
        CHECK(std::string(p.hdPackRepository).empty() || std::string(p.hdPackRepository).find('/') != std::string::npos);
        CHECK(std::string(p.launcherExe).size() > 4 && std::string(p.launcherExe).rfind(".exe") == std::string(p.launcherExe).size() - 4);
        CHECK(std::string(p.gameElf).find(';') == std::string::npos && std::string(p.gameElf).find('\\') == std::string::npos);
        CHECK(std::string(p.discDescription).size() > 0 && std::string(p.displayName).size() > 0);
        CHECK(std::string(p.rootEnvironment) != p.settingsEnvironment);
        // the slot file's magic really is the profile's
        std::string magic(p.slotFileMagic);
        CHECK(magic == "MKSMSLOT");
        // the boot line check uses the profile's executable
        CHECK(iso9660::bootExecutable(std::string("BOOT2 = cdrom0:\\") + p.gameElf + ";1") == p.gameElf);
    }

    // The save format the profile points at (save_format.h): the offsets the Saves and Sound pages use fit the file and
    // the record, and the parts do not overlap the saved games.
    void testSaveFormat()
    {
        const launcher::SaveFormat *format = launcher::kProfile.saveFormat;
        CHECK(format != nullptr);
        if (!format)
            return;
        CHECK(&saves::kFormat == format);
        CHECK(format->slotsOffset + format->slotCount * format->slotSize <= format->fileSize);
        CHECK(format->crcCoversFrom >= 4u && format->crcCoversFrom < format->fileSize);
        for (const uint32_t offset : {format->used, format->coop, format->map, format->player, format->emptyMark, format->progress,
                                      format->experience})
            CHECK(offset + 4u <= format->slotSize);
        CHECK(format->partCount > 0u && format->partCount <= 4u);
        uint32_t end = format->crcCoversFrom;
        for (uint32_t i = 0; i < format->partCount; ++i)
        {
            CHECK(format->parts[i].name != nullptr && format->parts[i].offset >= end);
            end = format->parts[i].offset + format->parts[i].size;
        }
        CHECK(end <= format->slotsOffset);
        CHECK(format->output < format->fileSize && format->speech + 4u <= format->output + 4u);
        CHECK(format->characterCount <= 8u && format->slotFileHeader == 16u);
        CHECK(saves::characterName(0) == format->characters[0] && saves::characterName(format->characterCount).empty());
    }

    void testBootLine()
    {
        CHECK(iso9660::bootExecutable("BOOT2 = cdrom0:\\SLES_535.24;1") == "SLES_535.24");
        CHECK(iso9660::bootExecutable("BOOT2=cdrom0:\\SLUS_210.87;1\n") == "SLUS_210.87");
        CHECK(iso9660::bootExecutable("VER = 1.00") == "");
    }

    void testSettingsText(const std::filesystem::path &scratch)
    {
        const mksm_settings::Parsed parsed =
            mksm_settings::parseText("\xEF\xBB\xBF# comment\n[display]\naspect = 16:9\r\nbogus = 1\n[game]\nclassic=1\n");
        CHECK(parsed.values.at("display.aspect") == "16:9");
        CHECK(parsed.values.at("game.classic") == "1");
        CHECK(parsed.unknown.size() == 1 && parsed.unknown[0] == "display.bogus");

        // the rendered text reads back to the same values, defaults filled in
        const std::string text = mksm_settings::renderText(parsed.values);
        const mksm_settings::Parsed again = mksm_settings::parseText(text);
        CHECK(again.unknown.empty());
        CHECK(again.values.at("display.aspect") == "16:9");
        CHECK(again.values.at("display.supersampling") == "1");
        CHECK(again.values.at("launcher.close_on_play") == "1");
        CHECK(text.find("(MKSM_ASPECT)") != std::string::npos);
        CHECK(text.find("close_on_play = 1") != std::string::npos);
        // the hook menu is a secret: neither its switch nor the unlock is in the file until the launcher unlocks it
        CHECK(text.find("mksmhook") == std::string::npos && text.find("hook_unlocked") == std::string::npos);
        const std::string unlocked = mksm_settings::renderText({{"launcher.hook_unlocked", "1"}});
        CHECK(unlocked.find("hook_unlocked = 1") != std::string::npos && unlocked.find("mksmhook") == std::string::npos);

        launcher::Settings settings;
        settings.load(scratch / "settings.ini"); // no file: defaults
        CHECK(settings.get("display.aspect") == "4:3");
        settings.set("display.aspect", "21:9");
        settings.set("not.a.setting", "x");
        CHECK(settings.save());
        launcher::Settings reread;
        reread.load(scratch / "settings.ini");
        CHECK(reread.get("display.aspect") == "21:9");
        CHECK(reread.get("not.a.setting").empty());
        CHECK(!std::filesystem::exists(scratch / "settings.ini.tmp"));
    }

    void testPaths(const std::filesystem::path &scratch)
    {
        // a repository: the launcher under ps2x-toolkit\out\build-launcher, the root up the tree
        const std::filesystem::path root = scratch / "repo";
        std::filesystem::create_directories(root / "scripts");
        std::filesystem::create_directories(root / "ps2x-toolkit" / "out" / "build-launcher");
        std::ofstream(root / "scripts" / "build.cmd") << "rem";
        const launcher::Paths paths = launcher::findPaths(root / "ps2x-toolkit" / "out" / "build-launcher");
        CHECK(paths.root == root);
        CHECK(paths.game == root / "game");
        CHECK(paths.settings == root / "settings.ini");
        CHECK(paths.runner.empty());
        // a release: the runner beside the launcher
        const std::filesystem::path release = scratch / "release";
        std::filesystem::create_directories(release);
        std::ofstream(release / "ps2EntryRunner.exe") << "MZ";
        const launcher::Paths shipped = launcher::findPaths(release);
        CHECK(shipped.root == release);
        CHECK(shipped.runner == release / "ps2EntryRunner.exe");
        // since v0.1.1 in bin\, which comes first
        std::filesystem::create_directories(release / "bin");
        std::ofstream(release / "bin" / "ps2EntryRunner.exe") << "MZ";
        CHECK(launcher::findPaths(release).runner == release / "bin" / "ps2EntryRunner.exe");
    }

    void put32(std::vector<uint8_t> &data, size_t at, uint32_t value)
    {
        for (int i = 0; i < 4; ++i)
            data[at + i] = static_cast<uint8_t>(value >> (8 * i));
    }

    void writeAll(const std::filesystem::path &path, const std::vector<uint8_t> &data)
    {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
    }

    // a save file with saved game 2 used (Kung Lao, map 0x65, 7 %, Ko-op) and the others empty, CRC set
    std::vector<uint8_t> makeSave()
    {
        std::vector<uint8_t> data(saves::kFileSize, 0);
        for (uint32_t i = 0; i < saves::kSlotCount; ++i)
            put32(data, saves::kSlotsOffset + i * saves::kSlotSize + 0xD8, 0xFFFFFFFFu);
        const size_t slot = saves::kSlotsOffset + saves::kSlotSize;
        put32(data, slot + 0xD8, 0);
        put32(data, slot + 0x84, 1);
        put32(data, slot + 0x88, 1);
        put32(data, slot + 0xC8, 0x65);
        put32(data, slot + 0xCC, 1);
        put32(data, slot + 0xDC, 7);
        put32(data, slot + 0x4BA4, 1234);
        put32(data, slot + 0x0, 2u * 216000u + 5u * 3600u + 9u * 60u); // 2h 5m 9s of frames
        data[4 + 82 / 8] |= uint8_t(1u << (82 % 8));   // a Versus fighter
        data[4 + 383 / 8] |= uint8_t(1u << (383 % 8)); // Survival Mode
        put32(data, 52, 1);                             // the first flag
        put32(data, 0, saves::crc(data.data() + 4, data.size() - 4));
        return data;
    }

    void testSaves(const std::filesystem::path &scratch)
    {
        CHECK(saves::crc(reinterpret_cast<const uint8_t *>("123456789"), 9) == 0x2DFD2D88u); // ~crc32(init ~0), as save_tool.py

        const std::filesystem::path mc0 = scratch / "mc0";
        const std::filesystem::path file = saves::saveFilePath(mc0);
        const std::filesystem::path backups = scratch / "backups";
        writeAll(file, makeSave());
        saves::SaveFile save = saves::read(file);
        CHECK(save.exists && save.sizeOk && save.crcOk);
        CHECK(save.usedCount() == 1);
        CHECK(save.slots[1].used && save.slots[1].coop && save.slots[1].map == 0x65 && save.slots[1].progress == 7);
        CHECK(save.slots[1].experience == 1234);
        CHECK(saves::characterName(save.slots[1].player) == "Kung Lao");
        CHECK(saves::playTime(save.slots[1].time) == "2h 5m" && saves::playTimeFull(save.slots[1].time) == "2:05:09");
        CHECK(save.unlocks.size() == 7 && save.unlocks[0].unlocked == 1 && save.unlocks[0].total == 6);
        CHECK(save.unlocks[6].unlocked == 1 && save.unlocks[6].total == 1 && save.unlocks[4].total == 176);
        CHECK(save.flags.size() == 4 && save.flags[0].on && !save.flags[1].on);

        std::string error;
        // copy a saved game: within the save, and into another save (which keeps everything else of its own)
        {
            const std::filesystem::path other = scratch / "other-save";
            std::vector<uint8_t> blank = makeSave();
            const size_t two = saves::kSlotsOffset + saves::kSlotSize;
            std::memset(blank.data() + two, 0, saves::kSlotSize);
            put32(blank, two + 0xD8, 0xFFFFFFFFu);
            put32(blank, 0x48, 0x3F000000u); // a setting of its own
            put32(blank, 0, saves::crc(blank.data() + 4, blank.size() - 4));
            writeAll(other, blank);
            const size_t backupsBefore = saves::listBackups(backups).size();
            CHECK(saves::copySlot(file, 2, other, 7, backups, error));
            const std::string copied = readAll(other);
            const size_t seven = saves::kSlotsOffset + 6 * saves::kSlotSize;
            CHECK(copied.compare(seven, saves::kSlotSize, readAll(file), two, saves::kSlotSize) == 0);
            CHECK(saves::read(other).crcOk && saves::read(other).slots[6].used && saves::read(other).usedCount() == 1);
            CHECK(copied.compare(0x44, seven - 0x44, std::string(reinterpret_cast<const char *>(blank.data()), blank.size()), 0x44,
                                 seven - 0x44) == 0); // the part before the slot is as it was
            CHECK(saves::listBackups(backups).size() == backupsBefore + 1);
            CHECK(!saves::copySlot(file, 1, other, 3, backups, error) && error == "that saved game is empty");
            CHECK(!saves::copySlot(file, 2, other, 10, backups, error) && !saves::copySlot(file, 0, other, 1, backups, error));
            CHECK(!saves::copySlot(file, 2, scratch / "missing", 1, backups, error));
            CHECK(saves::listBackups(backups).size() == backupsBefore + 1); // refusals made no backup
            CHECK(saves::copySlot(file, 2, file, 5, backups, error) && saves::read(file).slots[4].used);
            std::filesystem::remove(other);
            std::filesystem::remove_all(backups);
            writeAll(file, makeSave());
        }
        // one saved game in a file of its own, and back into another slot
        {
            const std::filesystem::path slotFile = scratch / "kung-lao.mksmslot";
            CHECK(!saves::exportSlot(file, 1, slotFile, error) && error == "that saved game is empty");
            CHECK(saves::exportSlot(file, 2, slotFile, error));
            CHECK(std::filesystem::file_size(slotFile) == saves::kSlotFileHeader + saves::kSlotSize);
            saves::Slot described;
            CHECK(saves::readSlotFile(slotFile, described, error) && described.used && described.coop && described.map == 0x65 &&
                  described.experience == 1234);
            CHECK(saves::importSlot(slotFile, file, 9, backups, error));
            const saves::SaveFile after = saves::read(file);
            CHECK(after.crcOk && after.usedCount() == 2 && after.slots[8].experience == 1234);
            CHECK(readAll(file).compare(saves::kSlotsOffset + 8 * saves::kSlotSize, saves::kSlotSize, readAll(file),
                                        saves::kSlotsOffset + saves::kSlotSize, saves::kSlotSize) == 0);
            std::string damaged = readAll(slotFile);
            damaged[saves::kSlotFileHeader + 0x100] ^= 0x55;
            writeAll(scratch / "damaged.mksmslot", std::vector<uint8_t>(damaged.begin(), damaged.end()));
            CHECK(!saves::importSlot(scratch / "damaged.mksmslot", file, 3, backups, error) && error == "the saved game file is damaged");
            CHECK(!saves::readSlotFile(file, described, error)); // a whole save is not a saved game file
            CHECK(!saves::importSlot(slotFile, file, 10, backups, error));
            // the parts
            const std::vector<saves::Part> partList = saves::parts(file);
            CHECK(partList.size() == 3 && partList[0].offset == 4 && partList[2].offset + partList[2].size == saves::kSlotsOffset);
            CHECK(saves::parts(scratch / "missing").empty());
            std::filesystem::remove(slotFile);
            std::filesystem::remove(scratch / "damaged.mksmslot");
            std::filesystem::remove_all(backups);
            writeAll(file, makeSave());
        }
        CHECK(!saves::deleteSlot(file, 1, backups, error)); // empty
        CHECK(saves::listBackups(backups).empty());
        CHECK(saves::deleteSlot(file, 2, backups, error));
        save = saves::read(file);
        CHECK(save.crcOk && save.usedCount() == 0);
        CHECK(readAll(file) != std::string(reinterpret_cast<const char *>(makeSave().data()), saves::kFileSize));
        const std::vector<saves::BackupInfo> list = saves::listBackups(backups);
        CHECK(list.size() == 1 && list[0].size == saves::kFileSize);
        // the deleted saved game is the game's empty pattern: zeros and -1 at +0xD8
        const std::string after = readAll(file);
        const size_t slot = saves::kSlotsOffset + saves::kSlotSize;
        CHECK(static_cast<uint8_t>(after[slot + 0xD8]) == 0xFF && after[slot + 0x84] == 0);
        CHECK(!std::filesystem::exists(mc0 / saves::kSaveName / "BESLES-53524.tmp"));

        // the sound settings: read, written with the CRC, clamped; a backup only when a folder is given
        saves::Sound sound;
        CHECK(saves::readSound(file, sound));
        sound.music = 0.25f;
        sound.effects = 1.5f; // clamped to 1
        sound.speech = 0.0f;
        sound.output = 9;     // clamped to 3
        const size_t backupsBefore = saves::listBackups(backups).size();
        CHECK(saves::writeSound(file, sound, {}, error));
        CHECK(saves::listBackups(backups).size() == backupsBefore);
        saves::Sound back;
        CHECK(saves::readSound(file, back) && saves::read(file).crcOk);
        CHECK(back.music == 0.25f && back.effects == 1.0f && back.speech == 0.0f && back.output == 3);
        const std::string written = readAll(file);
        CHECK(static_cast<uint8_t>(written[0x4B]) == 0x3E && static_cast<uint8_t>(written[0x54]) == 3); // 0.25f = 0x3E800000
        CHECK(saves::writeSound(file, saves::Sound{}, backups, error));
        CHECK(saves::listBackups(backups).size() == backupsBefore + 1);
        CHECK(!saves::readSound(scratch / "no-save", back));

        CHECK(saves::restore(list[0].file, file, backups, error));
        save = saves::read(file);
        CHECK(save.usedCount() == 1 && save.crcOk);
        CHECK(saves::listBackups(backups).size() == 3); // the sound backup, and the restored-over file kept too

        writeAll(scratch / "short", std::vector<uint8_t>(100, 0));
        CHECK(!saves::restore(scratch / "short", file, backups, error));
        CHECK(!saves::read(scratch / "short").sizeOk);
    }

    // A memory card in PCSX2's format without ECC: pages of 512, clusters of 2 pages; card cluster 0 the superblock,
    // 1 the indirect cluster, 2 the FAT, 3.. the allocatable clusters (alloc 0-1 root, 2-3 the save folder, 4.. its
    // file). With ECC (528-byte pages) when ecc is set.
    std::vector<uint8_t> makeCard(const std::string &folderName, const std::vector<uint8_t> &content, bool ecc)
    {
        constexpr uint32_t kCluster = 1024;
        const uint32_t fileClusters = static_cast<uint32_t>((content.size() + kCluster - 1) / kCluster);
        const uint32_t total = 3 + 4 + fileClusters;
        std::vector<uint8_t> flat(static_cast<size_t>(total) * kCluster, 0);
        std::memcpy(flat.data(), "Sony PS2 Memory Card Format 1.2.0.0", 36);
        flat[0x28] = 0x00, flat[0x29] = 0x02; // page 512
        flat[0x2A] = 2;                      // pages per cluster
        put32(flat, 0x30, total);
        put32(flat, 0x34, 3); // alloc offset
        put32(flat, 0x38, total);
        put32(flat, 0x3C, 0); // root cluster
        put32(flat, 0x50, 1); // the indirect cluster
        for (int i = 1; i < 32; ++i)
            put32(flat, 0x50 + 4 * i, 0);
        put32(flat, 1 * kCluster, 2);
        put32(flat, 1 * kCluster + 4, 0xFFFFFFFFu);
        std::vector<uint32_t> fat = {0x80000001u, 0xFFFFFFFFu, 0x80000003u, 0xFFFFFFFFu};
        for (uint32_t i = 0; i < fileClusters; ++i)
            fat.push_back(i + 1 < fileClusters ? 0x80000000u | (5 + i) : 0xFFFFFFFFu);
        for (size_t i = 0; i < fat.size(); ++i)
            put32(flat, 2 * kCluster + 4 * i, fat[i]);
        auto entry = [&](uint32_t alloc, int index, uint16_t mode, uint32_t length, uint32_t cluster, const std::string &name) {
            const size_t at = static_cast<size_t>(3 + alloc) * kCluster + static_cast<size_t>(index) * 512;
            flat[at] = static_cast<uint8_t>(mode), flat[at + 1] = static_cast<uint8_t>(mode >> 8);
            put32(flat, at + 4, length);
            put32(flat, at + 0x10, cluster);
            std::memcpy(flat.data() + at + 0x40, name.data(), name.size());
        };
        // entries are 512 bytes: two per cluster, so a three-entry folder spans two clusters
        entry(0, 0, 0x8427, 3, 0, ".");
        entry(0, 1, 0x8427, 0, 0, "..");
        entry(1, 0, 0x8427, 3, 2, folderName);
        entry(2, 0, 0x8427, 3, 2, ".");
        entry(2, 1, 0x8427, 0, 0, "..");
        entry(3, 0, 0x8497, static_cast<uint32_t>(content.size()), 4, folderName);
        std::memcpy(flat.data() + 7 * kCluster, content.data(), content.size());
        if (!ecc)
            return flat;
        std::vector<uint8_t> withEcc;
        for (size_t page = 0; page < flat.size() / 512; ++page)
        {
            withEcc.insert(withEcc.end(), flat.begin() + page * 512, flat.begin() + (page + 1) * 512);
            withEcc.insert(withEcc.end(), 16, 0xEE);
        }
        return withEcc;
    }

    void testCard(const std::filesystem::path &scratch)
    {
        std::vector<uint8_t> content(1500);
        for (size_t i = 0; i < content.size(); ++i)
            content[i] = static_cast<uint8_t>(i * 7);
        for (bool ecc : {false, true})
        {
            const std::filesystem::path card = scratch / (ecc ? "ecc.ps2" : "plain.ps2");
            writeAll(card, makeCard(saves::kUsSaveName, content, ecc));
            std::vector<saves::CardFolder> folders;
            std::string error;
            CHECK(saves::readCard(card, folders, error));
            CHECK(folders.size() == 1 && folders[0].name == saves::kUsSaveName);
            CHECK(folders.size() == 1 && folders[0].files.size() == 1 && folders[0].files[0].second == content);
            if (folders.size() != 1)
                continue;
            const std::filesystem::path mc0 = scratch / (ecc ? "mc0-ecc" : "mc0-plain");
            CHECK(saves::importFolder(folders[0], mc0, scratch / "card-backups", error));
            CHECK(readAll(saves::saveFilePath(mc0)) == std::string(content.begin(), content.end())); // renamed to the PAL name
        }
        std::vector<saves::CardFolder> folders;
        std::string error;
        writeAll(scratch / "junk.ps2", std::vector<uint8_t>(4096, 1));
        CHECK(!saves::readCard(scratch / "junk.ps2", folders, error));
    }

    // a tiny ELF with one segment at 0x4DC000 holding the room table's entry for map 0x65 and its record
    void testRoomNames(const std::filesystem::path &scratch)
    {
        const uint32_t base = 0x004DC000u, size = 0x6000u;
        std::vector<uint8_t> elf(0x100 + size, 0);
        std::memcpy(elf.data(), "\x7F" "ELF", 4);
        put32(elf, 0x1C, 0x34);
        elf[0x2A] = 32, elf[0x2C] = 1;
        put32(elf, 0x34, 1);          // PT_LOAD
        put32(elf, 0x34 + 4, 0x100);  // offset
        put32(elf, 0x34 + 8, base);   // address
        put32(elf, 0x34 + 16, size);  // file size
        const uint32_t record = 0x004DD000u, name = 0x004DD100u;
        put32(elf, 0x100 + (0x004E1260u + 4 * 0x65 - base), record);
        put32(elf, 0x100 + (record + 0x1C - base), name);
        std::memcpy(elf.data() + 0x100 + (name - base), "Wu Shi - Map 06", 15);
        writeAll(scratch / "SLES_535.24", elf);
        const std::map<uint32_t, std::string> rooms = saves::roomNames(scratch / "SLES_535.24");
        CHECK(rooms.size() == 1 && rooms.count(0x65) && rooms.at(0x65) == "Wu Shi - Map 06");
        CHECK(saves::roomNames(scratch / "nothing").empty());
    }

    void testSteam(const std::filesystem::path &scratch)
    {
        CHECK(steam::shortcutId("\"C:\\Games\\WuShiLauncher.exe\"", "WuShi Recomp") == 0xA565382Bu); // zlib.crc32 | 1 << 31

        // a file as Steam writes it, with another game's shortcut (a string, numbers, an empty tags map)
        std::string vdf;
        vdf += std::string("\x00shortcuts\x00", 11);
        vdf += std::string("\x00" "0\x00", 3);
        vdf += std::string("\x02" "appid\x00", 7) + std::string("\x01\x02\x03\x84", 4);
        vdf += std::string("\x01" "AppName\x00" "Other Game\x00", 20);
        vdf += std::string("\x01" "Exe\x00" "\"C:\\o.exe\"\x00", 16);
        vdf += std::string("\x07" "LastPlay\x00", 10) + std::string("\x01\x02\x03\x04\x05\x06\x07\x08", 8);
        vdf += std::string("\x00" "tags\x00", 6) + std::string("\x01" "0\x00" "fav\x00", 7) + "\x08";
        vdf += "\x08";       // the shortcut's end
        vdf += "\x08\x08";   // the shortcuts map's end, the file's end
        steam::Node root;
        CHECK(steam::parse(vdf, root));
        CHECK(steam::write(root) == vdf); // unchanged on a round trip
        CHECK(steam::has(root, "Other Game") && !steam::has(root, "WuShi Recomp"));

        steam::Shortcut shortcut{"WuShi Recomp", "\"C:\\Games\\WuShiLauncher.exe\"", "\"C:\\Games\"", "C:\\Games\\WuShiLauncher.exe", "--play"};
        const uint32_t id = steam::addOrUpdate(root, shortcut);
        CHECK(id == 0xA565382Bu);
        CHECK(steam::addOrUpdate(root, shortcut) == id); // a second time updates the same entry
        const steam::Node *map = root.child("shortcuts");
        CHECK(map && map->children.size() == 2 && map->children[1].name == "1");
        CHECK(map && map->children[1].string("LaunchOptions") == "--play");
        CHECK(map && map->children[1].child("appid") && static_cast<uint32_t>(map->children[1].child("appid")->number) == id);
        const std::string written = steam::write(root);
        CHECK(written.size() >= 2 && written.substr(written.size() - 2) == "\x08\x08");
        steam::Node again;
        CHECK(steam::parse(written, again) && steam::has(again, "WuShi Recomp") && steam::has(again, "Other Game"));

        // the file: a backup of the old one, then the new one
        const std::filesystem::path file = scratch / "steam" / "config" / "shortcuts.vdf";
        steam::Node empty;
        CHECK(steam::readFile(file, empty) && empty.child("shortcuts")); // no file yet
        std::string error;
        CHECK(steam::writeFile(file, root, scratch / "steam-backups", error));
        CHECK(steam::writeFile(file, root, scratch / "steam-backups", error));
        CHECK(!std::filesystem::is_empty(scratch / "steam-backups"));
        steam::Node read;
        CHECK(steam::readFile(file, read) && steam::write(read) == written);

        CHECK(steam::remove(read, "WuShi Recomp") && !steam::has(read, "WuShi Recomp") && steam::has(read, "Other Game"));
        CHECK(!steam::parse(std::string("\x00shortcuts\x00\x01" "a", 13), read)); // cut short
    }

    void testUpdates()
    {
        CHECK(updates::compareVersions("v0.2.0", "0.1.0") > 0);
        CHECK(updates::compareVersions("0.1", "0.1.0") == 0);
        CHECK(updates::compareVersions("v1.10.0", "v1.9.9") > 0);
        CHECK(updates::compareVersions("0.0.9", "0.1.0") < 0);
        const std::string json = "{\"tag_name\": \"v0.2.0\", \"html_url\":\"https://x/y\", \"body\":\"line\\nnext \\u00e9 \\\"q\\\"\"}";
        CHECK(updates::jsonString(json, "tag_name") == "v0.2.0");
        CHECK(updates::jsonString(json, "html_url") == "https://x/y");
        CHECK(updates::jsonString(json, "body") == "line\nnext \xC3\xA9 \"q\"");
        CHECK(updates::jsonString(json, "missing").empty());

        // SHA-256 (FIPS 180-4 test vectors)
        CHECK(updates::sha256("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        CHECK(updates::sha256("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        const std::string million(1000000, 'a');
        CHECK(updates::sha256(million.data(), million.size()) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

        const std::string abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        std::vector<updates::FileEntry> files;
        std::string version;
        CHECK(updates::parsePackageIndex("#version v1.2.3\n" + abc + " 3 0 3 80 a.dll\r\n" + abc + " 3 1 9 83 sub/my file.txt\n", version, files));
        CHECK(version == "v1.2.3" && files.size() == 2);
        if (files.size() == 2)
        {
            CHECK(files[0].method == 0 && files[0].packed == 3 && files[0].offset == 80);
            CHECK(files[1].path == "sub/my file.txt" && files[1].size == 3 && files[1].method == 1 && files[1].packed == 9 && files[1].offset == 83);
        }
        CHECK(!updates::parsePackageIndex(abc + " 3 0 3 80 ../evil.dll\n", version, files));
        CHECK(!updates::parsePackageIndex(abc + " 3 0 3 80 C:/evil.dll\n", version, files));
        CHECK(!updates::parsePackageIndex(abc + " 3 2 3 80 a.dll\n", version, files)); // unknown method
        CHECK(!updates::parsePackageIndex(abc + " 3 0 4 80 a.dll\n", version, files)); // stored, sizes differ
        CHECK(!updates::parsePackageIndex(abc + " 3 a.dll\n", version, files));        // the old manifest line
        CHECK(!updates::parsePackageIndex("#version v1\n", version, files));

        std::string header("WSPAK\0\0\1", 8);
        header += std::string("\x2a\x01\0\0\0\0\0\0", 8) + abc;
        uint32_t indexSize = 0;
        std::string checksum;
        CHECK(updates::parsePackageHeader(header, indexSize, checksum) && indexSize == 0x12a && checksum == abc);
        CHECK(!updates::parsePackageHeader(header.substr(0, 79), indexSize, checksum));
        std::string other = header;
        other[7] = 2; // a later format
        CHECK(!updates::parsePackageHeader(other, indexSize, checksum));

        // stored and LZMS files unpack to their bytes
        updates::FileEntry stored;
        stored.size = stored.packed = 3;
        std::string data;
        CHECK(updates::unpack(stored, "abc", data) && data == "abc");
        CHECK(!updates::unpack(stored, "abcd", data));
#ifdef _WIN32
        {
            const std::string original = std::string(100000, 'x') + "the end";
            COMPRESSOR_HANDLE compressor = nullptr;
            CHECK(CreateCompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &compressor));
            std::string packed(original.size() + 4096, '\0');
            SIZE_T written = 0;
            CHECK(Compress(compressor, original.data(), original.size(), &packed[0], packed.size(), &written));
            CloseCompressor(compressor);
            packed.resize(written);
            updates::FileEntry lzms;
            lzms.method = 1;
            lzms.size = original.size();
            lzms.packed = packed.size();
            CHECK(packed.size() < original.size() && updates::unpack(lzms, packed, data) && data == original);
            lzms.size += 1; // the index says another size
            CHECK(!updates::unpack(lzms, packed, data));
        }
#endif

        // the releases API's shape: the release's own name first, an uploader with a name inside each asset
        const std::string release =
            R"({"tag_name":"v1","name":"HD pack","assets":[)"
            R"({"url":"u1","id":1,"name":"replacements1.zip","label":null,"uploader":{"login":"x","name":"Someone"},)"
            R"("content_type":"application/zip","size":1290600850,"digest":"sha256:)" + abc + R"(","browser_download_url":"https://h/replacements1.zip"},)"
            R"({"url":"u2","id":2,"name":"Other.zip","uploader":{"login":"x"},"size":12,"digest":null,)"
            R"("browser_download_url":"https://h/Other.zip"}],"body":"notes"})";
        const std::vector<updates::Asset> assets = updates::parseAssets(release);
        CHECK(assets.size() == 2);
        if (assets.size() == 2)
        {
            CHECK(assets[0].name == "replacements1.zip" && assets[0].size == 1290600850ull && assets[0].sha256 == abc);
            CHECK(assets[0].url == "https://h/replacements1.zip");
            CHECK(assets[1].name == "Other.zip" && assets[1].size == 12 && assets[1].sha256.empty());
        }
        CHECK(updates::parseAssets(R"({"tag_name":"v1"})").empty());
    }

    void testChangedFiles(const std::filesystem::path &scratch)
    {
        const std::filesystem::path root = scratch / "release";
        std::filesystem::create_directories(root / "sub");
        std::ofstream(root / "a.dll", std::ios::binary) << "abc";        // the same
        std::ofstream(root / "sub" / "b.txt", std::ios::binary) << "abd"; // differs
        const std::string abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        std::vector<updates::FileEntry> files;
        std::string version;
        CHECK(updates::parsePackageIndex(abc + " 3 0 3 80 a.dll\n" + abc + " 3 0 3 83 sub/b.txt\n" + abc + " 3 0 3 86 c.exe\n", version, files));
        const std::vector<updates::FileEntry> changed = updates::changedFiles(files, root);
        CHECK(changed.size() == 2 && changed[0].path == "sub/b.txt" && changed[1].path == "c.exe");
        CHECK(updates::sha256File(root / "a.dll") == abc);

        // release.txt: the installed release's tag and checksum
        CHECK(updates::readInstalled(root).tag.empty());
        CHECK(updates::writeInstalled(root, {"v0.1.0", abc}));
        const updates::Installed installed = updates::readInstalled(root);
        CHECK(installed.tag == "v0.1.0" && installed.checksum == abc);
        CHECK(std::filesystem::exists(root / "bin" / "release.txt") && !std::filesystem::exists(root / "release.txt"));
        std::ofstream(root / "bin" / "release.txt", std::ios::binary) << "v0.1.0 notachecksum\n";
        CHECK(updates::readInstalled(root).checksum.empty());
        // v0.1.0 kept it beside the launcher
        std::filesystem::remove(root / "bin" / "release.txt");
        std::ofstream(root / "release.txt", std::ios::binary) << "v0.1.0 " << abc << "\n";
        CHECK(updates::readInstalled(root).checksum == abc);
    }
}

namespace
{
    // The HD pack's cache: the mip chain, BC7 close to the picture, a pack's cache made and read back as the game reads it
    void testHdCache(const std::filesystem::path &scratch)
    {
        const uint8_t four[4 * 4] = {0, 0, 0, 0, 100, 100, 100, 100, 200, 200, 200, 200, 255, 255, 255, 255};
        const auto chain = hdcache::mipChain(four, 2, 2);
        CHECK(chain.size() == 2 && chain[1].size() == 4 && chain[1][0] == 139); // (0 + 100 + 200 + 255 + 2) / 4
        CHECK(hdcache::mipChain(four, 4, 1).size() == 3);                         // 4x1, 2x1, 1x1

        // a 12x10 picture of gradients with alpha: BC7 decodes back close to it
        const uint32_t w = 12, h = 10;
        std::vector<uint8_t> picture(w * h * 4);
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x)
            {
                uint8_t *p = &picture[(y * w + x) * 4];
                p[0] = static_cast<uint8_t>(x * 20);
                p[1] = static_cast<uint8_t>(y * 25);
                p[2] = static_cast<uint8_t>(128 + x * 5);
                p[3] = static_cast<uint8_t>(x < 6 ? 255 : 64);
            }
        std::vector<uint8_t> blocks(static_cast<size_t>(GSTextureCache::levelBytes(GSTextureCache::BC7, w, h)));
        hdcache::compressBc7(picture.data(), w, h, blocks.data());
        int worst = 0;
        long total = 0, samples = 0;
        for (uint32_t by = 0; by < (h + 3) / 4; ++by)
            for (uint32_t bx = 0; bx < (w + 3) / 4; ++bx)
            {
                uint8_t decoded[16 * 4];
                CHECK(bc7decomp::unpack_bc7(&blocks[(by * ((w + 3) / 4) + bx) * 16], reinterpret_cast<bc7decomp::color_rgba *>(decoded)));
                for (uint32_t y = 0; y < 4 && by * 4 + y < h; ++y)
                    for (uint32_t x = 0; x < 4 && bx * 4 + x < w; ++x)
                        for (int c = 0; c < 4; ++c)
                        {
                            const int e = std::abs(int(decoded[(y * 4 + x) * 4 + c]) -
                                                   int(picture[((by * 4 + y) * w + bx * 4 + x) * 4 + c]));
                            worst = std::max(worst, e);
                            total += e;
                            ++samples;
                        }
            }
        // steep gradients and a hard alpha edge in a block: BC7 at its fastest settings stays within a few levels
        CHECK(worst <= 24 && double(total) / double(samples) < 4.5);

        // a pack of two pictures (one not a picture at all): the cache holds the one, the game's reader reads it
        const std::filesystem::path pack = scratch / "Packs" / "replacements";
        std::filesystem::create_directories(pack);
        CHECK(hdcache::check(pack) == hdcache::State::NoPack);
        const std::string good = "0123456789abcdef-00000102.png";
        CHECK(stbi_write_png((pack / good).string().c_str(), int(w), int(h), 4, picture.data(), int(w * 4)) != 0);
        std::ofstream(pack / "fedcba9876543210-00000102.png", std::ios::binary) << "not a picture";
        CHECK(hdcache::check(pack) == hdcache::State::Missing);
        hdcache::Progress progress;
        std::string error;
        CHECK(hdcache::build(pack, progress, error, 2));
        CHECK(progress.total == 2 && progress.done == 2 && progress.failed == 1);
        CHECK(hdcache::check(pack) == hdcache::State::Ready);
        CHECK(!std::filesystem::exists(GSTextureCache::pathFor(pack).string() + ".part"));

        GSTexturePack::PackIndex index;
        GSTexturePack::scanFolder(pack, index);
        GSTextureCache::Reader reader;
        CHECK(reader.open(GSTextureCache::pathFor(pack), GSTextureCache::fingerprint(index), error) && reader.count() == 1);
        GSTexturePack::ReplacementName name;
        CHECK(GSTexturePack::parseReplacementName(good, name));
        const GSTextureCache::FileEntry *entry = reader.find(GSTexturePack::keyOf(name));
        std::vector<uint8_t> data;
        CHECK(entry && entry->width == w && entry->height == h && entry->levels == 4 && entry->format == GSTextureCache::BC7 &&
              reader.read(*entry, data) && std::equal(blocks.begin(), blocks.end(), data.begin()));

        // the pack changed: out of date until made again
        std::ofstream(pack / "00000000000000aa-00000102.png", std::ios::binary) << "new";
        CHECK(hdcache::check(pack) == hdcache::State::Stale);
    }

    void testSupportReport(const std::filesystem::path &scratch)
    {
        redact::Rules rules;
        rules.folders = {{"C:\\Games\\WuShi Recomp", "<GAME>"}, {"C:\\Users\\Maria", "<HOME>"}};
        rules.identities = {"Maria", "DESKTOP-42"};
        CHECK(redact::line("[mksm] settings: C:\\Games\\WuShi Recomp\\settings.ini (5 changed)", rules) ==
              "[mksm] settings: <GAME>\\settings.ini (5 changed)");
        CHECK(redact::line("pack in c:/games/wushi recomp/Packs/replacements", rules) == "pack in <GAME>/Packs/replacements");
        CHECK(redact::line("iso C:\\Users\\Maria\\Downloads\\disc.iso", rules) == "iso <HOME>\\Downloads\\disc.iso");
        CHECK(redact::line("other D:\\Stuff\\My Files\\x.txt and more", rules) == "other <PATH>");
        CHECK(redact::line("share \\\\server\\share\\a", rules) == "share <PATH>");
        CHECK(redact::line("posix /home/someone/x", rules) == "posix <PATH>");
        CHECK(redact::line("see https://example.com/a?b=c now", rules) == "see <URL> now");
        CHECK(redact::line("mail me: some.one+x@example.org.", rules) == "mail me: <EMAIL>.");
        CHECK(redact::line("token=abc123 password: \"p w\" api_key = k", rules) ==
              "token=<REDACTED> password: <REDACTED> api_key = <REDACTED>");
        CHECK(redact::line("from 192.168.1.20 and 10.0.0.1:80, not 1.2.3 or 999.1.1.1", rules) ==
              "from <IP> and <IP>:80, not 1.2.3 or 999.1.1.1");
        CHECK(redact::line("hello maria on desktop-42, mariachi stays", rules) ==
              "hello <IDENTITY> on <IDENTITY>, mariachi stays");
        CHECK(redact::line("[mksm-room]     1.0 s map 3 (0x03, area 0) Tombs - Map 1", rules) ==
              "[mksm-room]     1.0 s map 3 (0x03, area 0) Tombs - Map 1");
        CHECK(redact::line(std::string(redact::kMaxLine + 1, 'a'), rules).rfind("<a line of", 0) == 0);
        CHECK(redact::text("a\r\nMaria\nb", rules) == "a\r\n<IDENTITY>\nb");

        // the report: settings without paths, the crash, the log's head and tail, redacted
        const std::filesystem::path root = scratch / "report";
        std::filesystem::create_directories(root / "logs");
        launcher::Paths paths;
        paths.root = root;
        paths.game = root / "game";
        paths.settings = root / "settings.ini";
        {
            std::ofstream crash(root / "logs" / "crash.txt", std::ios::binary);
            crash << "WuShi Recomp crash\nwhere: ps2EntryRunner.exe+0x1234\n";
            std::ofstream log(root / "logs" / "game.log", std::ios::binary);
            log << "first line " << (root / "Packs").u8string() << "\n";
            for (int i = 0; i < 20000; ++i)
                log << "filler line " << i << "\n";
            log << "last line\n";
        }
        launcher::Settings settings;
        settings.load(paths.settings);
        settings.set("game.iso", "C:\\Secret\\disc.iso");
        redact::Rules machine;
        machine.folders = {{root.u8string(), "<GAME>"}};
        const std::string text = support::reportText(paths, settings, machine, "v0.1.1", "Windows test");
        CHECK(text.find("display.aspect = ") != std::string::npos && text.find("game.iso") == std::string::npos &&
              text.find("Secret") == std::string::npos);
        CHECK(text.find("where: ps2EntryRunner.exe+0x1234") != std::string::npos);
        CHECK(text.find("first line <GAME>") != std::string::npos && text.find("last line") != std::string::npos);
        CHECK(support::headAndTail(root / "logs" / "game.log", 4096).find("bytes left out") != std::string::npos);
        CHECK(!support::crashLog(paths).empty());
        support::dismissCrash(paths);
        CHECK(support::crashLog(paths).empty() && std::filesystem::exists(root / "logs" / "crash-seen.txt"));
        CHECK(support::reportText(paths, settings, machine, "", "x").find("ps2EntryRunner.exe+0x1234") != std::string::npos);

        // the Report form's issue: the player's words and the report in GitHub's new-issue link
        CHECK(support::urlEncode("a b&c=d/\xC3\xA9~") == "a%20b%26c%3Dd%2F%C3%A9~");
        const support::Issue issue{"Graphics", "Black room", "The room stayed black.", ""};
        const std::string body = support::issueBody(issue, "report line");
        CHECK(body.find("**Kind:** Graphics") != std::string::npos && body.find("The room stayed black.") != std::string::npos &&
              body.find("```\nreport line\n```") != std::string::npos && body.find("How to make it happen again") == std::string::npos);
        const support::IssueLink link = support::issueLink(issue, "report line");
        CHECK(link.clipboard.empty() &&
              link.url.rfind(std::string(support::kIssueUrl) + "?title=%5BGraphics%5D%20Black%20room&body=", 0) == 0);
        const support::IssueLink longReport = support::issueLink(issue, std::string(9000, 'x'));
        CHECK(longReport.url.size() <= support::kIssueLinkLimit && longReport.url.find("clipboard") != std::string::npos &&
              longReport.clipboard == std::string(9000, 'x') && longReport.url.find("room%20stayed%20black") != std::string::npos);
        const support::IssueLink empty = support::issueLink(issue, "");
        CHECK(empty.url.find("Support%20report") == std::string::npos && empty.clipboard.empty());
        // the player's own words too long: the whole body to paste, the link still short
        const support::Issue wordy{"Sound", "Crackle", std::string(1900, 'w'), "steps"};
        const support::IssueLink tooLong = support::issueLink(wordy, "report line");
        CHECK(tooLong.url.size() <= support::kIssueLinkLimit && tooLong.clipboard.find(std::string(1900, 'w')) != std::string::npos &&
              tooLong.clipboard.find("report line") != std::string::npos);
    }
}

// Issues opened by the launcher (issue_post.h): the request's text, the API's address, a body cut to GitHub's limit, a
// crash's title. Nothing is sent here.
void testIssuePost()
{
    CHECK(issues::jsonEscape("a\"b\\c\nd\te\x01\xC3\xA9") == "a\\\"b\\\\c\\nd\\te\\u0001\xC3\xA9");
    CHECK(issues::issueJson("T", "B\n") == "{\"title\":\"T\",\"body\":\"B\\n\"}");
    CHECK(issues::apiUrl("https://github.com/owner/repo/issues/new") == "https://api.github.com/repos/owner/repo/issues");
    CHECK(issues::apiUrl("https://github.com/owner/repo") == "https://api.github.com/repos/owner/repo/issues");
    CHECK(issues::apiUrl("https://example.com/owner/repo").empty() && issues::apiUrl("https://github.com/owner").empty());
    CHECK(issues::apiUrl(launcher::kProfile.issueUrl).find("https://api.github.com/repos/") == 0);
    CHECK(issues::fitBody("short") == "short");
    std::string body = "start\n```\n";
    for (int i = 0; i < 5000; ++i)
        body += "line " + std::to_string(i) + " of the game's output\n";
    body += "```\nend\n";
    const std::string fitted = issues::fitBody(body, 20000);
    CHECK(fitted.size() < 20100 && fitted.find("start") == 0 && fitted.find("end\n") != std::string::npos &&
          fitted.find("[... cut") != std::string::npos);
    size_t fences = 0;
    for (size_t at = fitted.find("```"); at != std::string::npos; at = fitted.find("```", at + 3))
        ++fences;
    CHECK(fences % 2 == 0);
    CHECK(issues::crashTitle("WuShi Recomp crash\nwhat: access violation\nwhere: ps2EntryRunner.exe+0x1234\nthread: main\n") ==
          "Crash: access violation at ps2EntryRunner.exe+0x1234");
    CHECK(issues::crashTitle("") == "Crash");
}

int main()
{
    const std::filesystem::path scratch = std::filesystem::temp_directory_path() / "wushi_launcher_tests";
    std::error_code error;
    std::filesystem::remove_all(scratch, error);
    std::filesystem::create_directories(scratch);
    testBootLine();
    testCodeEntry();
    testGameProfile();
    testSaveFormat();
    testControls();
    testIso(scratch);
    testSettingsText(scratch);
    testPaths(scratch);
    testSaves(scratch);
    testCard(scratch);
    testRoomNames(scratch);
    testSteam(scratch);
    testUpdates();
    testChangedFiles(scratch);
    testHdCache(scratch);
    testSupportReport(scratch);
    testIssuePost();
    std::filesystem::remove_all(scratch, error);
    std::printf("launcher tests: %d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
