// Discord Rich Presence (docs/QOL.md, section 7): what the player is doing, shown by the local Discord client:
// "In the menus", or the characters and the level ("Kung Lao", "Wu-Shi Academy"; "Liu Kang & Kung Lao"; "Scorpion
// 1 - 0 Sub-Zero", "Rooftops"; "Survival - Level 3"), with the time played. Host side only: the game's side writes what it is
// doing into presence_state.h's store (the room watcher, mksm_overrides.cpp); a thread of
// its own here turns it into the activity (presenceText) and hands it to the client (runtime/ps2_discord_rpc.h), which
// talks to Discord's IPC pipe on its own thread, at most one update every 15 s, never blocking the game, silent when
// Discord is not running.
//
//   discord.presence (MKSM_DISCORD)  1 (the default) shows it, 0 not; the launcher's "Discord Rich Presence" row
//   MKSM_DISCORD_APP_ID=<id>         the Discord application's id, over kDiscordAppId below; empty: nothing starts
//   MKSM_DISCORD_LARGE_IMAGE=<key>   the large image's key, "logo" by default (empty: no image)
//   MKSM_DISCORD_SMALL_IMAGES=0|1    the small image per mode (the keys "story", "koop", "versus", "survival"), over
//                                    kDiscordSmallImages below: only once the application has those images
//   MKSM_TRACE_DISCORD=1             logs each activity given to the client ([mksm-discord]); it also runs without an
//                                    application id, to see the wording without Discord
//
// Started by the override module's install (startDiscordPresence), after settings.ini was read. The file name sorts
// after sub_*: the runner compiles src/ in unity batches in name order (AGENTS.md).
#include "presence_state.h"
#include "settings_file.h"
#include "runtime/ps2_discord_rpc.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace
{
    // The Discord application's id is kept out of the repository: scripts\build.ps1 writes it from the git-ignored
    // config\discord_app_id.txt into discord_app_id.h beside this file. Without it the presence starts only with
    // MKSM_DISCORD_APP_ID.
#if __has_include("discord_app_id.h")
#include "discord_app_id.h"
#endif
#ifndef MKSM_DISCORD_APP_ID_LOCAL
#define MKSM_DISCORD_APP_ID_LOCAL ""
#endif
    constexpr const char *kDiscordAppId = MKSM_DISCORD_APP_ID_LOCAL;
    // The application's Rich Presence assets: the large image (the game's logo) and the small one per mode. Turn the
    // small images on once the application has "story", "koop", "versus" and "survival".
    constexpr const char *kLargeImage = "logo";
    constexpr const char *kLargeText = "MKSM";
    constexpr bool kDiscordSmallImages = false;
    // How often the game's state is looked at (the client itself sends at most one activity every 15 s, the newest).
    constexpr std::chrono::milliseconds kPoll{1000};
    constexpr std::chrono::milliseconds kSettle{3000};
    // How often discord_lines.txt is looked at for a change
    constexpr std::chrono::milliseconds kLinesCheck{3000};

    bool envFlag(const char *name, bool fallback)
    {
        const char *value = std::getenv(name);
        if (!value || !*value)
            return fallback;
        return std::strcmp(value, "0") != 0;
    }

    class MksmDiscordPresence
    {
    public:
        void start()
        {
            if (m_thread.joinable() || !envFlag("MKSM_DISCORD", true))
                return;
            const char *idEnv = std::getenv("MKSM_DISCORD_APP_ID");
            const std::string id = idEnv ? idEnv : kDiscordAppId;
            m_trace = envFlag("MKSM_TRACE_DISCORD", false);
            if (id.empty() && !m_trace)
                return;
            const char *large = std::getenv("MKSM_DISCORD_LARGE_IMAGE");
            m_largeImage = large ? large : kLargeImage;
            m_smallImages = envFlag("MKSM_DISCORD_SMALL_IMAGES", kDiscordSmallImages);
            m_startUnix = std::chrono::duration_cast<std::chrono::seconds>(
                              std::chrono::system_clock::now().time_since_epoch())
                              .count();
            m_seen = mksm_presence::store().version();
            const ps2_discord_rpc::Activity first = activity(mksm_presence::store().get());
            m_last = m_pending = first;
            if (!id.empty())
            {
                m_client = std::make_unique<ps2_discord_rpc::Client>(id, first);
                m_client->start();
            }
            loadLines(true);
            mksm_presence::store().setActive(true);
            std::fprintf(stderr, "[mksm] Discord Rich Presence%s\n",
                         id.empty() ? ": no application id, traced only" : " on");
            if (m_trace)
                trace(first);
            m_thread = std::thread([this] { run(); });
        }

        ~MksmDiscordPresence()
        {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_stop = true;
            }
            m_cv.notify_all();
            if (m_thread.joinable())
                m_thread.join();
            if (m_client)
                m_client->stop();
        }

    private:
        ps2_discord_rpc::Activity activity(const mksm_presence::State &state) const
        {
            const mksm_presence::Text text = mksm_presence::presenceText(state);
            ps2_discord_rpc::Activity a;
            a.details = text.details;
            a.state = text.state;
            a.largeImage = m_largeImage;
            a.largeText = kLargeText;
            if (m_smallImages)
            {
                a.smallImage = text.smallImage;
                a.smallText = text.smallText;
            }
            a.startUnix = m_startUnix;
            return a;
        }

        static void trace(const ps2_discord_rpc::Activity &a)
        {
            std::fprintf(stderr, "[mksm-discord] %s | %s | %s\n", a.details.c_str(), a.state.c_str(),
                         a.smallImage.empty() ? "-" : a.smallImage.c_str());
        }

        // discord_lines.txt beside settings.ini (presence_state.h, parseLines): written with the built-in lines when it
        // does not exist, read again when its time changes
        void loadLines(bool first)
        {
            std::error_code error;
            if (first)
                m_linesPath = mksm_settings::path().parent_path() / "discord_lines.txt";
            if (first && !std::filesystem::exists(m_linesPath, error))
            {
                std::ofstream out(m_linesPath, std::ios::binary);
                out << mksm_presence::formatLines(mksm_presence::defaultLines());
                if (out)
                    std::fprintf(stderr, "[mksm] Discord lines written: %s\n", m_linesPath.string().c_str());
            }
            const auto time = std::filesystem::last_write_time(m_linesPath, error);
            if (error || (!first && time == m_linesTime))
                return;
            m_linesTime = time;
            std::ifstream in(m_linesPath, std::ios::binary);
            std::stringstream text;
            text << in.rdbuf();
            if (!in)
                return;
            const mksm_presence::LineTables lines = mksm_presence::parseLines(text.str());
            std::fprintf(stderr, "[mksm] Discord lines %s: %zu for the cutscenes, %zu for play\n",
                         first ? "read" : "read again", lines.cutscene.size(), lines.exploring.size());
            mksm_presence::lineStore().set(lines);
        }

        void run()
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            while (!m_stop)
            {
                m_cv.wait_for(lock, kPoll, [this] { return m_stop; });
                if (m_stop)
                    break;
                const auto now = std::chrono::steady_clock::now();
                if (now - m_linesCheckedAt >= kLinesCheck)
                {
                    m_linesCheckedAt = now;
                    loadLines(false);
                }
                const uint64_t version = mksm_presence::store().version();
                if (version != m_seen)
                {
                    m_seen = version;
                    const ps2_discord_rpc::Activity next = activity(mksm_presence::store().get());
                    if (!(next == m_pending))
                    {
                        m_pending = next; // a change the wording does not show (the room in the same area) is none
                        m_pendingSince = now;
                    }
                }
                // a state is shown once it has held for kSettle: Discord takes one update per 15 s, which a passing
                // state (a pause menu opened for a second, a message box) would otherwise keep on screen
                if (m_pending == m_last || now - m_pendingSince < kSettle)
                    continue;
                m_last = m_pending;
                if (m_trace)
                    trace(m_last);
                if (m_client)
                    m_client->update(m_last);
            }
        }

        std::unique_ptr<ps2_discord_rpc::Client> m_client;
        std::filesystem::path m_linesPath;
        std::filesystem::file_time_type m_linesTime{};
        std::chrono::steady_clock::time_point m_linesCheckedAt;
        std::string m_largeImage;
        bool m_smallImages = false;
        bool m_trace = false;
        int64_t m_startUnix = 0;
        uint64_t m_seen = 0; // the store's version last looked at
        ps2_discord_rpc::Activity m_last;
        ps2_discord_rpc::Activity m_pending; // the newest state, shown once it has held for kSettle
        std::chrono::steady_clock::time_point m_pendingSince;
        std::mutex m_mutex;
        std::condition_variable m_cv;
        bool m_stop = false;
        std::thread m_thread;
    };

    MksmDiscordPresence g_mksmDiscordPresence;
}

namespace mksm_presence
{
    void startDiscordPresence() { g_mksmDiscordPresence.start(); }
}
