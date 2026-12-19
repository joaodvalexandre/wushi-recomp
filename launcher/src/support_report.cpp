#include "support_report.h"

#include "settings_ini.h"
#include "updates.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace support
{
    namespace
    {
        std::string readAll(const std::filesystem::path &file)
        {
            std::ifstream in(file, std::ios::binary);
            std::ostringstream text;
            text << in.rdbuf();
            return text.str();
        }

        std::string utf8(const std::wstring &wide)
        {
            const std::filesystem::path p(wide);
            const auto u = p.u8string();
            return std::string(u.begin(), u.end());
        }

        std::string pathText(const std::filesystem::path &p)
        {
            const auto u = p.u8string();
            return std::string(u.begin(), u.end());
        }

        void addFolder(redact::Rules &rules, const std::filesystem::path &folder, const char *tag)
        {
            if (folder.empty())
                return;
            std::string text = pathText(folder.lexically_normal());
            while (text.size() > 3 && (text.back() == '\\' || text.back() == '/'))
                text.pop_back();
            if (text.size() > 3)
                rules.folders.emplace_back(text, tag);
        }

        void addIdentity(redact::Rules &rules, const std::string &name)
        {
            if (name.size() >= 2 && std::find(rules.identities.begin(), rules.identities.end(), name) == rules.identities.end())
                rules.identities.push_back(name);
        }

        // the settings that say how the game ran: no paths, no ids
        bool reported(const std::string &key)
        {
            return key.rfind("display.", 0) == 0 || key.rfind("controls.", 0) == 0 || key.rfind("launcher.", 0) == 0 ||
                   key == "game.language" || key == "game.classic" || key == "mods.mksmhook";
        }
    }

    std::filesystem::path crashLog(const launcher::Paths &paths)
    {
        const std::filesystem::path file = paths.root / "logs" / "crash.txt";
        std::error_code error;
        return std::filesystem::is_regular_file(file, error) ? file : std::filesystem::path();
    }

    redact::Rules machineRules(const launcher::Paths &paths)
    {
        redact::Rules rules;
        addFolder(rules, paths.root, "<GAME>");
        for (const char *variable : {"USERPROFILE", "HOME"})
            if (const char *v = std::getenv(variable))
                addFolder(rules, std::filesystem::path(v), "<HOME>");
        for (const char *variable : {"USERNAME", "USER", "LOGNAME", "COMPUTERNAME", "USERDOMAIN", "HOSTNAME"})
            if (const char *v = std::getenv(variable))
                addIdentity(rules, v);
#ifdef _WIN32
        wchar_t name[256] = {};
        DWORD size = 256;
        if (GetUserNameW(name, &size))
            addIdentity(rules, utf8(name));
        size = 256;
        if (GetComputerNameW(name, &size))
            addIdentity(rules, utf8(name));
#endif
        return rules;
    }

    std::string headAndTail(const std::filesystem::path &file, size_t limit)
    {
        const std::string all = readAll(file);
        if (all.size() <= limit)
            return all;
        const size_t headSize = limit / 4;
        size_t headEnd = all.rfind('\n', headSize);
        headEnd = headEnd == std::string::npos ? headSize : headEnd + 1;
        size_t tailStart = all.find('\n', all.size() - (limit - headSize));
        tailStart = tailStart == std::string::npos ? all.size() - (limit - headSize) : tailStart + 1;
        return all.substr(0, headEnd) + "\n<... " + std::to_string(tailStart - headEnd) + " bytes left out ...>\n\n" +
               all.substr(tailStart);
    }

    std::string reportText(const launcher::Paths &paths, const launcher::Settings &settings, const redact::Rules &rules,
                           const std::string &release, const std::string &system)
    {
        std::string text = std::string(launcher::kProfile.displayName) + " support report\n";
        text += "launcher: " + std::string(launcher::kVersion) + "\n";
        text += "release: " + (release.empty() ? std::string("(not from a release)") : release) + "\n";
        text += "system: " + system + "\n";

        text += "\n== settings ==\n";
        for (const mksm_settings::Setting &setting : mksm_settings::kSettings)
            if (reported(setting.key))
            {
                const std::string value = settings.get(setting.key);
                text += std::string(setting.key) + " = " + value + (value != setting.defaultValue ? "" : " (default)") + "\n";
            }

        // the last crash, asked about already or not
        std::filesystem::path crash = crashLog(paths);
        std::error_code seen;
        if (crash.empty() && std::filesystem::is_regular_file(paths.root / "logs" / "crash-seen.txt", seen))
            crash = paths.root / "logs" / "crash-seen.txt";
        text += "\n== crash (logs\\" + (crash.empty() ? std::string("crash.txt") : pathText(crash.filename())) + ") ==\n";
        text += crash.empty() ? std::string("(none)\n") : readAll(crash);

        text += "\n== game output (logs\\game.log) ==\n";
        const std::filesystem::path log = paths.root / "logs" / "game.log";
        std::error_code error;
        text += std::filesystem::is_regular_file(log, error) ? headAndTail(log, 1024 * 1024) : std::string("(none)\n");
        return redact::text(text, rules);
    }

    std::string issueBody(const Issue &issue, const std::string &report)
    {
        std::string body = "**Kind:** " + issue.kind + "\n\n### What happened\n\n" + issue.what + "\n";
        if (!issue.steps.empty())
            body += "\n### How to make it happen again\n\n" + issue.steps + "\n";
        if (!report.empty())
            body += "\n### Support report\n\n```\n" + report + (report.back() == '\n' ? "" : "\n") + "```\n";
        body += "\n_Written with the launcher's Report form (" + std::string(launcher::kVersion) +
                "); folders, user and computer names are taken out of the report._\n";
        return body;
    }

    std::string urlEncode(const std::string &text)
    {
        static const char *const kHex = "0123456789ABCDEF";
        std::string out;
        for (const unsigned char c : text)
        {
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                c == '.' || c == '~')
                out += static_cast<char>(c);
            else
            {
                out += '%';
                out += kHex[c >> 4];
                out += kHex[c & 15];
            }
        }
        return out;
    }

    IssueLink issueLink(const Issue &issue, const std::string &report, size_t limit)
    {
        const std::string title = urlEncode("[" + issue.kind + "] " + issue.title);
        const auto link = [&](const std::string &body) {
            return std::string(kIssueUrl) + "?title=" + title + "&body=" + urlEncode(body);
        };
        IssueLink out{link(issueBody(issue, report)), {}};
        if (out.url.size() <= limit)
            return out;
        if (!report.empty())
        {
            out.url = link(issueBody(issue, "(The support report is in your clipboard: paste it here, in place of this line.)"));
            out.clipboard = report;
            if (out.url.size() <= limit)
                return out;
        }
        // the player's own words too long for a link: the whole body to paste
        out.url = link("(What you wrote in the launcher's Report form is in your clipboard: paste it here, in place of this line.)");
        out.clipboard = issueBody(issue, report);
        return out;
    }

    bool write(const launcher::Paths &paths, const launcher::Settings &settings, std::filesystem::path &out, std::string &error)
    {
        std::string system = "unknown";
#ifdef _WIN32
        using RtlGetVersion = LONG(WINAPI *)(OSVERSIONINFOW *);
        if (const auto get = reinterpret_cast<RtlGetVersion>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))
        {
            OSVERSIONINFOW info = {};
            info.dwOSVersionInfoSize = sizeof(info);
            if (get(&info) == 0)
                system = "Windows " + std::to_string(info.dwMajorVersion) + "." + std::to_string(info.dwMinorVersion) +
                         " build " + std::to_string(info.dwBuildNumber);
        }
#else
        system = "not Windows";
#endif
        const updates::Installed installed = updates::readInstalled(paths.root);
        const std::string text = reportText(paths, settings, machineRules(paths), installed.tag, system);

        const std::time_t now = std::time(nullptr);
        std::tm local = {};
#ifdef _WIN32
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        char stamp[32];
        std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &local);
        const std::filesystem::path folder = paths.root / "reports";
        std::error_code code;
        std::filesystem::create_directories(folder, code);
        out = folder / (std::string(launcher::kProfile.reportPrefix) + stamp + ".txt");
        {
            std::ofstream file(out, std::ios::binary);
            file << text;
            if (!file)
            {
                error = "The report could not be written in the reports folder.";
                return false;
            }
        }
        const std::filesystem::path dump = paths.root / "logs" / "crash.dmp";
        if (std::filesystem::is_regular_file(dump, code))
            std::filesystem::copy_file(dump, folder / (std::string(launcher::kProfile.reportPrefix) + stamp + "-crash.dmp"),
                                       std::filesystem::copy_options::overwrite_existing, code);
        return true;
    }

    void dismissCrash(const launcher::Paths &paths)
    {
        std::error_code error;
        const std::filesystem::path logs = paths.root / "logs";
        std::filesystem::rename(logs / "crash.txt", logs / "crash-seen.txt", error);
    }
}
