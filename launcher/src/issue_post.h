#pragma once
// Issues opened by the launcher itself in the project's GitHub repository (the user, 2026-12-20: crash reports posted
// straight to GitHub's issues, with the token in the launcher). The token is a fine-grained one, Issues only, of that one
// repository; it is never committed: the build reads secrets/issue_token.txt (git-ignored) or WUSHI_ISSUE_TOKEN and
// puts it in the program scrambled (generated/issue_token.h). A build without it has no token: the launcher then fills
// GitHub's page in the browser as before (support::issueLink).

#include <cstddef>
#include <string>

namespace issues
{
    // A token is built in: the launcher can open issues itself.
    bool available();

    // JSON string escaping (quotes, backslashes, control characters; UTF-8 passed through).
    std::string jsonEscape(const std::string &text);

    // The request's body: {"title": ..., "body": ...}.
    std::string issueJson(const std::string &title, const std::string &body);

    // The API's address for the issues of the repository whose new-issue page is given
    // (https://github.com/<owner>/<repo>/issues/new -> https://api.github.com/repos/<owner>/<repo>/issues); empty when
    // the page is not a GitHub repository's.
    std::string apiUrl(const std::string &issuePage);

    // GitHub takes at most 65,536 characters in an issue's body: a longer one keeps its start and its end, with a note
    // between (cut at line starts).
    inline constexpr size_t kBodyLimit = 60000;
    std::string fitBody(const std::string &body, size_t limit = kBodyLimit);

    // An issue title for a crash, from the game's crash log (logs\crash.txt: "what: ..." and "where: ..." lines).
    std::string crashTitle(const std::string &crashText);

    struct Posted
    {
        int status = 0;    // HTTP status: 201 when the issue was opened, 0 without an answer
        std::string url;   // the new issue's page
        std::string error; // a short reason when it failed
    };

    // Opens the issue (blocking, a few seconds at most: run it off the window's thread).
    Posted post(const std::string &title, const std::string &body);
}
