// NoX Core's own text in the player's language: the slots, the language files, the choice.
#include "noxcore/strings/l10n.hpp"

#include "noxcore/strings/lang_file.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <deque>
#include <fstream>
#include <mutex>
#include <sstream>

namespace nox::l10n {

namespace {

struct Store {
    std::mutex mutex;
    std::deque<Slot> slots; // (a deque: a slot never moves, call sites keep references)
    std::unordered_map<std::string_view, Slot*> byId;
    std::unordered_map<std::string_view, const Slot*> keyCache; // tr(Key)'s, by id
    std::string language = "en";
    Catalog catalog;
    std::atomic<std::uint64_t> revision{0};
};

Store& store()
{
    static Store s;
    return s;
}

std::string imguiLabel(const std::string& text, const std::string& en)
{
    // The English as the id: what follows "###" is all Dear ImGui hashes. An English label with its
    // own "###" id keeps it (the translation must carry the same: the checks see to it).
    if (text == en || en.find("###") != std::string::npos) {
        return text;
    }
    return text + "###" + en;
}

/// Whether a translation may stand for `s`: the printf directives of each of its texts are the
/// English's (a plural's [other] form's), so a call site that formats it can't be misled.
bool sameDirectives(const Slot& s, const Entry& e)
{
    const std::vector<std::string> want = printfDirectives(s.plural ? s.enOther : s.en);
    if (!s.plural) {
        return printfDirectives(e.text) == want;
    }
    return std::all_of(e.forms.begin(), e.forms.end(), [&](const std::string& f) { return f.empty() || printfDirectives(f) == want; });
}

/// Shows `s` in the language in use (store's catalog; its lock held).
void apply(Store& st, Slot& s, std::size_t* applied, std::size_t* mismatched)
{
    s.translated = false;
    s.text = s.en;
    if (s.plural) {
        s.forms = {};
        s.forms[static_cast<std::size_t>(PluralForm::One)] = s.en;
        s.forms[static_cast<std::size_t>(PluralForm::Other)] = s.enOther;
    }
    if (st.language != "en") {
        if (const auto it = st.catalog.entries.find(s.id); it != st.catalog.entries.end()) {
            const Entry& e = it->second;
            if (e.stale) {
                // (the English changed since it was translated: the English shown)
            } else if (e.plural != s.plural) {
                // (a plural given as one text, or one text as forms: the English shown)
            } else if (!sameDirectives(s, e)) {
                if (mismatched) ++*mismatched;
            } else {
                if (s.plural) {
                    // A form the file lacks: its [other], else the English.
                    const std::string& other = e.forms[static_cast<std::size_t>(PluralForm::Other)];
                    for (std::size_t i = 0; i < kPluralForms; ++i) {
                        if (!e.forms[i].empty()) {
                            s.forms[i] = e.forms[i];
                        } else if (!other.empty()) {
                            s.forms[i] = other;
                        }
                    }
                    s.text = s.forms[static_cast<std::size_t>(PluralForm::Other)];
                    s.translated = true;
                } else if (!e.text.empty()) {
                    s.text = e.text;
                    s.translated = true;
                }
                if (s.translated && applied) ++*applied;
            }
        }
    }
    s.imgui = imguiLabel(s.text, s.en);
}

Slot& make(std::string_view id, std::string_view en, std::string_view other, bool plural)
{
    Store& st = store();
    std::lock_guard lock(st.mutex);
    if (const auto it = st.byId.find(id); it != st.byId.end()) {
        return *it->second;
    }
    Slot& s = st.slots.emplace_back();
    s.id = std::string(id);
    s.en = std::string(en);
    s.plural = plural;
    s.enOther = plural ? std::string(other) : std::string();
    apply(st, s, nullptr, nullptr);
    st.byId.emplace(s.id, &s);
    return s;
}

bool validKey(std::string_view k)
{
    if (k.empty()) return false;
    for (const char c : k) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.')) return false;
    }
    return k.front() != '.' && k.back() != '.';
}

std::optional<PluralForm> formNamed(std::string_view n)
{
    if (n == "one") return PluralForm::One;
    if (n == "few") return PluralForm::Few;
    if (n == "many") return PluralForm::Many;
    if (n == "other") return PluralForm::Other;
    return std::nullopt;
}

bool placeholderChar(char c, bool first)
{
    return (c >= 'a' && c <= 'z') || c == '_' || (!first && c >= '0' && c <= '9');
}

/// The length of a {name} placeholder at s[i] ('{'), or 0.
std::size_t placeholderAt(std::string_view s, std::size_t i)
{
    std::size_t j = i + 1;
    while (j < s.size() && placeholderChar(s[j], j == i + 1)) ++j;
    return j > i + 1 && j < s.size() && s[j] == '}' ? j - i + 1 : 0;
}

} // namespace

const Slot& slot(std::string_view id, std::string_view en)
{
    return make(id, en, {}, false);
}

const Slot& pluralSlot(std::string_view id, std::string_view one, std::string_view other)
{
    return make(id, one, other, true);
}

const std::string& tr(const Key& key)
{
    return slot(key.id, key.en).text;
}

const char* trImGui(const Key& key)
{
    return slot(key.id, key.en).imgui.c_str();
}

const Slot& slotOf(const PluralKey& key)
{
    return pluralSlot(key.id, key.one, key.other);
}

PluralForm pluralForm(std::string_view lang, long long n)
{
    const long long a = n < 0 ? -n : n;
    const long long m10 = a % 10, m100 = a % 100;
    if (lang == "ru" || lang == "uk" || lang == "be") {
        if (m10 == 1 && m100 != 11) return PluralForm::One;
        if (m10 >= 2 && m10 <= 4 && (m100 < 12 || m100 > 14)) return PluralForm::Few;
        return PluralForm::Many;
    }
    if (lang == "pl") {
        if (a == 1) return PluralForm::One;
        if (m10 >= 2 && m10 <= 4 && (m100 < 12 || m100 > 14)) return PluralForm::Few;
        return PluralForm::Many;
    }
    if (lang == "cs" || lang == "sk") {
        if (a == 1) return PluralForm::One;
        if (a >= 2 && a <= 4) return PluralForm::Few;
        return PluralForm::Other;
    }
    if (lang == "fr") {
        return a == 0 || a == 1 ? PluralForm::One : PluralForm::Other;
    }
    if (lang == "ja" || lang == "ko" || lang == "zh") {
        return PluralForm::Other;
    }
    return a == 1 ? PluralForm::One : PluralForm::Other;
}

const std::string& plural(const Slot& s, long long n)
{
    if (!s.plural) {
        return s.text;
    }
    const auto f = static_cast<std::size_t>(pluralForm(store().language, n));
    if (!s.forms[f].empty()) {
        return s.forms[f];
    }
    // (A form an English or partial plural doesn't have: few and many fall to other.)
    return s.forms[static_cast<std::size_t>(PluralForm::Other)];
}

std::string format(std::string_view pattern, std::initializer_list<Arg> args)
{
    return format(pattern, std::span<const Arg>(args.begin(), args.size()));
}

std::string format(std::string_view pattern, std::span<const Arg> args)
{
    std::string out;
    out.reserve(pattern.size() + 16);
    for (std::size_t i = 0; i < pattern.size();) {
        if (pattern[i] == '{') {
            if (const std::size_t n = placeholderAt(pattern, i)) {
                const std::string_view name = pattern.substr(i + 1, n - 2);
                const Arg* found = nullptr;
                for (const Arg& a : args) {
                    if (a.name == name) {
                        found = &a;
                        break;
                    }
                }
                if (found) {
                    out += found->value;
                    i += n;
                    continue;
                }
            }
        }
        out += pattern[i++];
    }
    return out;
}

namespace {

/// The ']' closing the '[' at p[open] (groups nest), or npos.
std::size_t groupEnd(std::string_view p, std::size_t open)
{
    int depth = 0;
    for (std::size_t i = open; i < p.size(); ++i) {
        if (p[i] == '[') {
            ++depth;
        } else if (p[i] == ']' && --depth == 0) {
            return i;
        }
    }
    return std::string_view::npos;
}

/// p's text from `i` to `end` onto `out` (formatParts'), its groups kept or dropped; whether a
/// {name} in it (its kept groups' included) had a value.
bool appendParts(std::string_view p, std::size_t i, std::size_t end, std::span<const Arg> args, std::string& out)
{
    bool any = false;
    while (i < end) {
        if (p[i] == '[') {
            if (const std::size_t close = groupEnd(p, i); close != std::string_view::npos && close < end) {
                const std::size_t before = out.size();
                if (appendParts(p, i + 1, close, args, out)) {
                    any = true;
                } else {
                    out.resize(before); // (a group with nothing in it: gone, its words with it)
                }
                i = close + 1;
                continue;
            }
        } else if (p[i] == '{') {
            if (const std::size_t n = placeholderAt(p, i)) {
                const std::string_view name = p.substr(i + 1, n - 2);
                const auto a = std::find_if(args.begin(), args.end(), [&](const Arg& x) { return x.name == name; });
                if (a != args.end()) {
                    out += a->value;
                    any = any || !a->value.empty();
                    i += n;
                    continue;
                }
            }
        }
        out += p[i++];
    }
    return any;
}

} // namespace

std::string formatParts(std::string_view pattern, std::initializer_list<Arg> args)
{
    std::string out;
    out.reserve(pattern.size() + 32);
    appendParts(pattern, 0, pattern.size(), std::span<const Arg>(args.begin(), args.size()), out);
    return out;
}

std::vector<std::string> placeholders(std::string_view text)
{
    std::vector<std::string> out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '{') {
            if (const std::size_t n = placeholderAt(text, i)) {
                out.emplace_back(text.substr(i + 1, n - 2));
                i += n - 1;
            }
        }
    }
    return out;
}

std::vector<std::string> printfDirectives(std::string_view t)
{
    // l10n.py's: %[-+#0]*(\d+|\*)?(\.(\d+|\*))?(hh|h|ll|l|z|j|t|L|I64)?[diouxXeEfgGcspn%]
    std::vector<std::string> out;
    const auto digit = [&](std::size_t i) { return i < t.size() && t[i] >= '0' && t[i] <= '9'; };
    for (std::size_t i = 0; i < t.size(); ++i) {
        if (t[i] != '%') continue;
        std::size_t j = i + 1;
        while (j < t.size() && (t[j] == '-' || t[j] == '+' || t[j] == '#' || t[j] == '0')) ++j;
        if (j < t.size() && t[j] == '*') ++j;
        else while (digit(j)) ++j;
        if (j < t.size() && t[j] == '.' && (digit(j + 1) || (j + 1 < t.size() && t[j + 1] == '*'))) {
            ++j;
            if (t[j] == '*') ++j;
            else while (digit(j)) ++j;
        }
        const std::string_view rest = t.substr(j);
        if (rest.starts_with("hh") || rest.starts_with("ll")) j += 2;
        else if (rest.starts_with("I64")) j += 3;
        else if (!rest.empty() && std::string_view("hlzjtL").find(rest.front()) != std::string_view::npos) j += 1;
        if (j < t.size() && std::string_view("diouxXeEfgGcspn%").find(t[j]) != std::string_view::npos) {
            out.emplace_back(t.substr(i, j + 1 - i));
            i = j;
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

Catalog parseCatalog(std::string_view text)
{
    Catalog c;
    for (strings::langfile::Line& l : strings::langfile::parse(text, '.', strings::langfile::kOk | strings::langfile::kStale, c.errors)) {
        const auto fail = [&](const std::string& why) { c.errors.push_back(std::to_string(l.line) + ": " + why); };
        std::optional<PluralForm> form;
        if (l.hasPart) {
            form = formNamed(l.part);
            if (!form) {
                fail("unknown plural form [" + l.part + "]");
                continue;
            }
        }
        if (!validKey(l.key)) {
            fail("bad key \"" + l.key + "\"");
            continue;
        }
        Entry& e = c.entries[l.key];
        if (e.line == 0) {
            e.line = l.line;
        }
        // (an entry's tags are its lines' together)
        e.reviewed = e.reviewed || (l.tags & strings::langfile::kOk) != 0;
        e.stale = e.stale || (l.tags & strings::langfile::kStale) != 0;
        if (form) {
            e.plural = true;
            e.forms[static_cast<std::size_t>(*form)] = std::move(l.text);
        } else {
            e.text = std::move(l.text);
        }
    }
    return c;
}

std::string escapeText(std::string_view text)
{
    return strings::langfile::escapeText(text);
}

LoadReport setLanguage(std::string_view code, Catalog catalog)
{
    const auto start = std::chrono::steady_clock::now();
    LoadReport r;
    r.language = std::string(code);
    r.loaded = true;
    r.entries = catalog.entries.size();
    r.errors = catalog.errors;
    r.stale = static_cast<std::size_t>(std::count_if(catalog.entries.begin(), catalog.entries.end(), [](const auto& e) { return e.second.stale; }));
    Store& st = store();
    {
        std::lock_guard lock(st.mutex);
        st.language = std::string(code);
        st.catalog = std::move(catalog);
        for (Slot& s : st.slots) {
            apply(st, s, &r.applied, &r.mismatched);
        }
        ++st.revision;
    }
    r.milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return r;
}

LoadReport setLanguage(std::string_view code, const std::filesystem::path& dir)
{
    const auto start = std::chrono::steady_clock::now();
    if (code.empty() || code == "en") {
        LoadReport r = setLanguage("en", Catalog{});
        r.loaded = false;
        return r;
    }
    const std::filesystem::path file = dir / (std::string(code) + ".txt");
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        LoadReport r = setLanguage("en", Catalog{});
        r.language = std::string(code);
        r.file = file;
        r.loaded = false;
        r.errors.push_back("not found");
        return r;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    const std::string text = buf.str();
    LoadReport r = setLanguage(code, parseCatalog(text));
    r.file = file;
    r.milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return r;
}

std::string_view language()
{
    return store().language;
}

std::uint64_t languageRevision()
{
    return store().revision.load();
}

std::vector<std::string> availableLanguages(const std::filesystem::path& dir)
{
    std::vector<std::string> out{"en"};
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (!e.is_regular_file(ec) || e.path().extension() != ".txt") continue;
        const std::string stem = e.path().stem().string();
        const bool code = (stem.size() == 2 || stem.size() == 3) &&
                          std::all_of(stem.begin(), stem.end(), [](char c) { return c >= 'a' && c <= 'z'; });
        if (code && stem != "en") out.push_back(stem);
    }
    std::sort(out.begin() + 1, out.end());
    return out;
}

std::string_view languageName(std::string_view code)
{
    static constexpr std::pair<std::string_view, std::string_view> kNames[] = {
        {"en", "English"},  {"de", "Deutsch"},  {"fr", "Fran\xC3\xA7" "ais"}, {"it", "Italiano"},
        {"es", "Espa\xC3\xB1ol"}, {"pl", "Polski"}, {"cs", "\xC4\x8C" "e\xC5\xA1tina"},
        {"ru", "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9"}, {"ja", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E"},
        {"ko", "\xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4"}, {"zh", "\xE7\xAE\x80\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87"}};
    for (const auto& [c, n] : kNames) {
        if (c == code) return n;
    }
    return code;
}

std::string languageOfLocale(std::string_view locale)
{
    std::string out;
    for (const char c : locale) {
        if (!std::isalpha(static_cast<unsigned char>(c))) break;
        out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out.size() >= 2 && out.size() <= 3 ? out : std::string();
}

bool traditionalChinese(std::string_view locale)
{
    std::string l;
    for (const char c : locale) {
        l += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (!l.starts_with("zh") || (l.size() > 2 && std::isalpha(static_cast<unsigned char>(l[2])))) {
        return false;
    }
    // Its other parts: the script (Hant) or a region that writes Traditional characters.
    for (std::size_t at = 2; at < l.size();) {
        const std::size_t end = l.find_first_of("-_.@", at + 1);
        const std::string_view part = std::string_view(l).substr(at + 1, end == std::string::npos ? std::string::npos : end - at - 1);
        if (part == "hant" || part == "tw" || part == "hk" || part == "mo") {
            return true;
        }
        if (part == "hans") {
            return false;
        }
        at = end == std::string::npos ? l.size() : end;
    }
    return false;
}

LanguageChoice chooseLanguage(std::string_view configured, std::string_view csfLanguage,
                              std::span<const std::string> systemLanguages, std::span<const std::string> available)
{
    const auto have = [&](std::string_view c) {
        return std::find(available.begin(), available.end(), c) != available.end();
    };
    LanguageChoice ch;
    const std::string cfg = languageOfLocale(configured);
    if (!cfg.empty() && cfg != "auto") {
        if (have(cfg)) {
            ch.code = cfg;
            ch.reason = "noxcore.cfg's Language";
            return ch;
        }
        ch.reason = "noxcore.cfg's Language = " + cfg + " has no lang file; ";
    }
    if (!csfLanguage.empty() && csfLanguage != "en") {
        if (have(csfLanguage)) {
            ch.code = std::string(csfLanguage);
            ch.reason += "nox.csf's language";
            return ch;
        }
        ch.reason += "nox.csf reads as " + std::string(csfLanguage) + ", no lang file; ";
    }
    for (const std::string& s : systemLanguages) {
        const std::string l = languageOfLocale(s);
        if (l.empty()) continue;
        if (l == "zh" && traditionalChinese(s)) continue; // (zh.txt is Simplified: not chosen for them)
        if (l == "en" || have(l)) {
            ch.code = l;
            ch.reason += "the system's language";
            return ch;
        }
    }
    ch.code = "en";
    ch.reason += "English (nothing else asked for)";
    return ch;
}

} // namespace nox::l10n
