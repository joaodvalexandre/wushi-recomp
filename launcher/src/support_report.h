#pragma once
// The support report: one text file in reports\ that a player attaches to an issue (nothing is sent anywhere): the
// launcher's and the game's versions, Windows' version, the settings that say how the game ran (display, controls,
// language; never a path), the crash (logs\crash.txt, written by the game's src/z_crash.cpp) and the game's output
// (logs\game.log, its start and its end when long), every line passed through redact.h. The minidump the game wrote
// (logs\crash.dmp: threads, stacks and registers, no full memory) is copied beside it, for the player to add if asked.

#include "launcher_core.h"
#include "redact.h"

#include <filesystem>
#include <string>

namespace support
{
    // The last crash the game logged, if any (logs\crash.txt).
    std::filesystem::path crashLog(const launcher::Paths &paths);

    // The machine's names and folders to take out of a report: the game's folder as <GAME>, the user's folder as
    // <HOME>, the user name and the computer name as <IDENTITY>.
    redact::Rules machineRules(const launcher::Paths &paths);

    // A file's start and end when longer than limit (cut at line starts, with a note between), else all of it.
    std::string headAndTail(const std::filesystem::path &file, size_t limit);

    // The report's text, redacted. release: bin\release.txt's tag; system: Windows' version.
    std::string reportText(const launcher::Paths &paths, const launcher::Settings &settings, const redact::Rules &rules,
                           const std::string &release, const std::string &system);

    // Writes reports\WuShi-report-<time>.txt (and -crash.dmp when the game left one); the report's file in out.
    bool write(const launcher::Paths &paths, const launcher::Settings &settings, std::filesystem::path &out,
               std::string &error);

    // Moves the crash log aside (crash-seen.txt) once the player has answered, so the launcher does not ask again.
    void dismissCrash(const launcher::Paths &paths);

    // The page where a player opens an issue.
    inline constexpr const char *kIssueUrl = launcher::kProfile.issueUrl;

    // A problem as the launcher's Report form asks it: nothing is sent by the launcher, the form fills GitHub's page
    // for a new issue in the browser and the player sends it there with a GitHub account.
    struct Issue
    {
        std::string kind;  // "Crash or freeze", "Graphics", ...
        std::string title; // the player's words
        std::string what;  // what happened
        std::string steps; // how to make it happen again (may be empty)
    };

    // The issue's text (Markdown): the kind, the player's words, and the support report when given.
    std::string issueBody(const Issue &issue, const std::string &report);

    // Percent-encoding for a URL's query (RFC 3986's unreserved characters kept).
    std::string urlEncode(const std::string &text);

    // GitHub's new-issue page filled in (title and body), at most `limit` characters long: a longer link fails (Windows'
    // shell cuts a link at about 2,000 characters, GitHub answers 400 or 500 to long ones with a signed-in browser's
    // cookies). What does not fit is in `clipboard`, for the launcher to put there and the player to paste: the report
    // first; when the player's own words are too long as well, the whole body.
    struct IssueLink
    {
        std::string url;
        std::string clipboard; // empty: everything is in the link
    };
    inline constexpr size_t kIssueLinkLimit = 2000;
    IssueLink issueLink(const Issue &issue, const std::string &report, size_t limit = kIssueLinkLimit);
}
