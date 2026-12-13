#pragma once
// Takes personal data out of text before it goes into a support report (launcher/src/support_report.cpp): the report
// is made to be attached to a public issue by the player. Applied line by line, in this order:
//   1. the game folder (and the other known folders) at the start of a path -> <GAME> (the rest of the path kept, it
//      only names the game's own files);
//   2. URLs -> <URL>, e-mail addresses -> <EMAIL>;
//   3. token, password, secret, api_key, access_key, authorization followed by = or : -> the value <REDACTED>;
//   4. any other absolute path (C:\..., \\server\..., /home/...) -> <PATH>, and the rest of the line dropped (a path can
//      hold spaces, and losing the end of a line is better than leaking a folder named after the player);
//   5. IPv4 addresses -> <IP>;
//   6. the machine's own names (the user name, the computer name, given by the caller) as whole words, any case ->
//      <IDENTITY>, so that a name in a message without a path is caught too.
// Lines longer than kMaxLine are replaced by a note. No Windows dependencies: tested in launcher_tests.

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace redact
{
    inline constexpr size_t kMaxLine = 16 * 1024;

    struct Rules
    {
        std::vector<std::pair<std::string, std::string>> folders; // a folder (any slash, any case) and its tag
        std::vector<std::string> identities;                      // the user's and the computer's names
    };

    namespace detail
    {
        inline char lower(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
        inline bool slash(char c) { return c == '\\' || c == '/'; }
        inline bool wordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.'; }

        // whether text at i starts with folder (case and slashes ignored), then a slash or the end of a path
        inline size_t folderAt(const std::string &text, size_t i, const std::string &folder)
        {
            if (folder.empty() || i + folder.size() > text.size())
                return 0;
            for (size_t k = 0; k < folder.size(); ++k)
            {
                const char a = text[i + k], b = folder[k];
                if (slash(a) && slash(b))
                    continue;
                if (lower(a) != lower(b))
                    return 0;
            }
            const size_t end = i + folder.size();
            if (end < text.size() && !slash(text[end]) && text[end] != '"' && text[end] != '\'' && text[end] != ' ' &&
                text[end] != ')' && text[end] != ',' && text[end] != ';')
                return 0;
            return folder.size();
        }

        inline bool pathStart(const std::string &t, size_t i)
        {
            const bool before = i == 0 || !wordChar(t[i - 1]);
            if (!before)
                return false;
            // C:\ or C:/
            if (i + 2 < t.size() && std::isalpha(static_cast<unsigned char>(t[i])) && t[i + 1] == ':' && slash(t[i + 2]))
                return true;
            // \\server\share
            if (i + 2 < t.size() && t[i] == '\\' && t[i + 1] == '\\' && std::isalnum(static_cast<unsigned char>(t[i + 2])))
                return true;
            // /home/... /Users/... /mnt/... (POSIX absolute paths of the usual roots)
            static const char *roots[] = {"/home/", "/Users/", "/mnt/", "/media/", "/root/", "/tmp/", "/var/", "/opt/"};
            for (const char *r : roots)
                if (t.compare(i, std::char_traits<char>::length(r), r) == 0)
                    return true;
            return false;
        }

        inline std::string replaceUrlsAndMail(const std::string &t)
        {
            std::string out;
            size_t i = 0;
            while (i < t.size())
            {
                const auto starts = [&](const char *p) {
                    const size_t n = std::char_traits<char>::length(p);
                    if (i + n > t.size())
                        return false;
                    for (size_t k = 0; k < n; ++k)
                        if (lower(t[i + k]) != p[k])
                            return false;
                    return true;
                };
                if (starts("http://") || starts("https://") || starts("ftp://"))
                {
                    while (i < t.size() && !std::isspace(static_cast<unsigned char>(t[i])) && t[i] != '"' && t[i] != '\'' &&
                           t[i] != ')' && t[i] != '>')
                        ++i;
                    out += "<URL>";
                    continue;
                }
                if (t[i] == '@' && i > 0 && wordChar(t[i - 1]) && i + 1 < t.size() && wordChar(t[i + 1]))
                {
                    // the local part before, the domain after (with a dot in it)
                    size_t b = out.size();
                    while (b > 0 && (wordChar(out[b - 1]) || out[b - 1] == '+'))
                        --b;
                    size_t e = i + 1;
                    bool dot = false;
                    for (; e < t.size() && wordChar(t[e]); ++e)
                        dot = dot || t[e] == '.';
                    while (e > i + 1 && t[e - 1] == '.') // the sentence's full stop is not the domain's
                        --e;
                    if (dot)
                    {
                        out.erase(b);
                        out += "<EMAIL>";
                        i = e;
                        continue;
                    }
                }
                out += t[i++];
            }
            return out;
        }

        inline std::string replaceSecrets(std::string t)
        {
            static const char *keys[] = {"authorization", "access_key", "api_key", "password", "passwd", "secret", "token"};
            const std::string tag = "<REDACTED>";
            for (const char *key : keys)
            {
                const size_t n = std::char_traits<char>::length(key);
                size_t from = 0;
                while (true)
                {
                    std::string lowered(t.size(), ' ');
                    std::transform(t.begin(), t.end(), lowered.begin(), lower);
                    const size_t at = lowered.find(key, from);
                    if (at == std::string::npos)
                        break;
                    from = at + n;
                    size_t j = at + n;
                    while (j < lowered.size() && wordChar(lowered[j]) && lowered[j] != '.')
                        ++j; // token_x, passwords
                    while (j < lowered.size() && lowered[j] == ' ')
                        ++j;
                    if (j >= lowered.size() || (lowered[j] != '=' && lowered[j] != ':'))
                        continue;
                    ++j;
                    while (j < lowered.size() && lowered[j] == ' ')
                        ++j;
                    size_t e = j;
                    const char quote = e < lowered.size() && (lowered[e] == '"' || lowered[e] == '\'') ? lowered[e] : 0;
                    if (quote)
                    {
                        e = lowered.find(quote, e + 1);
                        e = e == std::string::npos ? lowered.size() : e + 1;
                    }
                    else
                        while (e < lowered.size() && !std::isspace(static_cast<unsigned char>(lowered[e])) && lowered[e] != ',')
                            ++e;
                    if (e > j)
                    {
                        t = t.substr(0, j) + tag + t.substr(e);
                        from = j + tag.size();
                    }
                }
            }
            return t;
        }

        inline std::string replaceIps(const std::string &t)
        {
            std::string out;
            size_t i = 0;
            while (i < t.size())
            {
                if (std::isdigit(static_cast<unsigned char>(t[i])) && (i == 0 || (!wordChar(t[i - 1]) || t[i - 1] == '-')))
                {
                    size_t j = i;
                    int parts = 0;
                    bool ok = true;
                    while (parts < 4)
                    {
                        size_t k = j;
                        int value = 0;
                        while (k < t.size() && std::isdigit(static_cast<unsigned char>(t[k])) && k - j < 3)
                            value = value * 10 + (t[k++] - '0');
                        if (k == j || value > 255)
                        {
                            ok = false;
                            break;
                        }
                        ++parts;
                        j = k;
                        if (parts < 4)
                        {
                            if (j < t.size() && t[j] == '.')
                                ++j;
                            else
                            {
                                ok = false;
                                break;
                            }
                        }
                    }
                    if (ok && parts == 4 && (j >= t.size() || !(std::isalnum(static_cast<unsigned char>(t[j])) ||
                                                                (t[j] == '.' && j + 1 < t.size() && std::isdigit(static_cast<unsigned char>(t[j + 1]))))))
                    {
                        out += "<IP>";
                        i = j;
                        continue;
                    }
                }
                out += t[i++];
            }
            return out;
        }

        inline std::string replaceIdentities(const std::string &t, const std::vector<std::string> &names)
        {
            std::string out = t;
            for (const std::string &name : names)
            {
                if (name.size() < 2)
                    continue;
                size_t i = 0;
                while (i + name.size() <= out.size())
                {
                    bool same = true;
                    for (size_t k = 0; k < name.size() && same; ++k)
                        same = lower(out[i + k]) == lower(name[k]);
                    const bool before = i == 0 || !std::isalnum(static_cast<unsigned char>(out[i - 1]));
                    const size_t end = i + name.size();
                    const bool after = end >= out.size() || !std::isalnum(static_cast<unsigned char>(out[end]));
                    if (same && before && after)
                    {
                        out.replace(i, name.size(), "<IDENTITY>");
                        i += 10;
                    }
                    else
                        ++i;
                }
            }
            return out;
        }
    }

    inline std::string line(const std::string &input, const Rules &rules)
    {
        if (input.size() > kMaxLine)
            return "<a line of " + std::to_string(input.size()) + " characters left out>";
        // 1. the known folders, longest first
        std::vector<std::pair<std::string, std::string>> folders = rules.folders;
        std::sort(folders.begin(), folders.end(), [](const auto &a, const auto &b) { return a.first.size() > b.first.size(); });
        std::string text;
        for (size_t i = 0; i < input.size();)
        {
            size_t matched = 0;
            for (const auto &[folder, tag] : folders)
                if ((matched = detail::folderAt(input, i, folder)) != 0)
                {
                    text += tag;
                    break;
                }
            if (matched)
                i += matched;
            else
                text += input[i++];
        }
        // 2, 3
        text = detail::replaceUrlsAndMail(text);
        text = detail::replaceSecrets(text);
        // 4. other absolute paths: the rest of the line goes
        for (size_t i = 0; i < text.size(); ++i)
            if (detail::pathStart(text, i))
            {
                text = text.substr(0, i) + "<PATH>";
                break;
            }
        // 5, 6
        text = detail::replaceIps(text);
        return detail::replaceIdentities(text, rules.identities);
    }

    inline std::string text(const std::string &input, const Rules &rules)
    {
        std::string out;
        size_t start = 0;
        while (start <= input.size())
        {
            size_t end = input.find('\n', start);
            if (end == std::string::npos)
                end = input.size();
            std::string piece = input.substr(start, end - start);
            const bool cr = !piece.empty() && piece.back() == '\r';
            if (cr)
                piece.pop_back();
            out += line(piece, rules);
            if (end < input.size())
                out += cr ? "\r\n" : "\n";
            start = end + 1;
        }
        return out;
    }
}
