// A mod's own game data on noxcore.exe's side (game_data_swap.hpp).
#include "game_data_swap.hpp"

#include "app.hpp"
#include "audio.hpp"
#include "local_host.hpp"
#include "spell_chant.hpp"

#include "noxcore/audio/sound_names.hpp"
#include "noxcore/bot/bot.hpp"
#include "noxcore/content/content_pack.hpp"
#include "noxcore/content/csf_document.hpp"
#include "noxcore/strings/l10n.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <exception>
#include <span>

namespace noxsdl {

namespace {

/// What was made from the app's tables, made afresh from them as they now are.
void remakeFromTables(App& app)
{
    if (app.art) {
        app.art->reset();
    }
    app.newPlayerArt = {};
    app.skullArt = {};
    app.crownArt = {};
    app.flagArt = {};
    app.glyphArt = {};
    if (app.effects) {
        app.effects->tablesChanged(); // (its images and spark types point into the tables that go)
    }
    if (app.hud) {
        app.hud->tablesChanged();
    }
    if (app.minimap) {
        app.minimap->tablesChanged();
    }
    app.spellLimits.tablesChanged();
    app.view3d.tablesChanged();
    if (app.chant) {
        app.chant = std::make_unique<SpellChant>(app.things);
    }
    if (!app.loopSounds.empty()) {
        // Each type's AUDIOLOOP sound by type id (ids count from 1), as at start-up (client level
        // 19: a mod's own sound, mod:<name>, too).
        app.loopSounds.assign(app.things.things.size() + 1, 0);
        for (std::size_t i = 0; i < app.things.things.size(); ++i) {
            if (const auto loop = app.things.things[i].lastAttribute("AUDIOLOOP")) {
                app.loopSounds[i + 1] = nox::things::isModSoundName(*loop) ? (app.modSounds ? app.modSounds->number(*loop).value_or(0) : 0u)
                                                                           : nox::audio::soundId(*loop).value_or(0);
            }
        }
    }
    if (app.inventory) {
        app.inventory->retypeBottles(); // (the meters' potions and food by name: a whole thing.bin's numbers may differ)
    }
    if (!app.localBots.squad) {
        app.localBots.kinds.reset(); // (the bots' item kinds by type id: made again from these when bots are next asked for)
    }
    if (app.editor) {
        app.editor->gameDataChanged();
    }
}

/// The install's tables back in the app's place, if a mod's are there (`bases`: and the content
/// packs' added types again, whenever they aren't the process's).
void restoreInstall(App& app, bool bases)
{
    const bool basesOff = bases && nox::things::addedTypeBases() != nox::content::newThingTypes().bases;
    if (!app.installTables && !basesOff) {
        return;
    }
    LocalHost::finishRetired(0); // (a host that left its game may read the app's tables, and the added types, still)
    if (bases) {
        nox::things::setAddedTypeBases(nox::content::newThingTypes().bases); // (the content packs' again, as at start-up)
    }
    if (!app.installTables) {
        return;
    }
    if (app.editor) {
        app.editor->gameDataChanging(); // (its workers read the tables)
    }
    app.things = std::move(app.installTables->things);
    app.modifiers = std::move(app.installTables->modifiers);
    app.gameData = std::move(app.installTables->gameData);
    app.installTables.reset();
    app.gameDataHash = 0;
    // (Client level 18) The mod's own pictures and texts go with its tables.
    if (app.sprites) {
        app.sprites->setModImages(nullptr);
    }
    if (app.strings) {
        for (const auto& [label, text] : app.modStrings) {
            app.strings->clearOverlay(label);
        }
    }
    app.modStrings.clear();
    app.modSounds.reset();
    remakeFromTables(app);
    if (app.audio) {
        app.audio->useGameSounds(app.things, {}); // (the install's sound events, if a mod's thing.bin's were the game's)
        app.audio->useModSounds({});
    }
    SDL_Log("game data: the install's again");
}

} // namespace

std::string useGameData(App& app, std::uint32_t hash, const std::vector<nox::things::DataFileBytes>& files)
{
    if (app.gameDataHash == hash && app.installTables) {
        return {}; // (this set's already the app's)
    }
    nox::things::DataTables tables;
    try {
        tables = nox::things::readDataTables(files, false, app.gameDir, true); // (its overrides over our install's files: checked against the host's)
    } catch (const std::exception& ex) {
        return ex.what();
    }
    if (app.host && !app.host->modeData()) {
        return NOX_TR("game.data.hosting_other", "another game is hosted here"); // (its server reads the app's tables)
    }
    LocalHost::finishRetired(0); // (a host that left its game may read the app's tables still)
    restoreInstall(app, false); // (the added types: this set's, below; a game we host has them already)
    if (app.editor) {
        app.editor->gameDataChanging();
    }
    auto install = std::make_unique<App::InstallTables>();
    install->things = std::move(app.things);
    install->modifiers = std::move(app.modifiers);
    install->gameData = std::move(app.gameData);
    // Each file the set has in place of the install's; the others a copy of the install's.
    app.things = tables.things ? std::move(*tables.things) : install->things;
    app.modifiers = tables.modifiers ? std::move(*tables.modifiers) : install->modifiers;
    app.gameData = tables.gameData ? std::move(*tables.gameData) : install->gameData;
    app.installTables = std::move(install);
    app.gameDataHash = hash;
    // (Client level 18) The mod's own pictures (numbered after the game's), and its texts over
    // nox.csf for the game.
    if (app.sprites) {
        app.sprites->setModImages(tables.images);
    }
    // (Level 19: our language's texts first, strings.patch's for the labels they lack.)
    app.modStrings = nox::things::modTextsOf(tables);
    if (!app.modStrings.empty()) {
        applyModStrings(app);
    }
    // (Client level 19) The mod's own sounds, decoded once here (their sizes bounded as read).
    // (Each at its volume and range, its mod's sounds.txt's.)
    std::vector<nox::audio::SamplePtr> sounds;
    std::vector<nox::audio::SoundEngine::ModSoundLevel> levels;
    if (tables.sounds && app.audio) {
        const auto bank = std::ranges::find(files, nox::things::DataFile::Sounds, &nox::things::DataFileBytes::kind);
        for (const nox::things::ModSoundEntry& e : tables.sounds->sounds) {
            levels.push_back({e.settings.volume, e.settings.range});
            try {
                sounds.push_back(std::make_shared<const nox::audio::Pcm>(
                    nox::things::decodeModSound(std::span<const std::uint8_t>(bank->bytes).subspan(e.offset, e.size))));
            } catch (const std::exception& ex) {
                SDL_Log("game data: the mod's sound %s can't be played: %s", e.name.c_str(), ex.what());
                sounds.push_back(nullptr); // (its number kept: it plays nothing)
            }
        }
    }
    app.modSounds = tables.sounds;
    nox::things::useAddedTypeBases(tables); // (the mod's new types' stock types, for this game; a whole thing.bin's: none)
    remakeFromTables(app);
    if (app.audio) {
        app.audio->useGameSounds(app.things, files); // (a whole thing.bin's AUD and AVNT, as GAME.EXE reads its own file's)
        app.audio->useModSounds(std::move(sounds), levels);
    }
    SDL_Log("game data: this game's mod's own (%zu files) in place of the install's", files.size());
    return {};
}

void applyModStrings(App& app)
{
    if (!app.strings) {
        return;
    }
    for (const auto& [label, text] : app.modStrings) {
        app.strings->setOverlay(label, text);
    }
}

void useInstallData(App& app)
{
    restoreInstall(app, true);
}

} // namespace noxsdl
