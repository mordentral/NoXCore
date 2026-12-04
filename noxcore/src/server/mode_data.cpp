// A mode's own game data (mode_data.hpp).
#include "noxcore/server/mode_data.hpp"

#include "noxcore/crypto/sha256.hpp"
#include "noxcore/io/file.hpp"
#include "noxcore/io/zip.hpp"
#include "noxcore/util/text.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <span>
#include <stdexcept>
#include <system_error>

namespace nox::server {

namespace fs = std::filesystem;

namespace {

/// FNV-1a over each file's kind, size, CRC and SHA-256 (and each per-language text's language)
/// (never 0).
std::uint32_t setHash(const std::vector<things::DataFileBytes>& files, const std::vector<ModeData::LanguageFile>& languages)
{
    std::uint32_t h = 2166136261u;
    const auto mix = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            h = (h ^ ((v >> (8 * i)) & 0xFFu)) * 16777619u;
        }
    };
    const auto file = [&](const things::DataFileBytes& f) {
        mix(static_cast<std::uint32_t>(f.kind));
        mix(static_cast<std::uint32_t>(f.bytes.size()));
        mix(f.crc);
        for (const std::uint8_t b : f.digest) {
            h = (h ^ b) * 16777619u;
        }
    };
    for (const auto& f : files) {
        file(f);
    }
    for (const auto& l : languages) {
        for (const char c : l.language) {
            h = (h ^ static_cast<std::uint8_t>(c)) * 16777619u;
        }
        file(l.file);
    }
    return h == 0 ? 1u : h;
}

} // namespace

std::shared_ptr<const ModeData> ModeData::fromFiles(std::vector<things::DataFileBytes> files, std::string& why,
                                                   std::vector<LanguageFile> languages)
{
    why.clear();
    std::ranges::sort(files, {}, &things::DataFileBytes::kind);
    std::size_t total = 0;
    // (Client level 19) The per-language texts, each language once: a client gets one of them.
    std::ranges::sort(languages, {}, &LanguageFile::language);
    if (languages.size() > things::kMaxStringsLanguages) {
        why = "data\\: more than " + std::to_string(things::kMaxStringsLanguages) + " strings.<language>.patch files";
        return nullptr;
    }
    std::size_t mostLanguage = 0;
    for (std::size_t i = 0; i < languages.size(); ++i) {
        LanguageFile& l = languages[i];
        const std::string name = "data\\strings." + l.language + ".patch";
        if (!things::stringsPatchLanguage("strings." + l.language + ".patch") || (i > 0 && languages[i - 1].language == l.language)) {
            why = name + ": not a language's name, or one given twice";
            return nullptr;
        }
        l.file.kind = things::DataFile::StringsLanguage;
        if (std::string bad = things::checkDataFile(l.file.kind, l.file.bytes); !bad.empty()) {
            why = name + ": " + bad;
            return nullptr;
        }
        l.file.crc = io::crc32(l.file.bytes);
        l.file.digest = crypto::sha256(l.file.bytes);
        mostLanguage = std::max(mostLanguage, l.file.bytes.size());
    }
    total += mostLanguage;
    std::shared_ptr<const things::ModSoundBank> sounds;
    // Each table once, whichever form: a whole file's kind and its override's aren't neighbours
    // once sorted (thing.bin 0, modifier.bin 1 ... thing.patch 5), so each table's first is kept.
    std::array<const things::DataFileBytes*, things::kDataFileCount> table{};
    for (auto& f : files) {
        const std::string name(things::dataFileName(f.kind));
        // (A mod's pictures and texts, level 18: each once, as itself.)
        const things::DataFile slot = things::isModArtFile(f.kind) ? f.kind : things::dataTableOf(f.kind);
        const things::DataFileBytes*& first = table[static_cast<std::size_t>(slot)];
        if (first) {
            why = "data\\" + name + ": " + std::string(things::dataFileName(first->kind)) + " is there too (a file's whole form or its override, not both)";
            return nullptr;
        }
        first = &f;
        if (f.kind == things::DataFile::StringsLanguage) {
            why = "data\\strings.<language>.patch: given without its language";
            return nullptr;
        }
        if (f.kind == things::DataFile::Sounds) {
            // (Client level 19) The sounds\ folder's bank: its own cap, not the set's.
            auto bank = things::readModSoundBank(f.bytes, why);
            if (!bank) {
                why = "data\\sounds: " + why;
                return nullptr;
            }
            sounds = std::make_shared<const things::ModSoundBank>(std::move(*bank));
        } else if (std::string bad = things::checkDataFile(f.kind, f.bytes); !bad.empty()) {
            why = "data\\" + name + ": " + bad;
            return nullptr;
        } else {
            total += f.bytes.size();
        }
        f.crc = io::crc32(f.bytes);
        f.digest = crypto::sha256(f.bytes);
    }
    if (total > things::kMaxDataFilesBytes) {
        why = "data\\: over " + std::to_string(things::kMaxDataFilesBytes >> 20) + " MB of files";
        return nullptr;
    }
    // (Client level 18) The mod's pictures: video.bag and video.idx together, the bag's size the
    // index's account of it.
    const auto* idx = table[static_cast<std::size_t>(things::DataFile::VideoIdx)];
    const auto* bag = table[static_cast<std::size_t>(things::DataFile::VideoBag)];
    if ((idx == nullptr) != (bag == nullptr)) {
        why = idx ? "data\\video.idx: its video.bag isn't there" : "data\\video.bag: its video.idx isn't there";
        return nullptr;
    }
    if (idx) {
        try {
            const video::VideoBag index(nullptr, idx->bytes);
            std::uint64_t end = 0;
            for (const video::BagSegment& s : index.segments()) {
                end = s.bagOffset + s.compressedSize;
            }
            if (end != bag->bytes.size()) {
                why = "data\\video.bag: its size isn't what video.idx accounts for";
                return nullptr;
            }
        } catch (const std::exception& ex) {
            why = std::string("data\\video.idx: ") + ex.what();
            return nullptr;
        }
    }
    if (files.empty() && languages.empty()) {
        return nullptr;
    }
    auto out = std::make_shared<ModeData>();
    out->files_ = std::move(files);
    out->languages_ = std::move(languages);
    out->sounds_ = std::move(sounds);
    out->hash_ = setHash(out->files_, out->languages_);
    return out;
}

std::shared_ptr<const ModeData> ModeData::read(const fs::path& dir, std::string& why, std::vector<std::string>* notes)
{
    why.clear();
    std::error_code ec;
    const fs::file_status dirStatus = fs::symlink_status(dir, ec);
    if (ec || !fs::exists(dirStatus)) {
        return nullptr; // (no data\: the install's files, as any mod's)
    }
    if (isLinkStatus(dirStatus) || !fs::is_directory(dirStatus)) {
        why = "data\\ isn't a folder of the mod's own";
        return nullptr;
    }
    const fs::path root = fs::canonical(dir, ec);
    if (ec) {
        why = "data\\ can't be read";
        return nullptr;
    }
    std::vector<things::DataFileBytes> files;
    std::vector<LanguageFile> languages;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        std::string name;
        try {
            name = pathUtf8(e.path().filename());
        } catch (const std::exception&) {
            name = "?";
        }
        const fs::file_status st = e.symlink_status(ec);
        if (ec) {
            ec.clear();
            continue;
        }
        // (Client level 19) Its sounds: the sounds\ folder's WAVs, as one file.
        if (util::equalsNoCase(name, "sounds") && !isLinkStatus(st) && fs::is_directory(st)) {
            things::DataFileBytes f;
            f.kind = things::DataFile::Sounds;
            f.bytes = things::buildModSoundBank(e.path(), why);
            if (!why.empty()) {
                return nullptr;
            }
            if (!f.bytes.empty()) {
                files.push_back(std::move(f));
            } else if (notes) {
                notes->push_back("data\\sounds left out: no .wav file in it");
            }
            continue;
        }
        auto kind = things::dataFileNamed(name);
        std::optional<std::string> language;
        if (!kind && (language = things::stringsPatchLanguage(name))) {
            kind = things::DataFile::StringsLanguage;
        }
        if (!kind) {
            if (notes) {
                notes->push_back("data\\" + name + " left out: not one of the game's data files (thing.bin, modifier.bin, "
                                 "gamedata.bin, monster.bin, soundset.bin, their .patch overrides, video.bag, video.idx, strings.patch, "
                                 "strings.<language>.patch, the sounds folder)");
            }
            continue;
        }
        if (isLinkStatus(st) || !fs::is_regular_file(st) || !resolvesInside(e.path(), root)) {
            why = "data\\" + name + " isn't a file of the mod's own (a link, or a folder)";
            return nullptr;
        }
        const std::uintmax_t size = fs::file_size(e.path(), ec);
        if (ec) {
            why = "data\\" + name + " can't be read";
            return nullptr;
        }
        if (size > things::dataFileMaxBytes(*kind)) {
            why = "data\\" + name + ": over " + std::to_string(things::dataFileMaxBytes(*kind) >> 20) + " MB";
            return nullptr;
        }
        things::DataFileBytes f;
        f.kind = *kind;
        try {
            f.bytes = readFileBytes(e.path());
        } catch (const std::exception&) {
            why = "data\\" + name + " can't be read";
            return nullptr;
        }
        if (language) {
            languages.push_back({std::move(*language), std::move(f)});
        } else {
            files.push_back(std::move(f));
        }
    }
    return fromFiles(std::move(files), why, std::move(languages));
}

const things::DataFileBytes* ModeData::find(things::DataFile kind) const
{
    for (const auto& f : files_) {
        if (f.kind == kind) {
            return &f;
        }
    }
    return nullptr;
}

const things::DataFileBytes* ModeData::find(things::DataFile kind, std::uint32_t crc) const
{
    if (kind == things::DataFile::StringsLanguage) {
        for (const auto& l : languages_) {
            if (l.file.crc == crc) {
                return &l.file;
            }
        }
        return nullptr;
    }
    const things::DataFileBytes* f = find(kind);
    return f && f->crc == crc ? f : nullptr;
}

const things::DataFileBytes* ModeData::languageFile(std::string_view language) const
{
    // Its own language's, else the language's without its region ("pt-br": "pt").
    for (int pass = 0; pass < 2 && !language.empty(); ++pass) {
        for (const auto& l : languages_) {
            if (l.language == language) {
                return &l.file;
            }
        }
        const std::size_t dash = language.find('-');
        if (dash == std::string_view::npos) {
            break;
        }
        language = language.substr(0, dash);
    }
    return nullptr;
}

bool ModeData::clientReads() const
{
    return !languages_.empty() ||
           std::ranges::any_of(files_, [](const things::DataFileBytes& f) { return things::clientReadsDataFile(f.kind); });
}

bool ModeData::needsModSoundLevel() const
{
    return !languages_.empty() ||
           std::ranges::any_of(files_, [](const things::DataFileBytes& f) { return things::isModSoundsOrLanguageFile(f.kind); });
}

std::size_t ModeData::bytes() const noexcept
{
    std::size_t n = 0;
    for (const auto& f : files_) {
        n += f.bytes.size();
    }
    for (const auto& l : languages_) {
        n += l.file.bytes.size();
    }
    return n;
}

things::DataTables ModeData::tables(bool solo, const fs::path& installDir) const
{
    return things::readDataTables(files_, solo, installDir);
}

HostTables hostTables(const ModeData* modeData, bool solo, const fs::path& gameDir, const InstallTables* install)
{
    HostTables out;
    std::optional<things::DataTables> mod;
    if (modeData) {
        mod = modeData->tables(solo, gameDir); // (throws: a file that won't read, an override that won't apply)
        out.merged = mod->merged;
    }
    const bool modThings = mod && mod->things;
    // (Each the mod's; else, without the install's given, its file's; else in a mod's game a copy
    // of the install's, so every table the game reads is its own.)
    if (modThings) {
        out.things = std::move(*mod->things);
    } else if (!install) {
        out.things = things::loadThingDb(gameDir / "thing.bin");
    } else if (mod) {
        out.things = *install->things;
    }
    if (mod && mod->modifiers) {
        out.modifiers = std::move(*mod->modifiers);
    } else if (!install) {
        if (fs::exists(resolveNoCase(gameDir / "modifier.bin"))) {
            out.modifiers = things::loadModifierDb(gameDir / "modifier.bin");
        }
    } else if (mod && install->modifiers) {
        out.modifiers = *install->modifiers;
    }
    if (mod && mod->gameData) {
        out.gameData = std::move(*mod->gameData);
    } else if (!install) {
        // (No game runs without the game's numbers: a missing gamedata.bin stops it as a missing
        // thing.bin does.)
        out.gameData = things::loadGameData(gameDir / "gamedata.bin");
    } else if (mod) {
        out.gameData = *install->gameData;
    }
    if (mod && mod->monsters) {
        out.monsters = std::move(*mod->monsters); // (read for this game's numbers: `solo`)
    } else if (fs::exists(resolveNoCase(gameDir / "monster.bin"))) {
        out.monsters = things::loadMonsterDb(gameDir / "monster.bin", solo);
    }
    if (out.monsters) {
        const things::ThingDb& types = out.things ? *out.things : *install->things;
        // A creature's record a mod's monster.patch added (NEW) is for a type of the game's: one
        // that isn't refuses the game (a record nothing could be made with is a mistake, not a note).
        for (const std::string& name : mod ? std::span<const std::string>(mod->addedMonsters) : std::span<const std::string>()) {
            if (!types.findThing(name)) {
                throw std::runtime_error("monster.patch: NEW " + name + ": thing.bin has no such type (a new creature's type comes from thing.patch's NEW)");
            }
        }
        // And a missile it gave a creature (or a NEW one has) is a type of it (the game's reader
        // gives up on the whole file at one that isn't; the install's own are let go, noted).
        for (const std::string& name : mod ? std::span<const std::string>(mod->patchedMissiles) : std::span<const std::string>()) {
            if (const things::MonsterDef* def = out.monsters->find(name); def && !def->missile.empty() && !types.findThing(def->missile)) {
                throw std::runtime_error("monster.patch: " + name + ": MISSILE_NAME " + def->missile + ": thing.bin has no such type");
            }
        }
        out.monsters->keepThingTypes(types);
    }
    if (mod && mod->soundSets) {
        out.soundSets = std::move(*mod->soundSets);
    } else if (fs::exists(resolveNoCase(gameDir / "soundset.bin"))) {
        out.soundSets = things::loadSoundSets(gameDir / "soundset.bin");
    }
    if (modThings) {
        // (things::useAddedTypeBases' for a set with a thing table: its table moved out above.)
        things::setAddedTypeBases(std::move(mod->addedBases));
        out.addedBases = true;
    }
    return out;
}

} // namespace nox::server
