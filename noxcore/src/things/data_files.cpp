// A mod's own game data (data_files.hpp).
#include "noxcore/things/data_files.hpp"

#include "noxcore/content/content_pack.hpp"
#include "noxcore/content/csf_document.hpp"
#include "noxcore/content/text_table.hpp"
#include "noxcore/content/thing_patch.hpp"
#include "noxcore/io/file.hpp"
#include "noxcore/io/zip.hpp"
#include "noxcore/util/text.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <map>
#include <stdexcept>

namespace nox::things {

namespace {

struct FileInfo {
    std::string_view name;
    std::size_t maxBytes;
    bool client;
};

constexpr std::array<FileInfo, kDataFileCount> kFiles{{
    {"thing.bin", 8u << 20, true},
    {"modifier.bin", 1u << 20, true},
    {"gamedata.bin", 1u << 20, true},
    {"monster.bin", 1u << 20, false},
    {"soundset.bin", 1u << 20, false},
    {"thing.patch", 1u << 20, true},
    {"modifier.patch", 1u << 20, true},
    {"gamedata.patch", 1u << 20, true},
    {"monster.patch", 1u << 20, false},
    {"soundset.patch", 1u << 20, false},
    {"video.idx", 2u << 20, true},
    {"video.bag", 64u << 20, true},
    {"strings.patch", 1u << 20, true},
    {"sounds.bank", kMaxModSoundBankBytes, true},
    {"strings.lang.patch", 1u << 20, true},
}};

const FileInfo& info(DataFile file) noexcept
{
    const auto i = static_cast<std::size_t>(file);
    return kFiles[i < kFiles.size() ? i : 0];
}

/// The text table a game file is (the four text ones).
content::TableFormat tableFormat(DataFile table)
{
    switch (table) {
    case DataFile::Modifiers: return content::TableFormat::Modifier;
    case DataFile::GameData: return content::TableFormat::GameData;
    case DataFile::Monsters: return content::TableFormat::Monster;
    default: return content::TableFormat::SoundSet;
    }
}

/// The check of a merged thing.bin: every type's name, lines, DRAW and pictures (content packs'
/// hash over them all), folded to 32 bits, never 0.
std::uint32_t thingsCheck(const ThingDb& db)
{
    const std::uint64_t h = content::newThingTypesHash(db, 0);
    const auto v = static_cast<std::uint32_t>(h ^ (h >> 32));
    return v == 0 ? 1u : v;
}

/// A text table kept in its slot of `out` when it has a record; "" or why not.
std::string keepTable(ModifierDb db, DataTables& out)
{
    if (db.weapons.empty() && db.armor.empty() && db.modifiers.empty()) {
        return "no records";
    }
    out.modifiers = std::move(db);
    return {};
}

std::string keepTable(GameData data, DataTables& out)
{
    if (data.entries.empty()) {
        return "no records";
    }
    out.gameData = std::move(data);
    return {};
}

std::string keepTable(MonsterDb db, DataTables& out)
{
    if (db.monsters.empty()) {
        return "no records";
    }
    out.monsters = std::move(db);
    return {};
}

std::string keepTable(SoundSets sets, DataTables& out)
{
    if (sets.sets.empty()) {
        return "no records";
    }
    out.soundSets = std::move(sets);
    return {};
}

/// (Client level 19) The mod's sounds by their mod:<name> for its sound sets; none without them.
ModSoundLookup modSoundLookup(const DataTables& out)
{
    if (!out.sounds) {
        return {};
    }
    return [sounds = out.sounds](std::string_view name) { return sounds->number(name); };
}

/// The table read from a game file's decrypted text into its slot of `out`; "" or why not.
std::string readText(DataFile table, std::string_view text, bool solo, DataTables& out)
{
    switch (table) {
    case DataFile::Modifiers: return keepTable(parseModifierDb(text), out);
    case DataFile::GameData: return keepTable(parseGameData(text), out);
    case DataFile::Monsters: return keepTable(parseMonsterDb(text, solo), out);
    case DataFile::SoundSets: return keepTable(parseSoundSets(text, modSoundLookup(out)), out);
    default: return "not a text table";
    }
}

/// The thing.bin read into `out`; "" or why not.
std::string readThings(ThingDb db, DataTables& out)
{
    if (db.things.empty()) {
        return "no object types";
    }
    if (db.things.size() > content::kMaxThingTypes) {
        return "more than " + std::to_string(content::kMaxThingTypes) + " object types";
    }
    out.things = std::move(db);
    return {};
}

/// A whole file read into `out` (its own reader, no content pack); "" or why not.
std::string readWhole(DataFile file, std::vector<std::uint8_t> bytes, bool solo, DataTables& out)
{
    try {
        switch (file) {
        case DataFile::Things: return readThings(thingDbFromFile(std::move(bytes), false), out);
        case DataFile::Modifiers: return keepTable(modifierDbFromFile(std::move(bytes), false), out);
        case DataFile::GameData: return keepTable(gameDataFromFile(std::move(bytes), false), out);
        case DataFile::Monsters: return keepTable(monsterDbFromFile(std::move(bytes), solo, false), out);
        case DataFile::SoundSets: return keepTable(soundSetsFromFile(std::move(bytes), false, modSoundLookup(out)), out);
        default: return "not a text table";
        }
    } catch (const std::exception& ex) {
        return ex.what();
    }
}

/// What's checked of a file before its reader: its kind, its size (not empty, at most its cap) and,
/// a whole file, its cipher's whole blocks; "" or why not.
std::string checkSize(DataFile file, std::span<const std::uint8_t> bytes)
{
    if (static_cast<std::size_t>(file) >= kDataFileCount) {
        return "not a game data file";
    }
    if (bytes.empty()) {
        return "empty";
    }
    if (bytes.size() > info(file).maxBytes) {
        return "over " + std::to_string(info(file).maxBytes >> 20) + " MB";
    }
    if (!isDataPatch(file) && !isModArtFile(file) && bytes.size() % 8 != 0) {
        return "not whole cipher blocks (its size isn't a multiple of 8)";
    }
    return {};
}

/// (Client level 18) A mod's pictures' index read alone (`bag` null) or with its bag; why not:
/// another reader's error, no pictures, too many.
std::shared_ptr<video::VideoBag> readModImages(std::span<const std::uint8_t> idx, std::shared_ptr<const std::vector<std::uint8_t>> bag,
                                                     std::string& why)
{
    try {
        auto images = std::make_shared<video::VideoBag>(std::move(bag), idx);
        if (images->images().empty()) {
            why = "no pictures";
        } else if (images->images().size() > kMaxModImages) {
            why = "more than " + std::to_string(kMaxModImages) + " pictures";
        } else {
            return images;
        }
    } catch (const std::exception& ex) {
        why = ex.what();
    }
    return nullptr;
}

/// A mod's strings.patch read alone; "" or its first problem.
std::string checkStrings(std::span<const std::uint8_t> bytes)
{
    std::vector<std::string> problems;
    const auto lines = content::parseStringsPatch(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), &problems);
    if (!problems.empty()) {
        return problems.front();
    }
    return lines.empty() ? "no lines" : "";
}
/// An override read alone (its structure); "" or its first problem.
std::string checkPatch(DataFile file, std::span<const std::uint8_t> bytes)
{
    const std::string text(bytes.begin(), bytes.end());
    try {
        if (dataTableOf(file) == DataFile::Things) {
            std::vector<std::string> problems;
            const content::ThingPatch patch = content::parseThingPatch(text, &problems);
            if (!problems.empty()) {
                return problems.front();
            }
            if (patch.records.empty()) {
                return "no records";
            }
            return {};
        }
        const content::TableFormat format = tableFormat(dataTableOf(file));
        const content::TextTable patch = content::TextTable::parsePatch(format, text);
        if (format == content::TableFormat::GameData) {
            // (gamedata.bin is one record, its entries the fields)
            return patch.records().empty() || patch.records().front().fields.empty() ? "no records" : "";
        }
        if (patch.records().empty()) {
            return "no records";
        }
        // Every record (and modifier.bin's every section) closed by its END, the last line one:
        // the readers take a file cut short as far as it goes, an override mustn't be.
        std::size_t ends = 0;
        std::size_t sections = 0;
        std::string last;
        std::size_t at = 0;
        while (at <= text.size()) {
            const std::size_t nl = std::min(text.find('\n', at), text.size());
            std::string_view line = util::trim(std::string_view(text).substr(at, nl - at));
            at = nl + 1;
            if (line.empty() || line.starts_with('#') || line.starts_with("//")) {
                continue;
            }
            last = std::string(line);
            ends += util::equalsNoCase(line, "END") ? 1 : 0;
            if (format == content::TableFormat::Modifier) {
                for (const std::string_view s : content::kModifierSections) { // (case aside, unlike the reader)
                    sections += util::equalsNoCase(line, s) ? 1 : 0;
                }
            }
        }
        if (ends < patch.records().size() + sections || !util::equalsNoCase(last, "END")) {
            return "a record without its END";
        }
        return {};
    } catch (const std::exception& ex) {
        return ex.what();
    }
}

/// (A mod's monster.patch) The first thing the merged monster.bin's reader noted that the install's
/// own file, read alone, doesn't give: a strike, die or dead function, a damage type or a word the
/// game's reader can't take (it would stop the file there; ours passes it over for the install's
/// own file, as the owner chose). A mod's line must read as written: "" or why not.
std::string newMonsterProblem(const MonsterDb& merged, std::span<const std::uint8_t> installFile, bool solo)
{
    if (merged.problems.empty()) {
        return {};
    }
    // Each problem without its line (the patch moves the install's records' lines).
    constexpr std::string_view kAt = "monster.bin line ";
    const auto bare = [&](std::string_view p) {
        if (p.starts_with(kAt)) {
            if (const std::size_t comma = p.find(", "); comma != std::string_view::npos) {
                return std::string(p.substr(comma + 2));
            }
        }
        return std::string(p);
    };
    std::map<std::string, int, std::less<>> own;
    const content::TextTable install = content::TextTable::load(content::TableFormat::Monster, installFile);
    for (const std::string& p : parseMonsterDb(install.text(), solo).problems) {
        ++own[bare(p)];
    }
    for (const std::string& p : merged.problems) {
        std::string b = bare(p);
        if (const auto it = own.find(b); it != own.end() && it->second > 0) {
            --it->second;
            continue;
        }
        return b + " (refused: the game's reader can't take it)";
    }
    return {};
}

/// The install's file of `table`, its override applied, into `out` with its check; "" or why not.
std::string mergeDataFile(DataFile table, std::span<const std::uint8_t> patchBytes, const std::filesystem::path& installDir, bool solo,
                          std::uint32_t expected, DataTables& out)
{
    // (A mod's own pictures, by name: mod:<name> in its thing.patch.)
    content::ModImageLookup modImages;
    if (out.images) {
        modImages = [images = out.images](std::string_view name) -> std::optional<std::int32_t> {
            const long i = images->findImage(name);
            return i < 0 ? std::nullopt : std::optional<std::int32_t>(kModImageBase + static_cast<std::int32_t>(i));
        };
    }
    const std::string name(dataFileName(table));
    std::vector<std::uint8_t> base;
    try {
        base = readFileBytes(resolveNoCase(installDir / name));
    } catch (const std::exception&) {
        return "the install's " + name + " can't be read";
    }
    const std::string text(patchBytes.begin(), patchBytes.end());
    try {
        std::uint32_t check = 0;
        if (table == DataFile::Things) {
            ThingDb db = thingDbFromFile(std::move(base), false);
            std::vector<std::string> problems;
            const content::ThingPatch patch = content::parseThingPatch(text, &problems);
            if (!problems.empty()) {
                return problems.front();
            }
            const content::ThingPatchResult r = content::applyThingPatch(db, patch, true, modImages);
            if (!r.problems.empty()) {
                return r.problems.front();
            }
            // Each new type's stock type: its LIKE, or that one's when it names a type added before it.
            std::map<std::string, std::string, std::less<>> added;
            for (const auto& rec : patch.records) {
                if (!rec.isNew()) {
                    continue;
                }
                const auto earlier = added.find(util::lowered(rec.like));
                const std::string stock = earlier != added.end() ? earlier->second : rec.like;
                added[util::lowered(rec.name)] = stock;
                out.addedBases.emplace_back(rec.name, stock);
            }
            check = thingsCheck(db);
            if (std::string why = readThings(std::move(db), out); !why.empty()) {
                return why;
            }
        } else {
            const content::TableFormat format = tableFormat(table);
            content::TextTable merged = content::TextTable::load(format, base);
            // (The install's modifiers: every one a mod's patch adds comes after them.)
            const auto installIds = static_cast<std::size_t>(std::ranges::count_if(merged.records(), [](const content::TableRecord& rec) {
                return content::isModifierIdSection(rec.section);
            }));
            const content::TextTable patch = content::TextTable::parsePatch(format, text);
            const content::PatchResult r = content::applyPatch(merged, patch, true); // (a mod's: new modifiers too)
            if (!r.problems.empty()) {
                return r.problems.front();
            }
            if (table == DataFile::Monsters) {
                for (const content::TableRecord& rec : patch.records()) {
                    if (rec.made) {
                        out.addedMonsters.push_back(rec.name);
                    }
                    if (rec.made || std::ranges::any_of(rec.fields, [](const content::TableField& f) { return util::equalsNoCase(f.key, "MISSILE_NAME"); })) {
                        out.patchedMissiles.push_back(rec.name);
                    }
                }
            }
            const std::string& plain = merged.text();
            check = io::crc32(std::span(reinterpret_cast<const std::uint8_t*>(plain.data()), plain.size()));
            check = check == 0 ? 1u : check;
            if (std::string why = readText(table, plain, solo, out); !why.empty()) {
                return why;
            }
            if (table == DataFile::Monsters && out.monsters) {
                if (std::string why = newMonsterProblem(*out.monsters, base, solo); !why.empty()) {
                    return why;
                }
                // (Each NEW record's kind: the game's creature whose own ways it has.)
                std::vector<std::pair<std::string, std::string>> kinds;
                content::addMadeKinds(kinds, r.madeLike);
                out.monsters->setKinds(kinds);
            }
            if (table == DataFile::Modifiers && out.modifiers && out.modifiers->modifiers.size() > installIds) {
                things::ModifierDb& db = *out.modifiers;
                db.firstOwnId = static_cast<std::uint16_t>(installIds);
                // Each new modifier's stock record: its LIKE (of its section), or that one's when it
                // names a modifier added before it.
                db.ownStock.assign(db.modifiers.size() - installIds, 0xFF);
                const auto inSection = [&](std::string_view name, std::string_view section) -> const things::ModifierDef* {
                    const auto it = std::ranges::find_if(db.modifiers, [&](const things::ModifierDef& m) { return m.name == name && m.section == section; });
                    return it != db.modifiers.end() ? &*it : nullptr;
                };
                for (const content::TableRecord& rec : patch.records()) {
                    if (rec.like.empty()) {
                        continue;
                    }
                    const things::ModifierDef* made = inSection(rec.name, rec.section);
                    const things::ModifierDef* like = inSection(rec.like, rec.section);
                    if (!made || !like || !db.ownRecord(*made)) {
                        continue; // (a weapon or armour definition: no id)
                    }
                    const things::ModifierDef* stock = db.stockOf(*like);
                    db.ownStock[made->id - installIds] = stock ? stock->id : 0xFF;
                }
            }
        }
        if (expected != 0 && expected != check) {
            return "it gives another " + name + " over this install's than over the host's (the two installs' " + name + " differ)";
        }
        out.merged[static_cast<std::size_t>(table)] = check;
        return {};
    } catch (const std::exception& ex) {
        return ex.what();
    }
}

} // namespace

std::string_view dataFileName(DataFile file) noexcept
{
    return info(file).name;
}

std::optional<DataFile> dataFileNamed(std::string_view name) noexcept
{
    for (std::size_t i = 0; i < kFiles.size(); ++i) {
        if (isModSoundsOrLanguageFile(static_cast<DataFile>(i))) {
            continue; // (no file of data\ is one by its name: the sounds\ folder, strings.<language>.patch)
        }
        if (util::equalsNoCase(name, kFiles[i].name)) {
            return static_cast<DataFile>(i);
        }
    }
    return std::nullopt;
}

std::optional<std::string> stringsPatchLanguage(std::string_view name)
{
    // strings.<language>.patch, any case.
    constexpr std::string_view kHead = "strings.";
    constexpr std::string_view kTail = ".patch";
    if (name.size() <= kHead.size() + kTail.size() || !util::equalsNoCase(name.substr(0, kHead.size()), kHead) ||
        !util::equalsNoCase(name.substr(name.size() - kTail.size()), kTail)) {
        return std::nullopt;
    }
    const std::string code = util::lowered(name.substr(kHead.size(), name.size() - kHead.size() - kTail.size()));
    if (code.size() > 15 || !(code.front() >= 'a' && code.front() <= 'z') ||
        !std::ranges::all_of(code, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; })) {
        return std::nullopt;
    }
    return code;
}

bool isDataPatch(DataFile file) noexcept
{
    const auto i = static_cast<std::size_t>(file);
    return i >= kDataTableCount && i < kGameDataFileCount;
}

DataFile dataTableOf(DataFile file) noexcept
{
    return isDataPatch(file) ? static_cast<DataFile>(static_cast<std::size_t>(file) - kDataTableCount) : file;
}

std::size_t dataFileMaxBytes(DataFile file) noexcept
{
    return info(file).maxBytes;
}

bool clientReadsDataFile(DataFile file) noexcept
{
    return info(file).client;
}

std::string checkDataFile(DataFile file, std::span<const std::uint8_t> bytes)
{
    if (std::string why = checkSize(file, bytes); !why.empty()) {
        return why;
    }
    if (isDataPatch(file)) {
        return checkPatch(file, bytes);
    }
    if (file == DataFile::VideoIdx) {
        std::string why;
        readModImages(bytes, nullptr, why);
        return why;
    }
    if (file == DataFile::VideoBag) {
        return {}; // (its index says what it holds: checked together, readDataTables)
    }
    if (file == DataFile::StringsPatch || file == DataFile::StringsLanguage) {
        return checkStrings(bytes);
    }
    if (file == DataFile::Sounds) {
        std::string why;
        readModSoundBank(bytes, why);
        return why;
    }
    DataTables scratch;
    return readWhole(file, std::vector<std::uint8_t>(bytes.begin(), bytes.end()), false, scratch);
}

DataTables readDataTables(std::span<const DataFileBytes> files, bool solo, const std::filesystem::path& installDir, bool clientOnly)
{
    DataTables out;
    // (Client level 18) The mod's own pictures first (its thing.patch names them), with their bag
    // in a client (the server reads the index alone), and its texts.
    const DataFileBytes* idx = nullptr;
    const DataFileBytes* bag = nullptr;
    for (const DataFileBytes& f : files) {
        idx = f.kind == DataFile::VideoIdx ? &f : idx;
        bag = f.kind == DataFile::VideoBag ? &f : bag;
        if (f.kind == DataFile::StringsPatch || f.kind == DataFile::StringsLanguage) {
            if (std::string why = checkSize(f.kind, f.bytes); !why.empty() || !(why = checkStrings(f.bytes)).empty()) {
                throw std::runtime_error(std::string(dataFileName(f.kind)) + ": " + why);
            }
            (f.kind == DataFile::StringsPatch ? out.strings : out.languageStrings).assign(f.bytes.begin(), f.bytes.end());
        }
        if (f.kind == DataFile::Sounds) {
            // (Client level 19) Its sounds' names first: its sound sets name them.
            std::string why;
            auto bank = readModSoundBank(f.bytes, why);
            if (!bank) {
                throw std::runtime_error("sounds: " + why);
            }
            out.sounds = std::make_shared<const ModSoundBank>(std::move(*bank));
        }
    }
    if ((idx == nullptr) != (bag == nullptr)) {
        throw std::runtime_error(idx ? "video.idx: its video.bag isn't there" : "video.bag: its video.idx isn't there");
    }
    if (idx) {
        std::string why = checkSize(DataFile::VideoIdx, idx->bytes);
        if (why.empty()) {
            why = checkSize(DataFile::VideoBag, bag->bytes);
        }
        if (why.empty()) {
            out.images = readModImages(idx->bytes, clientOnly ? std::make_shared<const std::vector<std::uint8_t>>(bag->bytes) : nullptr, why);
        }
        if (!out.images) {
            throw std::runtime_error("video.bag and video.idx: " + why);
        }
        if (!clientOnly && bag) {
            // (The server keeps the index alone; the bag's size checked against it all the same.)
            std::uint64_t end = 0;
            for (const video::BagSegment& s : out.images->segments()) {
                end = s.bagOffset + s.compressedSize;
            }
            if (end != bag->bytes.size()) {
                throw std::runtime_error("video.bag and video.idx: video.bag: its size isn't what its index accounts for");
            }
        }
    }
    for (const DataFileBytes& f : files) {
        if (static_cast<std::size_t>(f.kind) >= kDataFileCount) {
            throw std::runtime_error("a game data file of no known kind");
        }
        if ((clientOnly && !clientReadsDataFile(f.kind)) || isModArtFile(f.kind)) {
            continue;
        }
        // checkDataFile's checks, each file read once: a whole file's reader is its check (the
        // solo numbers' read finds every record a network game's does), an override's structure
        // is checked before it's applied (its END lines: the merge takes a file cut short).
        std::string why = checkSize(f.kind, f.bytes);
        if (why.empty() && isDataPatch(f.kind)) {
            why = checkPatch(f.kind, f.bytes);
            if (why.empty()) {
                why = mergeDataFile(dataTableOf(f.kind), f.bytes, installDir, solo, f.merged, out);
            }
        } else if (why.empty()) {
            why = readWhole(f.kind, f.bytes, solo, out);
        }
        if (!why.empty()) {
            throw std::runtime_error(std::string(dataFileName(f.kind)) + ": " + why);
        }
    }
    return out;
}

std::vector<std::pair<std::string, std::u16string>> modTextsOf(const DataTables& tables)
{
    std::vector<std::pair<std::string, std::u16string>> out;
    std::map<std::string, std::size_t, std::less<>> seen;
    for (const std::string* text : {&tables.languageStrings, &tables.strings}) {
        for (content::StringsPatchLine& l : content::parseStringsPatch(*text)) {
            if ((l.op == content::StringsPatchLine::Set || l.op == content::StringsPatchLine::Add) && seen.emplace(l.label, out.size()).second) {
                out.emplace_back(std::move(l.label), std::move(l.text)); // (a label's first text: the overlay holds one)
            }
        }
    }
    return out;
}

void useAddedTypeBases(const DataTables& tables)
{
    if (tables.things) {
        setAddedTypeBases(tables.addedBases);
    }
}

} // namespace nox::things
