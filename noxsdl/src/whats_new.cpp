// What's New's file and its rules (whats_new.hpp).
#include "whats_new.hpp"

#include "noxcore/update/update.hpp"
#include "noxcore/util/text.hpp"

#include <utility>

namespace noxsdl::whatsnew {

namespace {

/// The text's lines, a UTF-8 byte order mark off its start and each line's '\r' off its end.
std::vector<std::string_view> linesOf(std::string_view text)
{
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    std::vector<std::string_view> out;
    while (!text.empty()) {
        const auto end = text.find('\n');
        std::string_view line = text.substr(0, end);
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        out.push_back(line);
        if (end == std::string_view::npos) {
            break;
        }
        text.remove_prefix(end + 1);
    }
    return out;
}

/// "key = value": the key (lower case) and the value, trimmed; none without an '='.
std::optional<std::pair<std::string, std::string_view>> keyValue(std::string_view line)
{
    const auto eq = line.find('=');
    if (eq == std::string_view::npos) {
        return std::nullopt;
    }
    return std::pair{nox::util::lowered(nox::util::trim(line.substr(0, eq))), nox::util::trim(line.substr(eq + 1))};
}

} // namespace

std::optional<Notes> parse(std::string_view text)
{
    if (text.size() > kMostBytes) {
        return std::nullopt;
    }
    Notes notes;
    Section* section = nullptr;
    for (std::string_view line : linesOf(text)) {
        line = nox::util::trim(line);
        if (line.empty() || line.front() == '#') {
            continue;
        }
        if (line.front() == '[') {
            const auto close = line.find(']');
            const std::string code = close == std::string_view::npos ? std::string() : nox::util::lowered(nox::util::trim(line.substr(1, close - 1)));
            section = code.empty() ? nullptr : &notes.sections[code]; // (a broken heading: its lines passed over)
            continue;
        }
        if (line.starts_with("- ") || line == "-") {
            const std::string_view point = nox::util::trim(line.substr(1));
            if (section && !point.empty() && section->points.size() < kMostPoints) {
                section->points.emplace_back(point);
            }
            continue;
        }
        if (const auto kv = keyValue(line)) {
            if (!section && kv->first == "build") {
                notes.build = kv->second;
            } else if (section && kv->first == "title") {
                section->title = kv->second;
            }
        }
    }
    std::erase_if(notes.sections, [](const auto& s) { return s.second.points.empty(); });
    if (notes.sections.empty()) {
        return std::nullopt;
    }
    return notes;
}

const Section* sectionFor(const Notes& notes, std::string_view language)
{
    if (const auto it = notes.sections.find(nox::util::lowered(language)); it != notes.sections.end()) {
        return &it->second;
    }
    const auto en = notes.sections.find("en");
    return en == notes.sections.end() ? nullptr : &en->second;
}

std::string body(const Section& section)
{
    std::string out;
    if (!section.title.empty()) {
        out = section.title + "\n\n";
    }
    for (std::size_t i = 0; i < section.points.size(); ++i) {
        if (i > 0) {
            out += "\n\n";
        }
        out += "\xE2\x80\xA2 "; // (U+2022, a bullet)
        out += section.points[i];
    }
    return out;
}

std::string buildOf(std::string_view updateLocation)
{
    for (std::string_view line : linesOf(updateLocation)) {
        line = nox::util::trim(line);
        if (line.empty() || line.front() == '#') {
            continue;
        }
        if (const auto kv = keyValue(line); kv && kv->first == "package") {
            const auto v = nox::update::versionOf(kv->second);
            return v ? nox::update::versionText(*v) : std::string();
        }
    }
    return {};
}

Action decide(std::string_view build, bool settingsExisted, std::string_view seen)
{
    if (build.empty()) {
        return Action::None; // (a build from source: no package, nothing to say)
    }
    if (!settingsExisted) {
        return Action::Remember; // (a new install: nothing has changed for this player)
    }
    return seen == build ? Action::None : Action::Show;
}

std::string withSetting(std::string_view cfgText, std::string_view name, std::string_view value)
{
    std::string out;
    for (const std::string_view line : linesOf(cfgText)) {
        if (const auto eq = line.find('='); eq != std::string_view::npos && nox::util::trim(line.substr(0, eq)) == name) {
            continue;
        }
        out += line;
        out += '\n';
    }
    out += name;
    out += " = ";
    out += value;
    out += '\n';
    return out;
}

} // namespace noxsdl::whatsnew
