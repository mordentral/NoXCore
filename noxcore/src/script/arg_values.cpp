// The builtins' string parameters' value sets (arg_values.hpp).
#include "noxcore/script/arg_values.hpp"

#include "noxcore/audio/sound_names.hpp"
#include "noxcore/mapedit/content.hpp"
#include "noxcore/script/builtins.hpp"
#include "noxcore/script/opcodes.hpp"
#include "noxcore/server/enchant.hpp"
#include "noxcore/server/script_names.hpp"
#include "noxcore/server/sound.hpp"
#include "noxcore/server/spells.hpp"
#include "noxcore/strings/l10n.hpp"
#include "noxcore/strings/string_table.hpp"
#include "noxcore/things/spell_ids.hpp"
#include "noxcore/things/thing_db.hpp"
#include "noxcore/util/text.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

namespace nox::script {

namespace {

char lowerChar(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string lowered(std::string_view s)
{
    std::string out(s);
    for (char& c : out) {
        c = lowerChar(c);
    }
    return out;
}

/// A text's first line, its spaces trimmed, cut to `most` bytes at a character's start.
std::string firstLine(std::string_view text, std::size_t most = 90)
{
    const auto nl = text.find('\n');
    std::string_view line = text.substr(0, nl);
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) line.remove_suffix(1);
    std::string out(line);
    if (out.size() > most) {
        out = out.substr(0, util::utf8CutLength(out, most)) + "...";
    } else if (nl != std::string_view::npos) {
        out += " ...";
    }
    return out;
}

/// The string table's text for `label` in UTF-8 (empty when it has none).
std::string tableText(const strings::StringTable* table, std::string_view label)
{
    if (!table || label.empty()) {
        return {};
    }
    const auto t = table->text(label);
    return t ? strings::toUtf8(*t) : std::string();
}

// The registry: each builtin string parameter that takes values from a set. (The string
// parameters left out take free text: the quest variables' names (SetQuestStatus...), which a
// script makes up.)
constexpr ArgParam kParams[] = {
    {"AudioEvent", 0, ValueSetId::Sound},
    {"Print", 0, ValueSetId::TextKey},
    {"PrintToAll", 0, ValueSetId::TextKey},
    {"Chat", 1, ValueSetId::TextKey},
    {"CreateObject", 0, ValueSetId::ThingType},
    {"AwardSpell", 1, ValueSetId::Spell},
    {"GroupAwardSpell", 1, ValueSetId::Spell},
    {"Enchant", 1, ValueSetId::Enchant},
    {"GroupEnchant", 1, ValueSetId::Enchant},
    {"Object", 0, ValueSetId::ObjectName},
    {"HasClass", 1, ValueSetId::ObjectClass},
    {"HasEnchant", 1, ValueSetId::Enchant},
    {"EnchantOff", 1, ValueSetId::Enchant},
    {"Unused5e", 0, ValueSetId::TextKey},
    {"Effect", 0, ValueSetId::Effect},
    {"Waypoint", 0, ValueSetId::WaypointName},
    {"WaypointGroup", 0, ValueSetId::WaypointGroup},
    {"ObjectGroup", 0, ValueSetId::ObjectGroup},
    {"WallGroup", 0, ValueSetId::WallGroup},
    {"ChatTimerSeconds", 1, ValueSetId::TextKey},
    {"ChatTimer", 1, ValueSetId::TextKey},
    {"SetDialog", 1, ValueSetId::DialogType},
    {"StoryPic", 1, ValueSetId::Portrait},
    {"TellStory", 0, ValueSetId::Sound},
    {"TellStory", 1, ValueSetId::TextKey},
    {"CastSpellObjectObject", 0, ValueSetId::Spell},
    {"CastSpellObjectLocation", 0, ValueSetId::Spell},
    {"CastSpellLocationObject", 0, ValueSetId::Spell},
    {"CastSpellLocationLocation", 0, ValueSetId::Spell},
    {"JournalEntry", 1, ValueSetId::JournalEntry},
    {"JournalDelete", 1, ValueSetId::JournalEntry},
    {"JournalEdit", 1, ValueSetId::JournalEntry},
    {"HasSubclass", 1, ValueSetId::Subclass},
    {"TrapSpells", 1, ValueSetId::TrapSpell},
    {"TrapSpells", 2, ValueSetId::TrapSpell},
    {"TrapSpells", 3, ValueSetId::TrapSpell},
    {"SetShopkeeperText", 1, ValueSetId::TextKey},
};

const std::map<std::pair<std::uint32_t, std::size_t>, ValueSetId>& paramIndex()
{
    static const auto index = [] {
        std::map<std::pair<std::uint32_t, std::size_t>, ValueSetId> m;
        for (const ArgParam& p : kParams) {
            if (const auto id = findBuiltin(p.builtin)) {
                m[{*id, p.arg}] = p.set;
            }
        }
        return m;
    }();
    return index;
}

std::string effectNote(server::EffectKind kind)
{
    switch (kind) {
    case server::EffectKind::Point: return NOX_TR("editor.script.args.effect_point", "point at (x1, y1)");
    case server::EffectKind::Ray: return NOX_TR("editor.script.args.effect_ray", "ray from (x1, y1) to (x2, y2)");
    case server::EffectKind::Burst: return NOX_TR("editor.script.args.effect_burst", "burst at (x1, y1); x2 its size");
    case server::EffectKind::Quake: return NOX_TR("editor.script.args.effect_quake", "screen shake round (x1, y1); x2 its strength");
    case server::EffectKind::None: break;
    }
    return {};
}

/// A spell's name as the game shows it (its SPEL title's text), else "".
std::string spellTitle(const ArgValueSources& src, std::uint32_t spell)
{
    if (!src.things || !src.strings) {
        return {};
    }
    const things::SpellDef* def = src.things->findSpell(spell);
    return def ? tableText(src.strings, def->title) : std::string();
}

ValueSet effectSet()
{
    std::vector<ArgValue> values;
    std::vector<std::pair<std::string, std::string>> inert;
    for (const server::ScriptEffect& e : server::scriptEffects()) {
        if (e.kind != server::EffectKind::None) {
            values.push_back({std::string(e.name), effectNote(e.kind), -1});
        } else {
            inert.emplace_back(std::string(e.name), e.op == 0x98 ? NOX_TR("editor.script.args.effect_leftover", "the original sends it from leftover coordinates (OB-055); NoX Core sends nothing")
                                                                 : NOX_TR("editor.script.args.effect_not_sent", "it is in the game's list of effects, but Effect doesn't send it"));
        }
    }
    ValueSet s(ValueSetId::Effect, ValueMatch::NoCase, std::move(values));
    for (auto& [name, why] : inert) {
        s.addInert(std::move(name), std::move(why));
    }
    return s;
}

ValueSet soundSet(const ArgValueSources& src)
{
    std::optional<server::SoundTable> table;
    if (src.things) {
        table.emplace(*src.things);
    }
    std::vector<ArgValue> values;
    for (std::uint32_t id = 1; id < audio::kSoundCount; ++id) {
        const std::string_view name = audio::soundName(id);
        if (name.empty()) {
            continue;
        }
        std::string note;
        if (table) {
            const server::SoundInfo& info = (*table)[id];
            note = info.files <= 0 ? l10n::format(NOX_TR("editor.script.args.sound_silent", "sound {id}, no sound files: plays nothing"), {{"id", id}})
                                   : l10n::format(NOX_TR("editor.script.args.sound_range", "sound {id}, heard to {range} units"), {{"id", id}, {"range", info.range}});
        } else {
            note = l10n::format(NOX_TR("editor.script.args.sound", "sound {id}"), {{"id", id}});
        }
        values.push_back({std::string(name), std::move(note), -1});
    }
    return {ValueSetId::Sound, ValueMatch::NoCase, std::move(values)};
}

ValueSet spellSet(const ArgValueSources& src, bool trap)
{
    std::vector<ArgValue> values;
    for (std::uint32_t id = 1; id < things::kSpellCount; ++id) {
        const std::string_view name = things::spellName(id);
        if (name.empty()) {
            continue;
        }
        values.push_back({std::string(name), spellTitle(src, id), -1});
    }
    if (trap) {
        values.push_back({"NULL", NOX_TR("editor.script.args.empty_slot", "an empty slot"), -1});
    }
    return {trap ? ValueSetId::TrapSpell : ValueSetId::Spell, ValueMatch::Exact, std::move(values)};
}

ValueSet enchantSet(const ArgValueSources& src)
{
    std::vector<ArgValue> values;
    for (int e = 0; e < 32; ++e) {
        std::string note;
        if (const std::uint32_t spell = server::enchantmentSpell(e)) {
            const std::string title = spellTitle(src, spell);
            note = l10n::format(NOX_TR("editor.script.args.enchant_from", "from {spell}"), {{"spell", title.empty() ? std::string(things::spellName(spell)) : title}});
        } else {
            note = NOX_TR("editor.script.args.enchant_no_spell", "no spell gives it");
        }
        values.push_back({std::string(server::kEnchantNames[e]), std::move(note), -1});
    }
    return {ValueSetId::Enchant, ValueMatch::Exact, std::move(values)};
}

ValueSet classSet(const mapedit::ContentCatalog* catalog)
{
    std::vector<ArgValue> values;
    for (int bit = 0; bit < 32; ++bit) {
        std::string note;
        if (catalog) {
            const auto n = std::ranges::count_if(catalog->entries, [&](const mapedit::ContentEntry& e) { return (e.classes >> bit) & 1u; });
            note = l10n::format(NOX_TRP("editor.script.args.class_bit_types", "class bit {bit}, {n} thing type", "class bit {bit}, {n} thing types", n),
                                {{"bit", bit}, {"n", n}});
        } else {
            note = l10n::format(NOX_TR("editor.script.args.class_bit", "class bit {bit}"), {{"bit", bit}});
        }
        values.push_back({std::string(server::kScriptClassNames[bit]), std::move(note), -1});
    }
    return {ValueSetId::ObjectClass, ValueMatch::Exact, std::move(values)};
}

ValueSet subclassSet()
{
    std::vector<ArgValue> values;
    std::set<std::string_view> seen;
    for (const server::ScriptSubclassTable& t : server::scriptSubclassTables()) {
        for (std::size_t bit = 0; bit < t.names.size(); ++bit) {
            if (seen.insert(t.names[bit]).second) { // (HasSubclass takes the first table naming it)
                values.push_back({std::string(t.names[bit]), l10n::format(NOX_TR("editor.script.args.subclass_bit", "{what} subclass, bit {bit}"), {{"what", t.what}, {"bit", bit}}), -1});
            }
        }
    }
    return {ValueSetId::Subclass, ValueMatch::Exact, std::move(values)};
}

ValueSet dialogSet()
{
    std::vector<ArgValue> values;
    for (const server::ScriptDialogType& t : server::scriptDialogTypes()) {
        values.push_back({std::string(t.name), std::string(t.note), -1});
    }
    return {ValueSetId::DialogType, ValueMatch::Exact, std::move(values)};
}

ValueSet thingSet(const things::ThingDb& things, const mapedit::ContentCatalog& catalog)
{
    std::vector<ArgValue> values;
    std::set<std::string_view> seen;
    for (std::size_t i = 0; i < things.things.size(); ++i) {
        const std::string& name = things.things[i].name;
        if (name.empty() || !seen.insert(name).second) {
            continue; // (findThing takes the first of a name)
        }
        const mapedit::ContentEntry* e = i < catalog.entries.size() ? &catalog.entries[i] : nullptr;
        std::string note = e ? (!e->displayName.empty() ? e->displayName : e->folder) : std::string();
        values.push_back({name, std::move(note), static_cast<std::int32_t>(i)});
    }
    return {ValueSetId::ThingType, ValueMatch::Exact, std::move(values)};
}

ValueSet textSet(const strings::StringTable& table, bool journal)
{
    constexpr std::string_view kJournal = "Journal:";
    std::vector<ArgValue> values;
    std::set<std::string> seen; // (lower-cased: the lookup ignores case, the first of a label wins)
    for (const strings::StringEntry& e : table.entries()) {
        std::string_view label = e.label;
        if (journal) {
            if (label.size() <= kJournal.size() || lowered(label.substr(0, kJournal.size())) != lowered(kJournal)) {
                continue;
            }
            label.remove_prefix(kJournal.size());
        }
        if (label.empty() || !seen.insert(lowered(label)).second) {
            continue;
        }
        std::string text = e.variants.empty() ? std::string() : strings::toUtf8(e.variants.front().text);
        std::string note = text.empty() ? NOX_TR("editor.script.args.empty_text", "(empty text)") : firstLine(text);
        if (e.variants.size() > 1) {
            note += "  " + l10n::format(NOX_TR("editor.script.args.variants", "({n} variants)"), {{"n", e.variants.size()}});
        }
        values.push_back({std::string(label), std::move(note), -1});
    }
    return {journal ? ValueSetId::JournalEntry : ValueSetId::TextKey, ValueMatch::NoCase, std::move(values)};
}

ValueSet portraitSet(const things::ThingDb& things)
{
    std::vector<ArgValue> values;
    std::set<std::string_view> seen;
    // (The portraits by the game's naming: "...Pic", or "...Pic" and a number: MaidenPic2,
    // MalePic10. Not the cursors' "CursorPickup".)
    const auto portrait = [](std::string_view n) {
        while (!n.empty() && n.back() >= '0' && n.back() <= '9') n.remove_suffix(1);
        return n.ends_with("Pic");
    };
    for (const things::ImageDef& d : things.images) {
        if (!portrait(d.name) || !seen.insert(d.name).second) {
            continue;
        }
        values.push_back({d.name, d.animation ? NOX_TR("editor.script.args.portrait_animated", "animated portrait") : NOX_TR("editor.script.args.portrait", "portrait"), -1});
    }
    return {ValueSetId::Portrait, ValueMatch::Exact, std::move(values)};
}

/// What's wrong with a literal no set value matches, as the lint says it (after `Name("lit"): `).
std::string problem(const ValueSet& set, std::string_view lit)
{
    const std::string l(lit);
    switch (set.id()) {
    case ValueSetId::Effect:
        if (const std::string* why = set.inertReason(lit)) {
            return l10n::format(NOX_TR("editor.script.args.problem_effect_inert", "Effect doesn't send {name}, so nothing shows ({why})"), {{"name", l}, {"why", *why}});
        }
        return l10n::format(NOX_TR("editor.script.args.problem_effect", "no effect is named {name}, so nothing shows"), {{"name", l}});
    case ValueSetId::Sound: return l10n::format(NOX_TR("editor.script.args.problem_sound", "no sound is named {name}, so nothing plays"), {{"name", l}});
    case ValueSetId::ThingType: return l10n::format(NOX_TR("editor.script.args.problem_thing", "no thing type is named {name} (case counts), so nothing is made"), {{"name", l}});
    case ValueSetId::Spell: return l10n::format(NOX_TR("editor.script.args.problem_spell", "no spell is named {name} (case counts), so nothing happens"), {{"name", l}});
    case ValueSetId::TrapSpell: return l10n::format(NOX_TR("editor.script.args.problem_trap_spell", "no spell is named {name} (case counts): the slot stays empty"), {{"name", l}});
    case ValueSetId::Enchant: return l10n::format(NOX_TR("editor.script.args.problem_enchant", "no enchantment is named {name} (case counts), so nothing happens"), {{"name", l}});
    case ValueSetId::ObjectClass: return l10n::format(NOX_TR("editor.script.args.problem_class", "no class is named {name} (case counts): HasClass then returns nothing at all (an original bug)"), {{"name", l}});
    case ValueSetId::Subclass: return l10n::format(NOX_TR("editor.script.args.problem_subclass", "no subclass is named {name} (case counts): HasSubclass then returns nothing at all (an original bug)"), {{"name", l}});
    case ValueSetId::DialogType: return l10n::format(NOX_TR("editor.script.args.problem_dialog", "no dialog type is named {name} (case counts): it counts as NORMAL"), {{"name", l}});
    case ValueSetId::TextKey: return l10n::format(NOX_TR("editor.script.args.problem_text", "the string table (nox.csf) has no text named {name}: the game shows MISSING:'{name}' instead"), {{"name", l}});
    case ValueSetId::JournalEntry: return l10n::format(NOX_TR("editor.script.args.problem_journal", "the string table (nox.csf) has no journal text Journal:{name}: the entry shows as missing text"), {{"name", l}});
    case ValueSetId::Portrait: return l10n::format(NOX_TR("editor.script.args.problem_portrait", "no portrait image is named {name} (case counts): the dialog shows no picture"), {{"name", l}});
    case ValueSetId::ObjectName: return l10n::format(NOX_TR("editor.script.args.problem_object", "no object on the map is named {name}"), {{"name", l}});
    case ValueSetId::WaypointName: return l10n::format(NOX_TR("editor.script.args.problem_waypoint", "no waypoint on the map is named {name}"), {{"name", l}});
    case ValueSetId::ObjectGroup: return l10n::format(NOX_TR("editor.script.args.problem_object_group", "no object group on the map is named {name}"), {{"name", l}});
    case ValueSetId::WaypointGroup: return l10n::format(NOX_TR("editor.script.args.problem_waypoint_group", "no waypoint group on the map is named {name}"), {{"name", l}});
    case ValueSetId::WallGroup: return l10n::format(NOX_TR("editor.script.args.problem_wall_group", "no wall group on the map is named {name}"), {{"name", l}});
    }
    return NOX_TR("editor.script.args.problem_unknown", "not a known value");
}

bool identStart(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool identChar(char c)
{
    return identStart(c) || (c >= '0' && c <= '9');
}

/// A character no value of any set has (measured over every set and the stock maps' names: no
/// value has a space, a ';', a brace or a quote). ',' '(' ')' are in some stock
/// object names ("Gold,BPotion", "1mace(flame)"), but they also end an argument, which is what
/// an unclosed literal's name has to stop at.
bool endsValue(char c)
{
    switch (c) {
    case ' ': case '\t': case '\r': case '\n': case ',': case '(': case ')': case ';': case '{': case '}': case '"':
        return true;
    default:
        return false;
    }
}

/// The string literal whose opening quote is at `open`: where its text ends, and whether that is
/// its own closing quote. A literal runs to the next quote on its line (escapes skipped); when the
/// line has none, or that quote is another literal's opening one (what follows it is a name, a
/// number or a quote, which can't follow a literal's end), the literal is unclosed and its text
/// is the name being typed: up to the first character no value has. So in
/// `AudioEvent("dIAM, Waypoint("es4"));` the first literal is `dIAM`, unclosed, and the rest is code.
struct LiteralEnd {
    std::size_t end = 0; ///< after its text: its closing quote, or where an unclosed one stops
    bool closed = false;
};
LiteralEnd literalEnd(std::string_view s, std::size_t open)
{
    std::size_t j = open + 1;
    while (j < s.size() && s[j] != '"' && s[j] != '\n') {
        j += s[j] == '\\' && j + 1 < s.size() && s[j + 1] != '\n' ? 2 : 1;
    }
    j = std::min(j, s.size());
    if (j < s.size() && s[j] == '"') {
        std::size_t k = j + 1;
        while (k < s.size() && (s[k] == ' ' || s[k] == '\t')) ++k;
        if (k >= s.size() || (!identChar(s[k]) && s[k] != '"')) {
            return {j, true};
        }
    }
    // Unclosed: the name typed so far (an escape kept in it, as the literal keeps it).
    std::size_t e = open + 1;
    while (e < j && !endsValue(s[e])) {
        e += s[e] == '\\' && e + 1 < j ? 2 : 1;
    }
    e = std::min(e, j);
    if (e == j && j < s.size() && s[j] == '"') {
        return {j, true}; // (the name runs right up to that quote: it is the literal's own)
    }
    return {e, false};
}

} // namespace

// ---- names ----------------------------------------------------------------------------------

std::string_view valueSetName(ValueSetId id)
{
    switch (id) {
    case ValueSetId::Effect: return NOX_TR("editor.script.args.set_name.effect", "effect");
    case ValueSetId::Sound: return NOX_TR("editor.script.args.set_name.sound", "sound");
    case ValueSetId::ThingType: return NOX_TR("editor.script.args.set_name.thing_type", "thing type");
    case ValueSetId::Spell: return NOX_TR("editor.script.args.set_name.spell", "spell");
    case ValueSetId::TrapSpell: return NOX_TR("editor.script.args.set_name.trap_spell", "spell");
    case ValueSetId::Enchant: return NOX_TR("editor.script.args.set_name.enchant", "enchantment");
    case ValueSetId::ObjectClass: return NOX_TR("editor.script.args.set_name.class", "class");
    case ValueSetId::Subclass: return NOX_TR("editor.script.args.set_name.subclass", "subclass");
    case ValueSetId::DialogType: return NOX_TR("editor.script.args.set_name.dialog_type", "dialog type");
    case ValueSetId::TextKey: return NOX_TR("editor.script.args.set_name.text_key", "text key");
    case ValueSetId::JournalEntry: return NOX_TR("editor.script.args.set_name.journal_entry", "journal entry");
    case ValueSetId::Portrait: return NOX_TR("editor.script.args.set_name.portrait", "portrait");
    case ValueSetId::ObjectName: return NOX_TR("editor.script.args.set_name.object", "object");
    case ValueSetId::WaypointName: return NOX_TR("editor.script.args.set_name.waypoint", "waypoint");
    case ValueSetId::ObjectGroup: return NOX_TR("editor.script.args.set_name.object_group", "object group");
    case ValueSetId::WaypointGroup: return NOX_TR("editor.script.args.set_name.waypoint_group", "waypoint group");
    case ValueSetId::WallGroup: return NOX_TR("editor.script.args.set_name.wall_group", "wall group");
    }
    return NOX_TR("editor.script.args.set_name.value", "value");
}

std::string_view valueSetTitle(ValueSetId id)
{
    switch (id) {
    case ValueSetId::Effect: return NOX_TR("editor.script.args.set_title.effect", "Effect names (the ones Effect sends)");
    case ValueSetId::Sound: return NOX_TR("editor.script.args.set_title.sound", "Sound names (the game's sound table)");
    case ValueSetId::ThingType: return NOX_TR("editor.script.args.set_title.thing_type", "Thing types (thing.bin)");
    case ValueSetId::Spell: return NOX_TR("editor.script.args.set_title.spell", "Spell names");
    case ValueSetId::TrapSpell: return NOX_TR("editor.script.args.set_title.trap_spell", "Spell names, or NULL for an empty slot");
    case ValueSetId::Enchant: return NOX_TR("editor.script.args.set_title.enchant", "Enchantment names");
    case ValueSetId::ObjectClass: return NOX_TR("editor.script.args.set_title.class", "Class names (HasClass's table)");
    case ValueSetId::Subclass: return NOX_TR("editor.script.args.set_title.subclass", "Subclass names (HasSubclass's tables)");
    case ValueSetId::DialogType: return NOX_TR("editor.script.args.set_title.dialog_type", "Dialog types");
    case ValueSetId::TextKey: return NOX_TR("editor.script.args.set_title.text_key", "Text keys (the string table, nox.csf)");
    case ValueSetId::JournalEntry: return NOX_TR("editor.script.args.set_title.journal_entry", "Journal entries (nox.csf's Journal: texts)");
    case ValueSetId::Portrait: return NOX_TR("editor.script.args.set_title.portrait", "Portraits (thing.bin's named images)");
    case ValueSetId::ObjectName: return NOX_TR("editor.script.args.set_title.object", "Objects on this map (their script names)");
    case ValueSetId::WaypointName: return NOX_TR("editor.script.args.set_title.waypoint", "Waypoints on this map");
    case ValueSetId::ObjectGroup: return NOX_TR("editor.script.args.set_title.object_group", "Object groups on this map");
    case ValueSetId::WaypointGroup: return NOX_TR("editor.script.args.set_title.waypoint_group", "Waypoint groups on this map");
    case ValueSetId::WallGroup: return NOX_TR("editor.script.args.set_title.wall_group", "Wall groups on this map");
    }
    return NOX_TR("editor.script.args.set_title.values", "Values");
}

bool isMapValueSet(ValueSetId id)
{
    return id == ValueSetId::ObjectName || id == ValueSetId::WaypointName || id == ValueSetId::ObjectGroup ||
           id == ValueSetId::WaypointGroup || id == ValueSetId::WallGroup;
}

// ---- ValueSet -------------------------------------------------------------------------------

ValueSet::ValueSet(ValueSetId id, ValueMatch match, std::vector<ArgValue> values)
    : id_(id)
    , match_(match)
    , values_(std::move(values))
{
    std::stable_sort(values_.begin(), values_.end(), [](const ArgValue& a, const ArgValue& b) {
        const std::string la = lowered(a.value);
        const std::string lb = lowered(b.value);
        return la != lb ? la < lb : a.value < b.value;
    });
    lower_.reserve(values_.size());
    noteLower_.reserve(values_.size());
    for (std::size_t i = 0; i < values_.size(); ++i) {
        lower_.push_back(lowered(values_[i].value));
        noteLower_.push_back(lowered(values_[i].note));
        byKey_.emplace(key(values_[i].value), i);
        for (const std::string& a : values_[i].aliases) {
            (match_ == ValueMatch::MapScoped ? byFull_ : byKey_).emplace(key(a), i);
        }
    }
}

std::string ValueSet::key(std::string_view s) const
{
    return match_ == ValueMatch::NoCase ? lowered(s) : std::string(s);
}

const ArgValue* ValueSet::find(std::string_view literal) const
{
    // MapScoped, the game's lookups: a name with ':' equal to a whole name; one without equal to
    // what follows a name's own "Scope:", or to a name without one (World::byScriptName,
    // namesMatch). The values are those parts, the whole scoped names their aliases.
    const auto& index = match_ == ValueMatch::MapScoped && literal.find(':') != std::string_view::npos ? byFull_ : byKey_;
    if (const auto it = index.find(key(literal)); it != index.end()) {
        return &values_[it->second];
    }
    return nullptr;
}

std::vector<std::string> ValueSet::closest(std::string_view literal, std::size_t most) const
{
    const std::string want = lowered(literal);
    const std::size_t n = want.size();
    const std::size_t limit = std::clamp<std::size_t>(n / 4 + 1, 1, 3);
    struct Hit {
        std::size_t score;
        std::size_t index;
    };
    std::vector<Hit> hits;
    for (std::size_t i = 0; i < values_.size(); ++i) {
        const std::string_view have = lower_[i];
        if (have == want) {
            hits.push_back({0, i}); // (only the case differs)
            continue;
        }
        const std::size_t diff = have.size() > n ? have.size() - n : n - have.size();
        std::size_t score = SIZE_MAX;
        if (diff <= limit) {
            const std::size_t d = editDistanceNoCase(have, want);
            if (d <= limit) score = d;
        }
        if (score == SIZE_MAX && n >= 3 && (have.starts_with(want) || (have.size() >= 3 && want.starts_with(have)))) {
            score = limit; // (one is the start of the other: SMOKE for SMOKE_BLAST)
        }
        if (score != SIZE_MAX) {
            hits.push_back({score, i});
        }
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.score < b.score; });
    std::vector<std::string> out;
    for (const Hit& h : hits) {
        if (out.size() >= most || (!out.empty() && h.score > hits.front().score + 1)) {
            break;
        }
        const std::string& v = values_[h.index].value;
        if (std::ranges::find(out, v) == out.end()) {
            out.push_back(v);
        }
    }
    return out;
}

std::vector<std::size_t> ValueSet::filter(std::string_view typed, std::size_t most) const
{
    std::vector<std::size_t> out;
    const std::string want = lowered(typed);
    if (want.empty()) {
        for (std::size_t i = 0; i < values_.size() && out.size() < most; ++i) out.push_back(i);
        return out;
    }
    std::vector<std::uint8_t> taken(values_.size(), 0);
    const auto pass = [&](auto matches) {
        for (std::size_t i = 0; i < values_.size() && out.size() < most; ++i) {
            if (!taken[i] && matches(i)) {
                taken[i] = 1;
                out.push_back(i);
            }
        }
    };
    pass([&](std::size_t i) { return lower_[i].starts_with(want); });
    pass([&](std::size_t i) { return lower_[i].find(want) != std::string::npos; });
    if (want.size() >= 2) {
        pass([&](std::size_t i) { return noteLower_[i].find(want) != std::string::npos; });
    }
    return out;
}

void ValueSet::addInert(std::string name, std::string why)
{
    inert_.emplace_back(lowered(name), std::move(why));
}

const std::string* ValueSet::inertReason(std::string_view literal) const
{
    const std::string want = lowered(literal);
    for (const auto& [name, why] : inert_) {
        if (name == want) return &why;
    }
    return nullptr;
}

// ---- the registry -----------------------------------------------------------------------------

std::span<const ArgParam> argParams()
{
    return kParams;
}

std::optional<ValueSetId> argValueSet(std::uint32_t builtin, std::size_t arg)
{
    const auto& index = paramIndex();
    const auto it = index.find({builtin, arg});
    return it == index.end() ? std::nullopt : std::optional<ValueSetId>(it->second);
}

ArgValueSets ArgValueSets::build(const ArgValueSources& src)
{
    ArgValueSets out;
    std::optional<mapedit::ContentCatalog> catalog;
    if (src.things) {
        catalog = mapedit::ContentCatalog::build(*src.things);
        catalog->setDisplayNames(*src.things, src.strings, src.modifiers);
    }
    out.set(effectSet());
    out.set(soundSet(src));
    out.set(spellSet(src, false));
    out.set(spellSet(src, true));
    out.set(enchantSet(src));
    out.set(classSet(catalog ? &*catalog : nullptr));
    out.set(subclassSet());
    out.set(dialogSet());
    if (src.things) {
        out.set(thingSet(*src.things, *catalog));
        out.set(portraitSet(*src.things));
    }
    if (src.strings) {
        out.set(textSet(*src.strings, false));
        out.set(textSet(*src.strings, true));
    }
    return out;
}

void ArgValueSets::set(ValueSet s)
{
    const auto id = static_cast<std::size_t>(s.id());
    sets_[id] = std::make_shared<const ValueSet>(std::move(s));
}

const ValueSet* ArgValueSets::get(ValueSetId id) const
{
    return sets_[static_cast<std::size_t>(id)].get();
}

const ValueSet* ArgValueSets::usable(ValueSetId id) const
{
    const ValueSet* s = get(id);
    return s && !s->empty() ? s : nullptr;
}

std::optional<std::string> checkArgValue(const ArgValueSets& sets, std::uint32_t builtin, std::size_t arg, std::string_view literal)
{
    const auto id = argValueSet(builtin, arg);
    const ValueSet* set = id ? sets.usable(*id) : nullptr;
    if (!set || set->accepts(literal)) {
        return std::nullopt;
    }
    std::string msg = std::string(builtinSignature(builtin).name) + "(\"" + std::string(literal) + "\"): ";
    if (literal.empty()) {
        msg += l10n::format(NOX_TR("editor.script.args.empty_name", "an empty {kind} name matches nothing"), {{"kind", valueSetName(*id)}});
        return msg;
    }
    msg += problem(*set, literal);
    if (set->inertReason(literal)) {
        return msg;
    }
    const auto near = set->closest(literal);
    if (!near.empty()) {
        std::string list;
        for (std::size_t i = 0; i < near.size(); ++i) {
            list += (i == 0 ? std::string() : i + 1 == near.size() ? NOX_TR("editor.script.args.list_or", " or ") : std::string(", ")) + near[i];
        }
        msg += l10n::format(NOX_TR("editor.script.args.did_you_mean", "; did you mean {list}?"), {{"list", list}});
    }
    return msg;
}

// ---- the script's own functions --------------------------------------------------------------

namespace {

struct Token {
    enum class Kind : std::uint8_t { Ident, Literal, Number, Punct };
    Kind kind = Kind::Punct;
    std::string_view text; ///< (Punct: its one character)
};

/// The source's tokens, comments left out (one pass; the literals as argSiteAt reads them).
std::vector<Token> scriptTokens(std::string_view s)
{
    std::vector<Token> out;
    std::size_t i = 0;
    while (i < s.size()) {
        const char c = s[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++i;
        } else if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            const auto nl = s.find('\n', i);
            i = nl == std::string_view::npos ? s.size() : nl;
        } else if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            const auto close = s.find("*/", i + 2);
            i = close == std::string_view::npos ? s.size() : close + 2;
        } else if (c == '"') {
            const auto [e, closed] = literalEnd(s, i);
            out.push_back({Token::Kind::Literal, s.substr(i, e - i)});
            i = closed ? e + 1 : e;
        } else if (identStart(c)) {
            std::size_t j = i;
            while (j < s.size() && identChar(s[j])) ++j;
            out.push_back({Token::Kind::Ident, s.substr(i, j - i)});
            i = j;
        } else if (c >= '0' && c <= '9') {
            std::size_t j = i;
            while (j < s.size() && (identChar(s[j]) || s[j] == '.')) ++j;
            out.push_back({Token::Kind::Number, s.substr(i, j - i)});
            i = j;
        } else {
            out.push_back({Token::Kind::Punct, s.substr(i, 1)});
            ++i;
        }
    }
    return out;
}

bool isTypeName(std::string_view w)
{
    return w == "int" || w == "float" || w == "string" || w == "object" || w == "void";
}

} // namespace

ScriptParamSets ScriptParamSets::build(std::string_view source)
{
    const std::vector<Token> toks = scriptTokens(source);
    const auto punct = [&](std::size_t k, char c) { return k < toks.size() && toks[k].kind == Token::Kind::Punct && toks[k].text[0] == c; };

    // Each definition's parameters (numbered across the script: nodes), and each place a body
    // passes a parameter, as an argument's whole expression, into a call.
    struct Function {
        std::string_view name;
        std::size_t first = 0; ///< its parameters' nodes: [first, first + count)
        std::size_t count = 0;
    };
    struct Use {
        std::size_t from = 0;    ///< the parameter's node
        std::string_view callee; ///< the function called
        std::size_t arg = 0;     ///< as which of its arguments
    };
    std::vector<Function> functions;
    std::vector<Use> uses;
    std::size_t nodes = 0;
    int depth = 0;
    for (std::size_t k = 0; k < toks.size(); ++k) {
        if (punct(k, '{')) {
            ++depth;
            continue;
        }
        if (punct(k, '}')) {
            depth = std::max(0, depth - 1);
            continue;
        }
        // A definition, at the top: `type name(type a, type b) {`.
        if (depth != 0 || toks[k].kind != Token::Kind::Ident || !isTypeName(toks[k].text) || k + 2 >= toks.size() ||
            toks[k + 1].kind != Token::Kind::Ident || !punct(k + 2, '(')) {
            continue;
        }
        std::vector<std::string_view> params;
        std::string_view last; // (a parameter's name: the last word before its ',' or the ')')
        std::size_t words = 0;
        std::size_t m = k + 3;
        bool ok = true;
        for (; m < toks.size() && !punct(m, ')'); ++m) {
            if (punct(m, ',')) {
                params.push_back(last);
                last = {};
                words = 0;
            } else if (toks[m].kind == Token::Kind::Ident) {
                last = toks[m].text;
                ++words;
            } else if (punct(m, '(') || punct(m, '{') || punct(m, '}') || punct(m, ';')) {
                ok = false;
                break;
            }
        }
        if (!ok || !punct(m + 1, '{')) {
            continue; // (a prototype, or not a declaration)
        }
        if (!last.empty() && !(words == 1 && last == "void")) {
            params.push_back(last);
        }
        const std::size_t first = nodes;
        functions.push_back({toks[k + 1].text, first, params.size()});
        nodes += params.size();

        // The body: the calls round each argument, as argSiteAt follows them.
        struct Frame {
            std::string_view callee; ///< ("" for brackets)
            std::size_t arg = 0;
            std::size_t count = 0;   ///< the tokens of the argument so far (a call counts two)
            std::string_view word;   ///< its identifier, when it is just that
        };
        std::vector<Frame> stack;
        const auto finish = [&](const Frame& f) {
            if (f.callee.empty() || f.count != 1 || f.word.empty()) return;
            for (std::size_t p = 0; p < params.size(); ++p) {
                if (params[p] == f.word) uses.push_back({first + p, f.callee, f.arg});
            }
        };
        std::size_t b = m + 2;
        for (int d = 1; b < toks.size(); ++b) {
            const Token& t = toks[b];
            if (punct(b, '{') || punct(b, ';')) {
                d += punct(b, '{') ? 1 : 0;
                stack.clear();
            } else if (punct(b, '}')) {
                stack.clear();
                if (--d == 0) break;
            } else if (t.kind == Token::Kind::Ident && punct(b + 1, '(')) {
                if (!stack.empty()) stack.back().count += 2;
                stack.push_back({t.text});
                ++b;
            } else if (punct(b, '(')) {
                if (!stack.empty()) stack.back().count += 2;
                stack.push_back({});
            } else if (punct(b, ')')) {
                if (!stack.empty()) {
                    finish(stack.back());
                    stack.pop_back();
                }
            } else if (punct(b, ',')) {
                if (!stack.empty()) {
                    finish(stack.back());
                    Frame& f = stack.back();
                    ++f.arg;
                    f.count = 0;
                    f.word = {};
                }
            } else if (!stack.empty()) {
                Frame& f = stack.back();
                ++f.count;
                f.word = t.kind == Token::Kind::Ident ? t.text : std::string_view();
            }
        }
        k = b; // (past the body: its closing brace, the top level again)
    }

    // Each parameter's set: what its uses reach, a builtin's parameter directly or through the
    // script's functions' parameters, to a fixed point (a state only rises: none, one set, mixed).
    std::unordered_map<std::string_view, std::size_t> byName;
    for (std::size_t f = 0; f < functions.size(); ++f) {
        byName.try_emplace(functions[f].name, f); // (a name defined twice: the first, as the compiler's error leaves it)
    }
    struct Edge {
        std::size_t from = 0;
        std::size_t to = SIZE_MAX;          ///< a parameter's node, or SIZE_MAX: a builtin's
        std::optional<ValueSetId> builtin;  ///< (that builtin parameter's set)
    };
    std::vector<Edge> edges;
    for (const Use& u : uses) {
        Edge e{u.from};
        if (const auto it = byName.find(u.callee); it != byName.end()) {
            const Function& f = functions[it->second];
            if (u.arg >= f.count) continue;
            e.to = f.first + u.arg;
        } else if (const auto b = findBuiltin(u.callee)) {
            e.builtin = argValueSet(*b, u.arg);
            if (!e.builtin) continue;
        } else {
            continue;
        }
        edges.push_back(e);
    }
    enum class State : std::uint8_t { None, One, Mixed };
    std::vector<State> state(nodes, State::None);
    std::vector<ValueSetId> set(nodes, ValueSetId::Effect);
    const auto reach = [&](std::size_t n, State s, ValueSetId v) {
        if (s == State::None || state[n] == State::Mixed) return false;
        if (s == State::Mixed || (state[n] == State::One && set[n] != v)) {
            state[n] = State::Mixed;
            return true;
        }
        if (state[n] == State::One) return false;
        state[n] = State::One;
        set[n] = v;
        return true;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (const Edge& e : edges) {
            changed |= e.to == SIZE_MAX ? reach(e.from, State::One, *e.builtin) : reach(e.from, state[e.to], set[e.to]);
        }
    }

    ScriptParamSets out;
    for (const Function& f : functions) {
        auto [it, added] = out.functions_.try_emplace(std::string(f.name));
        if (!added) continue;
        it->second.resize(f.count);
        for (std::size_t p = 0; p < f.count; ++p) {
            if (state[f.first + p] == State::One) it->second[p] = set[f.first + p];
        }
    }
    return out;
}

const ScriptParamSets::Params* ScriptParamSets::params(std::string_view function) const
{
    const auto it = functions_.find(function);
    return it == functions_.end() ? nullptr : &it->second;
}

std::optional<ValueSetId> ScriptParamSets::paramSet(std::string_view function, std::size_t arg) const
{
    const Params* p = params(function);
    return p && arg < p->size() ? (*p)[arg] : std::nullopt;
}

// ---- the caret ----------------------------------------------------------------------------------

std::optional<ArgSite> argSiteAt(std::string_view s, std::size_t caret, bool emptyToo, const ScriptParamSets* own)
{
    caret = std::min(caret, s.size());
    struct Frame {
        std::optional<std::uint32_t> builtin;
        const ScriptParamSets::Params* own = nullptr; ///< a call of the script's function `name`
        std::string_view name;
        std::size_t arg = 0;
        std::size_t argStart = 0;
    };
    std::vector<Frame> stack;
    std::string_view ident; // the last identifier (cleared by any other token)
    const auto blank = [&](std::size_t a, std::size_t b) {
        for (std::size_t k = a; k < b; ++k) {
            if (s[k] != ' ' && s[k] != '\t' && s[k] != '\r' && s[k] != '\n') return false;
        }
        return true;
    };
    const auto siteFor = [&](const Frame& f) -> std::optional<ArgSite> {
        ArgSite site;
        site.arg = f.arg;
        if (f.own) {
            if (f.arg >= f.own->size() || !(*f.own)[f.arg]) return std::nullopt;
            site.function = std::string(f.name);
            site.set = *(*f.own)[f.arg];
            return site;
        }
        if (!f.builtin) return std::nullopt;
        const auto set = argValueSet(*f.builtin, f.arg);
        if (!set) return std::nullopt;
        site.builtin = *f.builtin;
        site.set = *set;
        return site;
    };
    std::size_t i = 0;
    while (i < caret) {
        const char c = s[i];
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            const auto nl = s.find('\n', i);
            const std::size_t e = nl == std::string_view::npos ? s.size() : nl;
            if (caret <= e) return std::nullopt; // (in a comment)
            i = e;
            ident = {};
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            const auto close = s.find("*/", i + 2);
            const std::size_t e = close == std::string_view::npos ? s.size() : close + 2;
            if (caret < e) return std::nullopt;
            i = e;
            ident = {};
            continue;
        }
        if (c == '"') {
            // A literal: to its closing quote, or (unclosed) the name typed in it, the rest code.
            const auto [j, closed] = literalEnd(s, i);
            if (caret <= j) {
                // The caret is in it: an argument with a set, the literal its first thing?
                if (stack.empty() || !blank(stack.back().argStart, i)) return std::nullopt;
                auto site = siteFor(stack.back());
                if (!site) return std::nullopt;
                site->inString = true;
                site->begin = i + 1;
                site->end = j;
                site->closed = closed;
                site->typed = std::string(s.substr(i + 1, caret - (i + 1)));
                return site;
            }
            i = closed ? j + 1 : j;
            ident = {};
            continue;
        }
        if (identStart(c)) {
            std::size_t j = i;
            while (j < s.size() && identChar(s[j])) ++j;
            ident = s.substr(i, j - i);
            i = j;
            continue;
        }
        switch (c) {
        case '(': {
            Frame f;
            if (!ident.empty()) {
                f.own = own ? own->params(ident) : nullptr;
                if (f.own) {
                    f.name = ident;
                } else {
                    f.builtin = findBuiltin(ident);
                }
            }
            f.argStart = i + 1;
            stack.push_back(f);
            break;
        }
        case ')':
            if (!stack.empty()) stack.pop_back();
            break;
        case ',':
            if (!stack.empty()) {
                ++stack.back().arg;
                stack.back().argStart = i + 1;
            }
            break;
        case '{': case '}': case ';':
            stack.clear();
            break;
        default:
            break;
        }
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            ident = {};
        }
        ++i;
    }
    if (!emptyToo || stack.empty() || !blank(stack.back().argStart, caret)) {
        return std::nullopt;
    }
    auto site = siteFor(stack.back());
    if (!site) return std::nullopt;
    site->inString = false;
    site->begin = site->end = caret;
    return site;
}

std::string argInsertText(const ArgSite& site, std::string_view value)
{
    if (!site.inString) {
        return "\"" + std::string(value) + "\"";
    }
    return std::string(value) + (site.closed ? "" : "\"");
}

std::size_t editDistanceNoCase(std::string_view a, std::string_view b)
{
    // Optimal string alignment: insertions, deletions, substitutions and swaps of neighbours.
    const std::size_t n = a.size();
    const std::size_t m = b.size();
    std::vector<std::size_t> prev2(m + 1), prev(m + 1), cur(m + 1);
    for (std::size_t j = 0; j <= m; ++j) prev[j] = j;
    for (std::size_t i = 1; i <= n; ++i) {
        cur[0] = i;
        for (std::size_t j = 1; j <= m; ++j) {
            const bool same = lowerChar(a[i - 1]) == lowerChar(b[j - 1]);
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (same ? 0 : 1)});
            if (i > 1 && j > 1 && lowerChar(a[i - 1]) == lowerChar(b[j - 2]) && lowerChar(a[i - 2]) == lowerChar(b[j - 1])) {
                cur[j] = std::min(cur[j], prev2[j - 2] + 1);
            }
        }
        std::swap(prev2, prev);
        std::swap(prev, cur);
    }
    return prev[m];
}

} // namespace nox::script
