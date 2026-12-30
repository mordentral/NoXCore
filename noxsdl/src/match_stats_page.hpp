// The scoreboard's last page, NoX Core's own: Match Stats, what each player did in this match, from a
// server that sends it (net/match_stats.hpp). A panel over the game with a block for each team (or one
// for everyone), the best of each column in gold, our own row marked, and up to three names at the foot.
// What it shows and where is match_stats_plan.hpp's. It takes no mouse, like the other pages.
#pragma once

#include "match_stats_plan.hpp"
#include "sprite_cache.hpp"
#include "text.hpp"

#include "noxcore/client/world.hpp"
#include "noxcore/strings/string_table.hpp"
#include "noxcore/things/thing_db.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <optional>
#include <string>

namespace noxsdl {

class MatchStatsPage {
public:
    MatchStatsPage(Font* font, Font* large, const nox::strings::StringTable* strings, const nox::things::ThingDb& things)
        : font_(font), large_(large), strings_(strings), things_(things)
    {
    }

    /// What the world doesn't say.
    struct Around {
        std::string mode; ///< the mode's own name (a mod's); empty: the game's name for it
        std::string key;  ///< what turns the page (empty: nothing said)
        float top = 0;    ///< the screen's rows above this one are taken (the map vote's)
        matchstats::Result result; ///< who won, once the match is over
    };
    /// Draws it on a w x h view whose HUD scale is `scale`, for the local player `us`, the time at `frame`.
    void draw(SDL_Renderer* renderer, SpriteCache& sprites, const nox::client::World& world, std::uint16_t us, std::uint32_t frame,
              int w, int h, float scale, const Around& around);

private:
    std::string text(std::string_view id) const;
    matchstats::Game gather(const nox::client::World& world, std::uint16_t us) const;
    std::string teamName(const std::string& told, std::uint8_t color) const;
    /// Who won, in the game's own words where it has them, about `name`.
    std::string resultText(const matchstats::Result& result, const std::string& name) const;
    std::string modeName(std::uint32_t gameFlags) const;

    Font* font_;
    Font* large_;
    const nox::strings::StringTable* strings_;
    const nox::things::ThingDb& things_;
    /// The layout, made again only when something in it changed.
    struct Made {
        matchstats::Game game;
        matchstats::Rect room;
        float scale = 0;
        std::uint32_t faces = 0; ///< (Font::facesSet)
        std::string language;    ///< a word in it
    };
    std::optional<Made> made_;
    matchstats::Layout layout_;
    std::vector<std::optional<std::int64_t>> best_;
};

} // namespace noxsdl
