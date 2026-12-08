// (noxcpp) The language files' format (lang_file.hpp).
#include "noxcore/strings/lang_file.hpp"

namespace nox::strings::langfile {

namespace {

std::string_view trim(std::string_view s, std::string_view chars)
{
    while (!s.empty() && chars.find(s.front()) != std::string_view::npos) s.remove_prefix(1);
    while (!s.empty() && chars.find(s.back()) != std::string_view::npos) s.remove_suffix(1);
    return s;
}

/// What "\c" stands for, or 0 (not an escape: the backslash stays).
char escaped(char c)
{
    switch (c) {
    case 'n': return '\n';
    case 't': return '\t';
    case 's': return ' ';
    case '\\':
    case '@':
    case '=':
    case '[':
    case ']':
    case '#': return c;
    default: return 0;
    }
}

std::string unescape(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            if (const char c = escaped(s[i + 1])) {
                out += c;
                ++i;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

/// The positions of `chars` in `s` that no backslash escapes.
template <typename F>
void eachUnescaped(std::string_view s, std::string_view chars, F&& f)
{
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            ++i;
        } else if (chars.find(s[i]) != std::string_view::npos && !f(i)) {
            return;
        }
    }
}

std::uint8_t tagNamed(std::string_view t)
{
    if (t == "ok") return kOk;
    if (t == "stale") return kStale;
    if (t == "m") return kMasculine;
    if (t == "f") return kFeminine;
    if (t == "n") return kNeuter;
    if (t == "pl") return kPlural;
    return 0;
}

bool tagChar(char c)
{
    return c >= 'a' && c <= 'z';
}

} // namespace

std::vector<Line> parse(std::string_view text, char separator, std::uint8_t allowed, std::vector<std::string>& errors)
{
    std::vector<Line> out;
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    std::string section;
    int lineNo = 0;
    while (!text.empty()) {
        const std::size_t nl = text.find('\n');
        const std::string_view line = trim(text.substr(0, nl), " \t\r");
        text = nl == std::string_view::npos ? std::string_view() : text.substr(nl + 1);
        ++lineNo;
        const auto fail = [&](const std::string& why) { errors.push_back(std::to_string(lineNo) + ": " + why); };
        if (line.empty() || line.front() == '#') {
            continue;
        }
        if (line.front() == '[') {
            std::size_t last = std::string_view::npos;
            eachUnescaped(line, "]", [&](std::size_t i) {
                last = i;
                return true;
            });
            if (last != line.size() - 1) {
                fail("a heading without its ']'");
                continue;
            }
            section = unescape(line.substr(1, line.size() - 2));
            continue;
        }
        std::size_t eq = std::string_view::npos;
        eachUnescaped(line, "=", [&](std::size_t i) {
            eq = i;
            return false;
        });
        if (eq == std::string_view::npos) {
            fail("not 'name = text'");
            continue;
        }
        std::string_view rawName = trim(line.substr(0, eq), " \t");
        std::string_view value = trim(line.substr(eq + 1), " \t");
        Line l;
        l.line = lineNo;
        if (rawName.ends_with(']')) {
            // (the last two unescaped brackets: '[' then the name's last character, ']')
            std::size_t prev = std::string_view::npos, last = std::string_view::npos;
            eachUnescaped(rawName, "[]", [&](std::size_t i) {
                prev = last;
                last = i;
                return true;
            });
            if (prev != std::string_view::npos && last == rawName.size() - 1 && rawName[prev] == '[') {
                l.part = unescape(rawName.substr(prev + 1, last - prev - 1));
                l.hasPart = true;
                rawName = trim(rawName.substr(0, prev), " \t");
            }
        }
        const std::string name = unescape(rawName);
        if (name.empty()) {
            fail("no name before '='");
            continue;
        }
        // Tags: the last words, "@" and small letters, each after a space or tab.
        std::string bad;
        for (;;) {
            std::size_t j = value.size();
            while (j > 0 && tagChar(value[j - 1])) --j;
            if (j == value.size() || j == 0 || value[j - 1] != '@' || (j >= 2 && value[j - 2] != ' ' && value[j - 2] != '\t')) {
                break;
            }
            const std::string_view tag = value.substr(j);
            const std::uint8_t bit = tagNamed(tag);
            if (bit & allowed) {
                l.tags |= bit;
            } else {
                bad = "@" + std::string(tag) + (bad.empty() ? "" : ", " + bad);
            }
            value = trim(value.substr(0, j - 1), " \t");
        }
        if (!bad.empty()) {
            fail("unknown tag" + std::string(bad.find(',') != std::string::npos ? "s " : " ") + bad);
        }
        l.key = section.empty() ? name : section + separator + name;
        l.text = unescape(value);
        out.push_back(std::move(l));
    }
    return out;
}

std::string escapeText(std::string_view text)
{
    std::string out;
    out.reserve(text.size() + 8);
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (ch == '\\') out += "\\\\";
        else if (ch == '\n') out += "\\n";
        else if (ch == '\t') out += "\\t";
        else if (ch == ' ' && (i == 0 || i + 1 == text.size())) out += "\\s";
        else out += ch;
    }
    // A last word that would read as a tag: its @ escaped.
    std::size_t j = out.size();
    while (j > 0 && tagChar(out[j - 1])) --j;
    if (j < out.size() && j > 0 && out[j - 1] == '@' && (j == 1 || out[j - 2] == ' ' || out[j - 2] == '\t')) {
        out.insert(j - 1, 1, '\\');
    }
    return out;
}

} // namespace nox::strings::langfile
