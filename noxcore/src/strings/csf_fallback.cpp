// (noxcpp) The fallback texts for labels a csf lacks (csf_fallback.hpp).
#include "noxcore/strings/csf_fallback.hpp"

#include "noxcore/strings/lang_file.hpp"

#include <algorithm>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>

namespace nox::strings {

namespace {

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

bool sameFormatCodes(std::u16string_view a, std::u16string_view b)
{
    std::vector<std::string> x = csfFormatCodes(a), y = csfFormatCodes(b);
    const auto notCode = [](const std::string& c) { return c.empty() || c.front() != '%'; };
    std::erase_if(x, notCode);
    std::erase_if(y, notCode);
    return x == y;
}

CsfFallback parseCsfFallback(std::string_view text)
{
    namespace lf = langfile;
    CsfFallback f;
    // Each label's lines gathered (its texts by number, its forms, its tags), then the entries.
    struct Gathered {
        std::string label; ///< as first written
        std::map<int, std::u16string> texts;
        std::array<std::u16string, 3> forms;
        unsigned formsGiven = 0; ///< bit per form
        std::uint8_t tags = 0;
        int line = 0;
    };
    std::unordered_map<std::string, Gathered, util::NoCaseHash, util::NoCaseEqual> labels;
    std::vector<std::string> order; // (first seen first: the errors' order)
    for (lf::Line& l : lf::parse(text, ':', lf::kOk | lf::kStale | lf::kGenderTags, f.errors)) {
        const auto fail = [&](const std::string& why) { f.errors.push_back(std::to_string(l.line) + ": " + why); };
        if (!validLabel(l.key)) {
            fail("bad label \"" + l.key + "\"");
            continue;
        }
        int form = -1;
        int index = 0;
        if (l.hasPart) {
            if (l.part == "f") form = 0;
            else if (l.part == "n") form = 1;
            else if (l.part == "pl") form = 2;
            else if (!l.part.empty() && l.part.size() <= 4 &&
                     std::all_of(l.part.begin(), l.part.end(), [](char c) { return c >= '0' && c <= '9'; })) {
                index = std::stoi(l.part);
            } else {
                fail(l.key + "[" + l.part + "]: not a text's number or f, n, pl");
                continue;
            }
        }
        auto [it, added] = labels.try_emplace(l.key);
        Gathered& g = it->second;
        if (added) {
            g.label = l.key;
            g.line = l.line;
            order.push_back(l.key);
        }
        const std::uint8_t gender = l.tags & lf::kGenderTags;
        if ((gender & (gender - 1)) != 0 || (gender && (g.tags & lf::kGenderTags) && (g.tags & lf::kGenderTags) != gender)) {
            fail(l.key + ": two genders");
        }
        g.tags |= l.tags;
        if (form >= 0) {
            if (g.formsGiven & (1u << form)) {
                fail(l.key + "[" + l.part + "] given twice");
            } else if (l.text.empty()) {
                fail(l.key + "[" + l.part + "]: empty");
            } else {
                g.forms[static_cast<std::size_t>(form)] = fromUtf8(l.text);
                g.formsGiven |= 1u << form;
            }
        } else if (!g.texts.emplace(index, collapseWhitespace(fromUtf8(l.text))).second) {
            fail(l.key + "[" + std::to_string(index) + "] given twice");
        }
    }
    f.entries.reserve(labels.size());
    for (const std::string& key : order) {
        Gathered& g = labels.at(key);
        if (g.tags & lf::kStale) {
            ++f.stale; // (its English changed since: not used)
            continue;
        }
        if (g.texts.empty()) {
            f.errors.push_back(std::to_string(g.line) + ": " + g.label + ": no text");
            continue;
        }
        StringEntry e;
        e.label = g.label;
        for (auto& [i, t] : g.texts) {
            e.variants.push_back(StringVariant{std::move(t), {}});
        }
        f.entries.emplace(g.label, std::move(e));
        // (masculine, the default, isn't kept; nor two genders, an error)
        const std::uint8_t gender = g.tags & lf::kGenderTags;
        if (gender == lf::kFeminine) f.genders.emplace(g.label, Gender::Feminine);
        else if (gender == lf::kNeuter) f.genders.emplace(g.label, Gender::Neuter);
        else if (gender == lf::kPlural) f.genders.emplace(g.label, Gender::Plural);
        if (g.formsGiven == 7u) {
            f.forms.emplace(g.label, std::move(g.forms));
        } else if (g.formsGiven != 0) {
            f.errors.push_back(std::to_string(g.line) + ": " + g.label + ": not three forms (feminine [f], neuter [n], plural [pl])");
        }
    }
    return f;
}

CsfFallbackRule csfFallbackRule(std::string_view language, bool csfInLanguage)
{
    // (No csf is ever Chinese: whatever the guess said, never kept.)
    return language != "zh" && csfInLanguage ? CsfFallbackRule::Fill : CsfFallbackRule::Replace;
}

std::filesystem::path csfFallbackPath(const std::filesystem::path& dir, std::string_view language)
{
    return dir / ("csf_" + std::string(language) + ".txt");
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
    return f;
}

} // namespace nox::strings
