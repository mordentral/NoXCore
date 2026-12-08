// (noxcpp) The fallback texts for labels a csf lacks (csf_fallback.hpp).
#include "noxcore/strings/csf_fallback.hpp"

#include <cctype>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>

namespace nox::strings {

namespace {

std::string_view trimmed(std::string_view s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

/// The file's escapes: \n, \t, \s, \\ (anything else as it is).
std::string unescaped(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char c = s[i + 1];
            if (c == 'n' || c == 't' || c == 's' || c == '\\') {
                out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 's' ? ' ' : '\\';
                ++i;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

/// A csf label: printable ASCII without spaces.
bool validLabel(std::string_view s)
{
    if (s.empty()) return false;
    for (const char c : s) {
        if (c <= ' ' || c > '~') return false;
    }
    return true;
}

} // namespace

std::vector<std::string> csfFormatCodes(std::u16string_view t)
{
    std::vector<std::string> codes;
    const auto digit = [&](std::size_t i) { return i < t.size() && t[i] >= u'0' && t[i] <= u'9'; };
    std::size_t lines = 0, tabs = 0;
    for (std::size_t i = 0; i < t.size(); ++i) {
        lines += t[i] == u'\n';
        tabs += t[i] == u'\t';
        if (t[i] != u'%') continue;
        // %[-+#0]*(width|*)?(.(precision|*))?(hh|h|ll|l|I64)?conversion
        std::size_t j = i + 1;
        while (j < t.size() && (t[j] == u'-' || t[j] == u'+' || t[j] == u'#' || t[j] == u'0')) ++j;
        if (j < t.size() && t[j] == u'*') ++j;
        else while (digit(j)) ++j;
        if (j < t.size() && t[j] == u'.' && (digit(j + 1) || (j + 1 < t.size() && t[j + 1] == u'*'))) {
            ++j;
            if (t[j] == u'*') ++j;
            else while (digit(j)) ++j;
        }
        const std::u16string_view rest = t.substr(j);
        if (rest.starts_with(u"hh") || rest.starts_with(u"ll")) j += 2;
        else if (rest.starts_with(u"I64")) j += 3;
        else if (rest.starts_with(u"h") || rest.starts_with(u"l")) j += 1;
        if (j < t.size() && std::u16string_view(u"diouxXeEfgGcCsSp%").find(t[j]) != std::u16string_view::npos) {
            codes.push_back(toUtf8(t.substr(i, j + 1 - i)));
            i = j;
        }
    }
    codes.insert(codes.end(), lines, "\\n");
    codes.insert(codes.end(), tabs, "\\t");
    return codes;
}

CsfFallback parseCsfFallback(std::string_view text)
{
    CsfFallback f;
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    // Each label's texts by index until the end, then in order.
    std::unordered_map<std::string, std::map<int, std::u16string>, util::NoCaseHash, util::NoCaseEqual> texts;
    std::unordered_map<std::string, std::string, util::NoCaseHash, util::NoCaseEqual> labels;
    std::optional<std::vector<std::string>> pending; // the last #@ line's codes, for the entry after it
    int lineNo = 0;
    while (!text.empty()) {
        const std::size_t nl = text.find('\n');
        std::string_view line = trimmed(text.substr(0, nl));
        text = nl == std::string_view::npos ? std::string_view() : text.substr(nl + 1);
        ++lineNo;
        if (line.empty()) {
            continue;
        }
        if (line.starts_with("#@")) {
            // "#@ <hash> [flags]: <codes>"
            const std::size_t colon = line.find(':');
            if (colon == std::string_view::npos) {
                f.errors.push_back(std::to_string(lineNo) + ": a \"#@\" line without ':'");
                pending.reset();
                continue;
            }
            std::vector<std::string> codes;
            std::string_view rest = line.substr(colon + 1);
            while (!(rest = trimmed(rest)).empty()) {
                const std::size_t sp = rest.find_first_of(" \t");
                codes.emplace_back(rest.substr(0, sp));
                rest = sp == std::string_view::npos ? std::string_view() : rest.substr(sp);
            }
            pending = std::move(codes);
            continue;
        }
        if (line.front() == '#') {
            continue;
        }
        const std::size_t eq = line.find(" =");
        if (eq == std::string_view::npos) {
            f.errors.push_back(std::to_string(lineNo) + ": not \"label = text\"");
            continue;
        }
        std::string_view label = trimmed(line.substr(0, eq));
        int index = 0;
        if (const std::size_t br = label.rfind('['); br != std::string_view::npos && label.back() == ']' && br + 2 < label.size()) {
            const std::string_view digits = label.substr(br + 1, label.size() - br - 2);
            int n = 0;
            bool ok = digits.size() <= 4;
            for (const char c : digits) {
                ok = ok && c >= '0' && c <= '9';
                n = n * 10 + (c - '0');
            }
            if (ok) {
                index = n;
                label = label.substr(0, br);
            }
        }
        if (!validLabel(label)) {
            f.errors.push_back(std::to_string(lineNo) + ": bad label \"" + std::string(label) + "\"");
            continue;
        }
        const std::string key(label);
        auto it = texts.find(key);
        if (it == texts.end()) {
            if (!pending) {
                f.errors.push_back(std::to_string(lineNo) + ": " + key + " has no \"#@\" line before it");
                continue;
            }
            it = texts.emplace(key, std::map<int, std::u16string>{}).first;
            labels.emplace(key, key);
            f.codes.emplace(key, std::move(*pending));
            pending.reset();
        }
        if (!it->second.emplace(index, collapseWhitespace(fromUtf8(unescaped(trimmed(line.substr(eq + 2)))))).second) {
            f.errors.push_back(std::to_string(lineNo) + ": " + key + "[" + std::to_string(index) + "] given twice");
        }
    }
    f.entries.reserve(texts.size());
    for (auto& [key, byIndex] : texts) {
        StringEntry e;
        e.label = labels[key];
        for (auto& [i, t] : byIndex) {
            e.variants.push_back(StringVariant{std::move(t), {}});
        }
        f.entries.emplace(key, std::move(e));
    }
    return f;
}

CsfFallbackRule csfFallbackRule(std::string_view language, bool csfInLanguage)
{
    // (No csf is ever Chinese: whatever the guess said, never kept.)
    return language != "zh" && csfInLanguage ? CsfFallbackRule::Fill : CsfFallbackRule::Replace;
}

void parseWordForms(std::string_view text, CsfFallback& into)
{
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    int lineNo = 0;
    const auto fail = [&](const std::string& why) { into.formErrors.push_back(std::to_string(lineNo) + ": " + why); };
    while (!text.empty()) {
        const std::size_t nl = text.find('\n');
        const std::string_view line = trimmed(text.substr(0, nl));
        text = nl == std::string_view::npos ? std::string_view() : text.substr(nl + 1);
        ++lineNo;
        if (line.empty() || line.front() == '#') {
            continue;
        }
        // "<gender|form> <label> = <value>"
        const std::size_t sp = line.find_first_of(" \t");
        const std::size_t eq = line.find('=');
        if (sp == std::string_view::npos || eq == std::string_view::npos || eq < sp) {
            fail("not \"gender <label> = <g>\" or \"form <label> = <f> | <n> | <pl>\"");
            continue;
        }
        const std::string_view kind = line.substr(0, sp);
        const std::string_view label = trimmed(line.substr(sp, eq - sp));
        const std::string_view value = trimmed(line.substr(eq + 1));
        if (!validLabel(label)) {
            fail("bad label \"" + std::string(label) + "\"");
            continue;
        }
        const std::string key(label);
        if (kind == "gender") {
            Gender g{};
            if (value == "m") g = Gender::Masculine;
            else if (value == "f") g = Gender::Feminine;
            else if (value == "n") g = Gender::Neuter;
            else if (value == "pl") g = Gender::Plural;
            else {
                fail(key + ": gender \"" + std::string(value) + "\" (m, f, n or pl)");
                continue;
            }
            if (into.genders.contains(key)) {
                fail(key + ": gender given twice");
                continue;
            }
            if (g != Gender::Masculine) {
                into.genders.emplace(key, g);
            }
        } else if (kind == "form") {
            std::array<std::u16string, 3> forms;
            std::size_t n = 0;
            std::string_view rest = value;
            bool ok = true;
            while (ok) {
                const std::size_t bar = rest.find('|');
                const std::string_view one = trimmed(rest.substr(0, bar));
                ok = n < forms.size() && !one.empty();
                if (ok) {
                    forms[n++] = fromUtf8(one);
                }
                if (bar == std::string_view::npos) {
                    break;
                }
                rest = rest.substr(bar + 1);
            }
            if (!ok || n != forms.size()) {
                fail(key + ": not three forms (feminine | neuter | plural)");
                continue;
            }
            if (!into.forms.emplace(key, std::move(forms)).second) {
                fail(key + ": forms given twice");
            }
        } else {
            fail("\"" + std::string(kind) + "\": not gender or form");
        }
    }
}

std::filesystem::path csfFallbackPath(const std::filesystem::path& dir, std::string_view language)
{
    return dir / ("csf_" + std::string(language) + ".txt");
}

std::filesystem::path wordFormsPath(const std::filesystem::path& dir, std::string_view language)
{
    return dir / ("forms_" + std::string(language) + ".txt");
}

std::shared_ptr<const CsfFallback> loadCsfFallback(const std::filesystem::path& dir, std::string_view language)
{
    if (language.empty() || language == "en") {
        return nullptr;
    }
    std::ifstream in(csfFallbackPath(dir, language), std::ios::binary);
    if (!in) {
        return nullptr;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    auto f = std::make_shared<CsfFallback>(parseCsfFallback(buf.str()));
    f->language = std::string(language);
    if (std::ifstream forms(wordFormsPath(dir, language), std::ios::binary); forms) {
        std::ostringstream formsText;
        formsText << forms.rdbuf();
        parseWordForms(formsText.str(), *f);
    }
    return f;
}

} // namespace nox::strings
