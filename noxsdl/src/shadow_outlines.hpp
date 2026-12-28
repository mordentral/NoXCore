// Dynamic shadows: the outlines of creatures and tall thin things, for the shadows they throw on the floor.
//
// A barrel's shadow is a wedge as wide as the barrel (light_shadow.hpp's rays). A person's or a tree's is its
// outline: its picture stood up at its feet, turned to face the light and thrown on the floor in perspective
// (lightshadow::throwOutline). A creature's picture is the one of its 8 facings the light sees, so one that
// a light shines on from the side throws its side; near the step from one facing to the next, both are
// mixed. A thing's picture is the same from every side.
//
// Each frame the lights ask for what they see (seenAlong), which gives each thing and facing a place in the
// mask atlas, and draw() draws them there: a pixel for each world unit, from the game's own pictures, less
// the shadow painted into them, all of a player's layers together. The fx_light_shadow shader reads
// the masks' alpha through each light's OutlineTexels.
//
// Which creatures throw one is the occluders' to say (light_occluders.cpp): none that isn't seen.
#pragma once

#include "player_art.hpp"
#include "thing_art.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace noxsdl {

class SpriteCache;
struct Sprite;

/// Whether things of this type throw their outline rather than a wedge: creatures and people, and what's round
/// and much taller than it's wide (trees, torch poles, stalagmites) but doesn't block sight. Of those that
/// castsShadow, and all that castsSlightly (light_occluders.hpp).
bool throwsOutline(const TypeArt& art, SpriteCache& sprites);

class ShadowOutlines {
public:
    /// The atlas's size, pixels.
    static constexpr int kWidth = 2048;
    static constexpr int kHeight = 1024;

    /// How a live thing is drawn this frame.
    struct Look {
        const TypeArt* art = nullptr;
        /// A player's or an NPC's: the body its layers are of (playerLayers). Null: its type's own picture.
        const nox::things::DrawSpec* body = nullptr;
        Pose pose;
        PlayerLook worn;
        float scale = 1; ///< a script mode's draw scale
    };
    /// The scene's live things as they're gone through (liveSprites), in place of the last frame's.
    void clearLooks() { looks_.clear(); }
    void look(std::uint16_t netCode, Look look) { looks_.insert_or_assign(netCode, std::move(look)); }

    /// The frame's outlines, in place of the last's.
    void begin(SpriteCache& sprites);
    /// The number of a live thing's, `lift` over the floor, with `strength` (0 to 1) of its shadow; -1: it isn't drawn.
    /// `lies`: Caster::lies.
    std::int32_t live(std::uint16_t netCode, float lift, float strength = 1, bool lies = false);
    /// How many times its own size it's drawn.
    float scale(std::int32_t outline) const;
    /// And of a thing of the map's, by its picture. (The same for all that look the same: a field of corn has a few.)
    std::int32_t placed(const TypeArt& art, std::int32_t image, float strength = 1);

    /// An outline as a light sees it: one mask, or two mixed.
    struct Seen {
        std::array<SDL_FPoint, 2> feet{}; ///< where its feet are in the atlas, in each
        float blend = 0;                  ///< how much of the second
        float strength = 1;               ///< live()'s
        float left = 0, right = 0, below = 0, top = 0; ///< how far from there they go
        float low = 0; ///< and how far below there its lowest pixel is (in the air: less than 0)

        /// The feet moved down to its lower edge, but for the last bit (Caster::based). How far that is.
        float toBase();
    };
    bool creature(std::int32_t outline) const; ///< or a player
    /// Looked at along (dx, dy) (world units, y down). Nullopt: there's nothing of it, or no room left.
    std::optional<Seen> seenAlong(std::int32_t outline, float dx, float dy);
    /// The masks asked for since begin(), into `atlas` (a render target of its size): before what reads it. `made`: which
    /// atlas it is, for one made anew at the old one's address. (Nothing's drawn if it has just these in it already.)
    void draw(SDL_Renderer* renderer, SDL_Texture* atlas, std::uint64_t made);

private:
    static constexpr std::int32_t kNone = -1;  ///< not asked for yet
    static constexpr std::int32_t kEmpty = -2; ///< nothing to draw, or no room
    struct Subject {
        const Look* look = nullptr;
        std::int32_t image = -1; ///< a map thing's picture
        const TypeArt* art = nullptr;
        float lift = 0;
        float strength = 1;
        bool lies = false;
        std::array<std::int32_t, 9> masks{kNone, kNone, kNone, kNone, kNone, kNone, kNone, kNone, kNone}; ///< by AnimDir
    };
    struct Piece {
        const Sprite* sprite = nullptr;
        SDL_FRect at{}; ///< from the feet
        float low = 1;  ///< of its height, how far down there is something of it
        std::int32_t image = -1; ///< whose picture it is
    };
    struct Mask {
        std::size_t first = 0, count = 0; ///< its pieces
        SDL_Rect place{};                 ///< in the atlas, its margin with it
        SDL_FPoint feet{};
        float left = 0, right = 0, below = 0, top = 0;
        float low = 0;
    };
    std::int32_t maskOf(Subject& subject, std::uint8_t direction);
    /// maskOf's, with a place in the atlas that goes this far from its feet: it's looked at as far as the one it's mixed
    /// with goes, and mustn't show a neighbour there. kNone: there's no room for it.
    std::int32_t roomierMaskOf(Subject& subject, std::uint8_t direction, float left, float right, float below, float top);
    /// A place in the atlas for it, that far from its feet; false: there's no room.
    bool place(Mask& m, float left, float right, float below, float top);
    void addPiece(const Subject& subject, std::int32_t image, bool tinted);
    /// A place of w x h in the atlas, on shelves; nullopt: it's full.
    std::optional<SDL_Point> room(int w, int h);

    SpriteCache* sprites_ = nullptr;
    std::unordered_map<std::uint16_t, Look> looks_;
    std::vector<Subject> subjects_;
    struct SameLook {
        std::size_t operator()(const std::pair<const TypeArt*, std::int32_t>& of) const
        {
            return std::hash<const void*>{}(of.first) ^ static_cast<std::size_t>(of.second) * 0x9E3779B1u;
        }
    };
    std::unordered_map<std::pair<const TypeArt*, std::int32_t>, std::int32_t, SameLook> placed_; ///< the map's, by picture
    std::vector<Piece> pieces_;
    std::vector<Mask> masks_;
    int shelfX_ = 0, shelfY_ = 0, shelfHeight_ = 0;
    /// A picture as it's drawn into the atlas: all that its pixels there go by.
    struct Put {
        std::int32_t image = -1;
        const Sprite* sprite = nullptr;
        SDL_Texture* texture = nullptr;
        SDL_FRect from{}, at{};
        SDL_ScaleMode scale = SDL_SCALEMODE_NEAREST;
        SDL_Rect inside{};
        bool operator==(const Put& o) const;
    };
    std::vector<Put> puts_, drawn_; ///< this frame's, and those in the atlas
    std::uint64_t drawnIn_ = 0;     ///< which atlas that is; 0: none has all of them
};

} // namespace noxsdl
