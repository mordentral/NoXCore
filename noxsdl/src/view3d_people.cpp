// The 3D view's players, those drawn as players, and creatures (view3d.hpp): which layers of the pack's figure one wears,
// what its joints do in this moment of its animation, and where it stands; view3d_figures.hpp draws it. A creature's
// figure goes by its thing's name and is all its layers (those meant for this clip); its clip and key are the state and frame of the picture it's drawn
// with, so a blow lands when it does in the 2D view.
//
// Others stand where their pictures do and turn to the way the game has them facing, over a moment. Our own body stands
// under the eye: turned with the view, moved level so that its neck stays a little behind the eye whatever it does, its
// head only in its shadow. The game's moves are made to be seen from above, the hands well below where we look: the arms
// come up with the view, as much as the action they're in needs (armsUp_), in the view only, never in the shadow.
#include "view3d.hpp"
#include "view3d_figures.hpp"
#include "effects.hpp"
#include "player_art.hpp"

#include "noxcore/things/draw.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>

namespace noxsdl {

namespace {

using Figure = AssetPack::Figure;
using Matrix = ModelStore::Matrix;
using Local = std::array<float, 7>; // a turn (x y z w) and a place

constexpr float kPi = std::numbers::pi_v<float>;
// Things that show somebody in an action of theirs: whose figure does it, how, and which way (an AnimDir).
struct Act {
    std::string_view thing, who, clip;
    std::uint8_t direction, then; ///< then: from picture `turns` on
    float turns, pictures;        ///< pictures: how many of them its action takes
};
constexpr Act kActs[] = {
    {"WhiteWizardTalk1", "WizardWhite", "IDLE", 6, 6, 0, 8},
    {"WhiteWizardTalk2", "WizardWhite", "IDLE", 7, 7, 0, 8},
    {"WhiteWizardTalk3", "WizardWhite", "IDLE", 5, 5, 0, 8},
    {"HorrendousDying", "Horrendous", "DIE", 7, 5, 14, 30}, // (he turns as he goes down, and lies with his head to the west)
};
constexpr std::uint8_t kOneWay = 8; // who has one picture for all facings (one lying wounded) lies as it shows: to the south-east
// A layer's colours by its zones' byte: 0 its own, 2 to 7 the materials' slots 1 to 6.
// Steel is one steel here, on the body, in the hand and on the floor: the greyer of the game's two metals as the bluer.
constexpr std::array<std::uint8_t, 3> kWarmSteel{191, 191, 172}, kSteel{172, 182, 191};
decltype(FigurePass::Piece::dyes) dyesOf(const SpriteCache::Materials& m)
{
    decltype(FigurePass::Piece::dyes) out{{{255, 255, 255}, {255, 255, 255}, m[1], m[2], m[3], m[4], m[5], m[6]}};
    std::ranges::replace(out, kWarmSteel, kSteel);
    return out;
}
constexpr double kBlend = 2;        // game frames from one action's pose into the next's
constexpr float kNeckBehind = 4.5f; // our own neck behind the eye
constexpr float kHandsAt = -20;     // our arms come up till the higher hand is so many degrees from the neck, over an action
constexpr float kHandsLow = -30;    // (while both are lower than that they come up more)
constexpr float kArmsMost = 62;     // but no more than this,
constexpr float kArmsLeast = -22;   // nor less (arms held out at the height of the eye come down),
constexpr float kArmsOut = 8;       // and they're so far forward,
constexpr float kArmsDown = 3;      // and down, of where they are: all of it less the further down we look

// A weapon of ours while nothing is done with it: carried at the right, its end up, out of the middle of the view. (The game's
// walk swings it from side to side before us, and standing it points across.)
constexpr std::string_view kCarrying[] = {"IDLE", "GREAT_SWORD_IDLE", "WALK", "RUN", "SNEAK", "JUMP"};
constexpr float kCarrySway = 0.12f;                  // what's left of the walk's swing
constexpr std::array<float, 3> kCarryAt{-11, -8.5f, 7}; // the hand from the neck (as high as that is standing: the eye stays there): the right is -X
constexpr float kCarryTurn = 32, kCarryTurnBoth = 16; // degrees to the right: by one hand, by both (a great sword)
constexpr float kCarryTo = 8, kCarryFrom = 22;       // how fast it comes there and leaves it for a blow, a second

/// `t` of the way from a to b, the shorter way round.
Local between(const Local& a, const Local& b, float t)
{
    Local out;
    float dot = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        dot += a[i] * b[i];
    }
    const float sign = dot < 0 ? -1.0f : 1.0f;
    float length = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        out[i] = a[i] + (b[i] * sign - a[i]) * t;
        length += out[i] * out[i];
    }
    length = std::sqrt(std::max(length, 1e-12f));
    for (std::size_t i = 0; i < 4; ++i) {
        out[i] /= length;
    }
    for (std::size_t i = 4; i < 7; ++i) {
        out[i] = a[i] + (b[i] - a[i]) * t;
    }
    return out;
}

Matrix matrixOf(const Local& l)
{
    const auto [x, y, z, w, px, py, pz] = l;
    Matrix out;
    out.m = {1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), px,
             2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), py,
             2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), pz};
    return out;
}

/// The pack's clip for a player's state, or the nearest it has.
int clipOf(const Figure& g, std::uint8_t state)
{
    const auto find = [&](std::string_view name) { return g.clip(name); };
    using nox::things::kPlayerStates;
    if (state >= kPlayerStates.size()) {
        return find("IDLE");
    }
    const std::string_view name = kPlayerStates[state];
    if (const int own = find(name); own >= 0) {
        return own;
    }
    static constexpr std::pair<std::string_view, std::string_view> kLike[] = {
        {"RUNNING_JUMP", "JUMP"}, {"WALK_AND_DRAG", "WALK"}, {"CONCENTRATE", "CAST_SPELL"}, {"GREAT_SWORD_PARRY", "GREAT_SWORD_BLOCK_DOWN"},
        {"RECOIL_FORWARD", "RECOIL"}, {"RECOIL_BACKWARD", "RECOIL"}, {"RECOIL_SHIELD", "RAISE_SHIELD"}, {"ELECTROCUTED", "ELECTRIC_ZAP"},
        {"DUST", "DEAD"}, {"FALL", "DIE"}, {"TRIP", "DIE"}};
    for (const auto& [missing, like] : kLike) {
        if (missing == name) {
            return find(like);
        }
    }
    return find("IDLE");
}

/// Where in a track a key stands: the two samples and how far between.
struct At {
    std::size_t a = 0, b = 0;
    float t = 0;
};
At sampleAt(float key, const Figure::Clip& c, std::size_t samples)
{
    float at = std::max(key, 0.0f);
    if (c.loop && c.keys > 0) {
        at = std::fmod(at, static_cast<float>(c.keys));
    }
    at = std::min(at * static_cast<float>(c.perKey), static_cast<float>(samples - 1));
    const auto whole = static_cast<std::size_t>(at);
    return {whole, std::min(whole + 1, samples - 1), at - static_cast<float>(whole)};
}

/// Where a loop at its own pace stands at a time (seconds), each creature a little further on than the next.
At paceAt(double time, std::uint32_t whose, const Figure::Clip& c, std::size_t samples)
{
    const double turns = time / c.seconds + (whose * 7 % 16) / 16.0;
    const float at = static_cast<float>(turns - std::floor(turns)) * static_cast<float>(samples - 1);
    const auto whole = std::min(static_cast<std::size_t>(at), samples - 1);
    return {whole, std::min(whole + 1, samples - 1), at - static_cast<float>(whole)};
}

/// The map's angle (degrees, 0 east, clockwise) of an AnimDir.
float angleOf(std::uint8_t direction)
{
    static constexpr float kAngles[9] = {225, 270, 315, 180, 90, 0, 135, 90, 45};
    return kAngles[direction < 9 ? direction : 4];
}

float turned(float from, float to)
{
    return std::remainder(to - from, 360.0f);
}

} // namespace

void View3D::notePerson(std::vector<MapView::SceneSprite>& out, std::size_t from, std::uint16_t netCode, std::uint8_t direction, const std::vector<PlayerLayer>& layers,
                        const std::vector<SpriteCache::Materials>& materials, PersonIs is)
{
    if (!drawsWorld() || layers.empty() || from >= out.size() || !assets_) {
        return;
    }
    PersonNote note;
    note.who = static_cast<std::int16_t>(assets_->figure("Player"));
    if (note.who < 0) {
        return;
    }
    note.netCode = netCode;
    note.direction = direction;
    note.is = is;
    const PlayerLayer& body = layers.front();
    note.state = body.state;
    note.key = static_cast<float>(body.frame);
    if (body.nextPhase > 0) {
        // (Round from the last to the first: on past the end, where the clip meets its beginning.)
        const int step = static_cast<int>(body.nextFrame) - static_cast<int>(body.frame);
        note.key += step < -1 ? body.nextPhase : static_cast<float>(step) * body.nextPhase;
    }
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const PlayerLayer& l = layers[i];
        const int bit = l.bit ? std::countr_zero(l.bit) : 0;
        note.worn.push_back({l.source, static_cast<std::uint8_t>(bit), materials[i]});
    }
    if (is.quiver && std::ranges::none_of(layers, [](const PlayerLayer& l) { return l.source == LayerSource::Weapon && l.bit == kQuiverBit; })) {
        note.worn.push_back({LayerSource::Weapon, static_cast<std::uint8_t>(std::countr_zero(kQuiverBit)), *is.quiver});
    }
    const auto index = static_cast<std::int32_t>(people_.size());
    people_.push_back(std::move(note));
    for (std::size_t i = from; i < out.size(); ++i) {
        out[i].person = index;
    }
}

const View3D::Cast& View3D::castOf(std::uint16_t type, const TypeArt& art)
{
    if (casts_.empty()) {
        casts_.emplace_back().clips.fill(-1);
    }
    if (type >= castOfType_.size()) {
        castOfType_.resize(type + std::size_t{1}, -1);
    }
    std::int16_t& at = castOfType_[type];
    if (at < 0) {
        at = 0;
        const auto acts = std::ranges::find(kActs, art.name, &Act::thing);
        if (acts != std::end(kActs)) {
            const int who = assets_->figure(acts->who);
            const int clip = who >= 0 ? assets_->figures()[static_cast<std::size_t>(who)].clip(acts->clip) : -1;
            if (clip >= 0) {
                at = static_cast<std::int16_t>(casts_.size());
                Cast& cast = casts_.emplace_back();
                cast.who = static_cast<std::int16_t>(who);
                cast.clips.fill(-1);
                cast.clips[0] = static_cast<std::int16_t>(clip);
                cast.acts = static_cast<std::int8_t>(acts - std::begin(kActs));
            }
            return casts_[static_cast<std::size_t>(at)];
        }
        // (Its name, or the player's: no creature has that.)
        if (const int who = assets_->figure(art.name); who >= 0) {
            at = static_cast<std::int16_t>(casts_.size());
            const Figure& g = assets_->figures()[static_cast<std::size_t>(who)];
            Cast cast;
            cast.who = static_cast<std::int16_t>(who);
            for (std::size_t s = 0; s < cast.clips.size(); ++s) {
                cast.clips[s] = static_cast<std::int16_t>(g.clip(nox::things::kMonsterStates[s]));
                const auto& state = art.draw.monsterStates[s];
                const std::size_t frames = state ? state->animation.directions[0].size() : 0;
                const auto same = [](const nox::things::ImageRef& a, const nox::things::ImageRef& b) { return a.index == b.index && a.name == b.name; };
                if (frames > 0 && std::ranges::all_of(state->animation.directions, [&](const auto& d) { return std::ranges::equal(d, state->animation.directions[0], same); })) {
                    cast.oneWay |= static_cast<std::uint16_t>(1u << s);
                }
                if (debugPeople_ && frames > 0 && (cast.clips[s] < 0 || g.clips[static_cast<std::size_t>(cast.clips[s])].keys != frames)) {
                    SDL_Log("view3d: %s %s: %zu pictures, %d keys", art.name.c_str(), nox::things::kMonsterStates[s].data(), frames,
                            cast.clips[s] < 0 ? 0 : g.clips[static_cast<std::size_t>(cast.clips[s])].keys);
                }
            }
            casts_.push_back(cast);
        }
    }
    return casts_[static_cast<std::size_t>(at)];
}

void View3D::noteCreature(std::vector<MapView::SceneSprite>& out, std::size_t at, std::uint16_t netCode, std::uint16_t type, std::uint8_t direction, const TypeArt& art,
                          const Pose& pose, const nox::things::ImageRef* image, const FrameBlend& blend, const SpriteCache::Materials* dyes, PersonIs is)
{
    if (!drawsWorld() || !assets_ || assets_->figures().empty() || at >= out.size() || pose.animState >= nox::things::kMonsterStates.size()) {
        return;
    }
    const Cast& cast = castOf(type, art);
    const auto& state = art.draw.monsterStates[pose.animState];
    if (cast.who < 0 || cast.clips[pose.animState] < 0 || !state) {
        return;
    }
    // The picture's number among its action's, whichever way it faces.
    const auto& pictures = state->animation.directions[directionSlot(pose.direction)];
    if (image < pictures.data() || image >= pictures.data() + pictures.size()) {
        return;
    }
    PersonNote& note = people_.emplace_back();
    note.netCode = netCode;
    note.who = cast.who;
    note.creature = true;
    note.direction = cast.oneWay >> pose.animState & 1 ? kOneWay : direction;
    note.state = pose.animState;
    note.clip = cast.clips[pose.animState];
    note.is = is;
    if (dyes) {
        note.dyes = *dyes;
    } else {
        note.dyes.fill({255, 255, 255});
    }
    const auto frame = image - pictures.data();
    note.key = static_cast<float>(frame);
    if (blend.next && blend.phase > 0) {
        // (Round from the last to the first: on past the end, where the clip meets its beginning.)
        const auto step = blend.next - pictures.data() - frame;
        const bool round = state->animation.playback == nox::things::AnimPlayback::Loop && step < 0;
        note.key += round ? blend.phase : static_cast<float>(step) * blend.phase;
    }
    out[at].person = static_cast<std::int32_t>(people_.size() - 1);
}

void View3D::noteSummons(std::vector<MapView::SceneSprite>& out, const Effects& effects)
{
    for (const auto& m : effects.summons_) {
        const TypeArt* const art = m.ghostAt >= 0 ? effects.art_.get(m.typeId) : nullptr;
        if (!art) {
            continue;
        }
        Pose pose;
        pose.direction = m.direction;
        pose.animState = Effects::kGhostState;
        // (No net code of its own yet: one that's no creature's.)
        noteCreature(out, static_cast<std::size_t>(m.ghostAt), static_cast<std::uint16_t>(0x8000 | m.id), m.typeId, m.direction, *art, pose, m.ghostImage, {}, nullptr, {});
    }
}

void View3D::noteActor(std::vector<MapView::SceneSprite>& out, std::size_t at, std::uint16_t netCode, std::uint16_t type, const TypeArt& art,
                       const nox::things::ImageRef* image, const FrameBlend& blend)
{
    if (art.draw.animations.empty() || !drawsWorld() || !assets_ || assets_->figures().empty() || at >= out.size()) {
        return;
    }
    const Cast& cast = castOf(type, art);
    if (cast.acts < 0) {
        return;
    }
    const auto& pictures = art.draw.animations.front().frames;
    if (image < pictures.data() || image >= pictures.data() + pictures.size()) {
        return;
    }
    const Act& act = kActs[static_cast<std::size_t>(cast.acts)];
    const Figure::Clip& clip = assets_->figures()[static_cast<std::size_t>(cast.who)].clips[static_cast<std::size_t>(cast.clips[0])];
    const auto frame = static_cast<float>(image - pictures.data()) + (blend.next && blend.next > image ? blend.phase : 0.0f);
    PersonNote& note = people_.emplace_back();
    note.netCode = netCode;
    note.who = cast.who;
    note.creature = true;
    note.clip = cast.clips[0];
    note.direction = frame < act.turns ? act.direction : act.then;
    note.key = std::min(frame / act.pictures, 1.0f) * static_cast<float>(std::max<int>(clip.keys, 1) - 1);
    note.dyes.fill({255, 255, 255});
    out[at].person = static_cast<std::int32_t>(people_.size() - 1);
}

void View3D::noteItem(std::vector<MapView::SceneSprite>& out, std::size_t at, std::uint16_t type, const TypeArt& art, const SpriteCache::Materials* dyes)
{
    if (!drawsWorld() || !assets_ || at >= out.size()) {
        return;
    }
    if (type >= liesOfType_.size()) {
        liesOfType_.resize(type + std::size_t{1}, -2);
    }
    std::int16_t& layer = liesOfType_[type];
    if (layer == -2) {
        layer = -1;
        if (const int ground = assets_->figure("Ground"); ground >= 0) {
            const auto& layers = assets_->figures()[static_cast<std::size_t>(ground)].layers;
            if (const auto it = std::ranges::find(layers, art.name, &Figure::Layer::name); it != layers.end()) {
                layer = static_cast<std::int16_t>(it - layers.begin());
            }
        }
    }
    if (layer < 0) {
        return;
    }
    PersonNote& note = people_.emplace_back();
    note.lies = layer;
    if (dyes) {
        note.dyes = *dyes;
    } else {
        note.dyes.fill({255, 255, 255});
    }
    out[at].person = static_cast<std::int32_t>(people_.size() - 1);
}

bool View3D::liesReady(const MapView::SceneSprite& e) const
{
    const std::int16_t layer = e.person >= 0 ? people_[static_cast<std::size_t>(e.person)].lies : std::int16_t{-1};
    return layer >= 0 && figures_ && store_->ready(assets_->figures()[static_cast<std::size_t>(assets_->figure("Ground"))].layers[static_cast<std::size_t>(layer)].mesh);
}

void View3D::addLying(const MapView::SceneSprite& e, std::uint8_t alpha)
{
    PersonNote& note = people_[static_cast<std::size_t>(e.person)];
    const Figure::Layer& l = assets_->figures()[static_cast<std::size_t>(assets_->figure("Ground"))].layers[static_cast<std::size_t>(note.lies)];
    const AssetPack::Mesh& mesh = assets_->meshes()[l.mesh];
    FigurePass::Piece piece;
    piece.mesh = l.mesh;
    piece.highlight = l.highlight;
    piece.power = l.power;
    piece.tint = l.tint;
    piece.dyes = dyesOf(note.dyes);
    const Over on = over(e.lightX, e.lightY);
    const float x = e.lightX + on.x, y = e.lightY + on.y, z = e.sightZ + on.up;
    FigurePass::Person person;
    Matrix as; // (its places in the pack are where it lies)
    as.m = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    person.castJoints = person.joints = figures_->addJoints({&as, 1}, {});
    person.at = Matrix::stood(x, y, z, 0, e.scale);
    person.alpha = static_cast<float>(alpha) / 255;
    if (e.light) {
        person.light = *e.light;
    }
    if (!shadowsOn_ && alpha == 255) {
        person.flat = on.up + 0.3f; // (just over the floor)
        person.fall = shadowFall(note.creature);
    }
    note.figure = static_cast<std::int32_t>(figures_->add(person, {&piece, 1}));
    note.x = x;
    note.y = y;
    note.drawn = 1;
    if (!shadowsOn_) {
        store_->wantLight(x, y, 30);
    }
    if (alpha < 128 || !e.sightArt || !interactiveType(*e.sightArt)) {
        return;
    }
    AssetPack::Variant size;
    size.size = e.scale;
    SDL_FPoint foot[4];
    footprint(mesh, size, x, y, 0, 6, foot);
    if (const auto t = rayPrism(foot, 4, z, z + std::max(mesh.hi[1] * e.scale, 12.0f)); t && *t < pickDepth_) {
        pickDepth_ = *t;
        pick_ = SDL_FPoint{e.lightX, e.lightY};
        pickThing_ = true;
    }
}

// Our weapon at our side (kCarrying): the arm's joints put there, as far as it has got to by now, 0 to 1.
float View3D::carry(std::string_view action, bool fresh)
{
    const Figure& g = assets_->figures()[static_cast<std::size_t>(player_)];
    bool holds = false, both = false;
    for (const WornNow& w : wornNow_) {
        const std::string_view name = g.layers[static_cast<std::size_t>(w.layer)].name;
        // (What's shot or thrown stays as the game has it.)
        if (w.weapon && !name.ends_with("BOW") && name != "QUIVER" && name != "CHAKRAM" && name != "SHURIKEN" && !name.ends_with("SHIELD")) {
            holds = true;
            both = both || name == "GREAT_SWORD";
        }
    }
    const bool now = holds && std::ranges::find(kCarrying, action) != std::end(kCarrying);
    carryNow_ = fresh ? (now ? 1.0f : 0.0f) : carryNow_ + ((now ? 1.0f : 0.0f) - carryNow_) * (1 - std::exp(-frameDt_ * (now ? kCarryTo : kCarryFrom)));
    const int hand = figureHands_[1], neck = figureNeck_;
    const auto rest = std::ranges::find(g.clips, both ? std::string_view("GREAT_SWORD_IDLE") : std::string_view("IDLE"), &Figure::Clip::name);
    if (carryNow_ < 0.004f || !holds || hand < 0 || rest == g.clips.end()) {
        return holds ? carryNow_ : 0.0f;
    }
    const float much = carryNow_ * carryNow_ * (3 - 2 * carryNow_);
    // As it's held standing (the whole body so: a run leans it forward), from the neck; the hand's swing is what's left of the walk.
    carried_.resize(g.joints.size());
    for (std::size_t j = 0; j < g.joints.size(); ++j) {
        const Matrix here = matrixOf(g.samples[rest->track + j]);
        const int up = g.joints[j].parent;
        carried_[j] = up >= 0 ? carried_[static_cast<std::size_t>(up)].after(here) : here;
    }
    const auto& from = globals_[static_cast<std::size_t>(neck)].m;
    const auto stood = carried_[static_cast<std::size_t>(neck)].m, held = carried_[static_cast<std::size_t>(hand)].m;
    const auto& swung = globals_[static_cast<std::size_t>(hand)].m;
    std::array<float, 3> to{};
    for (std::size_t k = 0; k < 3; ++k) {
        const std::size_t at = 4 * k + 3;
        to[k] = (k == 1 ? stood[at] : from[at]) + kCarryAt[k] + kCarrySway * std::clamp((swung[at] - from[at]) - (held[at] - stood[at]), -10.0f, 10.0f);
    }
    const float turn = (both ? kCarryTurnBoth : kCarryTurn) * kPi / 180, c = std::cos(turn), s = std::sin(turn);
    // (About the hand's upright, forward to the right.)
    Matrix put;
    put.m = {c, 0, -s, to[0] - held[3] * c + held[11] * s, 0, 1, 0, to[1] - held[7], s, 0, c, to[2] - held[3] * s - held[11] * c};
    for (std::size_t j = 0; j < g.joints.size(); ++j) {
        if (both ? figureArms_[j] > 0 : static_cast<bool>(figureRight_[j])) {
            const Matrix there = put.after(carried_[j]);
            for (std::size_t k = 0; k < 12; ++k) {
                globals_[j].m[k] += (there.m[k] - globals_[j].m[k]) * much;
            }
        }
    }
    return much;
}

void View3D::beginPeople()
{
    ownDrawn_ = false;
    if (store_ && assets_ && !assets_->figures().empty() && !figuresTried_) {
        figuresTried_ = true;
        figures_ = FigurePass::create(*store_);
        store_->setFigures(figures_.get());
        figureClips_.clear();
        figureLayers_.clear();
        player_ = assets_->figure("Player");
    }
    if (figures_ && player_ >= 0 && figureClips_.empty()) {
        const Figure& g = assets_->figures()[static_cast<std::size_t>(player_)];
        for (std::size_t s = 0; s < nox::things::kPlayerStates.size(); ++s) {
            figureClips_.push_back(clipOf(g, static_cast<std::uint8_t>(s)));
        }
        const auto layer = [&](std::string_view name) {
            const auto it = std::ranges::find(g.layers, name, &Figure::Layer::name);
            figureLayers_.push_back(it != g.layers.end() ? static_cast<int>(it - g.layers.begin()) : -1);
        };
        std::ranges::for_each(nox::things::kArmorParts, layer);
        std::ranges::for_each(nox::things::kWeaponParts, layer);
        const auto joint = [&](std::string_view name) {
            const auto it = std::ranges::find(g.joints, name, &Figure::Joint::name);
            return it != g.joints.end() ? static_cast<int>(it - g.joints.begin()) : -1;
        };
        figureNeck_ = joint("neck");
        figureChest_ = joint("chest");
        figureKinds_.clear();
        for (const Figure::Layer& l : g.layers) {
            figureKinds_.push_back(worn::kindOf(l.name));
        }
        // The arms: all that hangs on the collar bones (what they hold too).
        figureArms_.assign(g.joints.size(), 0.0f);
        for (std::size_t i = 0; i < g.joints.size(); ++i) {
            const int up = g.joints[i].parent;
            const bool collar = g.joints[i].name.starts_with("clavicle");
            figureArms_[i] = collar || g.joints[i].name.starts_with("item") || (up >= 0 && figureArms_[static_cast<std::size_t>(up)] > 0) ? 1.0f : 0.0f;
        }
        for (const bool breastplate : {false, true}) {
            auto& limbs = figureLimbs_[breastplate ? 1 : 0];
            limbs.clear();
            for (const Figure::Joint& j : g.joints) {
                limbs.push_back(worn::limbShare(j.name, breastplate));
            }
        }
        // How much each action's arms come up: by where its higher hand is, over the whole of it.
        armsUp_.assign(g.clips.size(), 0.0f);
        const auto& hands = figureHands_ = {joint("hand.L"), joint("hand.R")};
        figureRight_.assign(g.joints.size(), false);
        for (std::size_t i = 0; i < g.joints.size(); ++i) {
            const int up = g.joints[i].parent;
            figureRight_[i] = g.joints[i].name == "clavicle.R" || g.joints[i].name == "item.R" || (up >= 0 && figureRight_[static_cast<std::size_t>(up)]);
        }
        std::vector<Matrix> at(g.joints.size());
        for (std::size_t c = 0; c < g.clips.size() && figureNeck_ >= 0 && hands[0] >= 0 && hands[1] >= 0; ++c) {
            float sum = 0;
            for (std::size_t s = 0; s < g.clips[c].samples; ++s) {
                for (std::size_t j = 0; j < g.joints.size(); ++j) {
                    const Matrix here = matrixOf(g.samples[g.clips[c].track + s * g.joints.size() + j]);
                    at[j] = g.joints[j].parent >= 0 ? at[static_cast<std::size_t>(g.joints[j].parent)].after(here) : here;
                }
                float high = -90;
                for (const int h : hands) {
                    const auto& neck = at[static_cast<std::size_t>(figureNeck_)].m;
                    const auto& hand = at[static_cast<std::size_t>(h)].m;
                    high = std::max(high, std::atan2(hand[7] - neck[7], std::max(hand[11] - neck[11], 1.0f)) * 180 / kPi);
                }
                sum += high;
            }
            armsUp_[c] = std::clamp(kHandsAt - sum / static_cast<float>(g.clips[c].samples), kArmsLeast, kArmsMost);
        }
        figureHead_ = figureFace_ = 0;
        for (std::size_t i = 0; i < g.parts.size(); ++i) {
            if (g.parts[i] == "head" || g.parts[i] == "neck") {
                figureHead_ |= std::uint64_t{1} << i;
                figureFace_ |= g.parts[i] == "head" ? std::uint64_t{1} << i : 0;
            }
        }
    }
    if (figures_) {
        figures_->begin();
        figures_->setFlat(std::lerp(kShadowAlpha, kPaintedAlpha, above_));
        figures_->setAbove(above_);
    }
    for (PersonNote& p : people_) {
        p.drawn = 0;
        p.figure = -1;
    }
    if (personStates_.size() > 64 && std::fabs(peopleTime_ - peopleSwept_) > 60) {
        peopleSwept_ = peopleTime_;
        std::erase_if(personStates_, [&](const auto& s) { return peopleTime_ - s.second.seen > 60; });
    }
}

void View3D::wearCreature(const PersonNote& note)
{
    const Figure& g = assets_->figures()[static_cast<std::size_t>(note.who)];
    const int alone = g.clips[static_cast<std::size_t>(note.clip)].layer;
    wornNow_.clear();
    for (int i = 0; i < static_cast<int>(g.layers.size()); ++i) {
        if (alone >= 0 ? i == alone : note.clip >= 64 || (g.layers[static_cast<std::size_t>(i)].clips >> note.clip & 1)) {
            wornNow_.push_back({i, &note.dyes, false});
        }
    }
}

void View3D::expectPerson(const MapView::SceneSprite& e)
{
    const PersonNote& note = people_[static_cast<std::size_t>(e.person)];
    if (note.creature && figures_ && modelsUp() && static_cast<std::size_t>(note.who) < assets_->figures().size()) {
        wearCreature(note);
        for (const WornNow& w : wornNow_) {
            store_->ready(assets_->figures()[static_cast<std::size_t>(note.who)].layers[static_cast<std::size_t>(w.layer)].mesh);
        }
    }
}

// Drawn as its figure: true, and its pictures aren't. Once for all its pictures (`e` one of them, the first).
bool View3D::addPerson(const Frame& f, const MapView::SceneSprite& e, int alpha)
{
    PersonNote& note = people_[static_cast<std::size_t>(e.person)];
    std::uint8_t opacity = alpha >= 0 ? static_cast<std::uint8_t>(alpha) : alphaOf(e);
    if (note.is.own && pickFrom_ > 0 && outside_) {
        // (Third person, with a wall at our back: the camera's all but in our own head.)
        opacity = static_cast<std::uint8_t>(static_cast<float>(opacity) * third::seen(reach_.back));
        if (opacity == 0) {
            note.drawn = 1;
            return true;
        }
    }
    if (note.drawn != 0) {
        return note.drawn == 1;
    }
    note.drawn = 2;
    if (!figures_ || !modelsUp()) {
        return false;
    }
    if (note.who < 0 || static_cast<std::size_t>(note.who) >= assets_->figures().size()) {
        return false;
    }
    const Figure& g = assets_->figures()[static_cast<std::size_t>(note.who)];
    const bool own = note.is.own && !outside_;
    if (own && (sideEye_ || note.is.observer || std::hypot(e.lightX - mapX_, e.lightY - mapY_) >= 12)) {
        return false;
    }
    const bool dead = note.creature ? note.state == 9 || note.state == 10 : note.state == 1 || note.state == 2;
    const int clipIndex = note.creature ? note.clip : note.state < figureClips_.size() ? figureClips_[note.state] : -1;
    if (clipIndex < 0) {
        return false;
    }
    const Figure::Clip& clip = g.clips[static_cast<std::size_t>(clipIndex)];

    // What's worn: the layers, and what they hide.
    constexpr std::uint32_t kHeadBit = 18, kHeadEnd = 23; // (CHAIN_COIF to ORNATE_HELM)
    pieces_.clear();
    wornNow_.clear();
    std::uint64_t hidden = 0;
    std::uint64_t covered = 0;
    if (note.creature) {
        wearCreature(note);
    } else if (clip.layer >= 0) { // (one that hides all of itself: the bones)
        wornNow_.push_back({clip.layer, &note.worn.front().materials, false});
    } else {
        for (const auto& w : note.worn) {
            int layer = 0;
            if (w.source != LayerSource::Body) {
                const std::size_t at = w.source == LayerSource::Armor ? w.bit : nox::things::kArmorParts.size() + w.bit;
                layer = at < figureLayers_.size() ? figureLayers_[at] : -1;
            }
            if (layer < 0) {
                continue; // (none in the pack)
            }
            wornNow_.push_back({layer, &w.materials, w.source == LayerSource::Armor && w.bit >= kHeadBit && w.bit <= kHeadEnd, w.source == LayerSource::Weapon});
        }
    }
    // What isn't drawn under something else, and which counts as nearer (view3d_worn.hpp).
    dressed_.clear();
    float headPull = 0;
    for (const WornNow& w : wornNow_) {
        dressed_.push_back({note.creature ? worn::Kind::Other : figureKinds_[static_cast<std::size_t>(w.layer)], g.layers[static_cast<std::size_t>(w.layer)].pull});
    }
    if (!note.creature) {
        headPull = worn::dress(dressed_);
        std::size_t kept = 0;
        for (std::size_t i = 0; i < dressed_.size(); ++i) {
            if (dressed_[i].drawn) {
                wornNow_[kept] = wornNow_[i];
                dressed_[kept++] = dressed_[i];
            }
        }
        wornNow_.resize(kept);
        dressed_.resize(kept);
    }
    const WornCuts* const cuts = note.creature ? nullptr : store_->cuts();
    const bool shins = cuts && worn::baresShins(clip.name);
    for (const WornNow& w : wornNow_) {
        const Figure::Layer& l = g.layers[static_cast<std::size_t>(w.layer)];
        if (!cuts || !cuts->bitOf(0, static_cast<std::size_t>(w.layer))) { // (else cut exactly, below)
            hidden |= l.hides;
        }
        for (const std::uint16_t c : l.covers) {
            if (shins && c < figureKinds_.size() && worn::onLegs(figureKinds_[c])) {
                continue; // (behind it and cut instead)
            }
            covered |= c < 64 ? std::uint64_t{1} << c : 0;
        }
    }
    const auto isCovered = [&](int layer) { return layer < 64 && (covered >> layer & 1); };
    const bool bodied = std::ranges::any_of(dressed_, [](const worn::Item& i) { return i.drawn && (i.kind == worn::Kind::Breastplate || i.kind == worn::Kind::Tunic); });
    const bool plated = std::ranges::any_of(dressed_, [](const worn::Item& i) { return i.kind == worn::Kind::Breastplate; });
    std::int32_t cloak = -1;
    float cloakBack = 0;
    bool ready = true;
    for (std::size_t i = 0; i < wornNow_.size(); ++i) {
        const WornNow& w = wornNow_[i];
        const Figure::Layer& l = g.layers[static_cast<std::size_t>(w.layer)];
        if (isCovered(w.layer)) {
            continue;
        }
        const bool there = store_->ready(l.mesh);
        ready = there && ready;
        FigurePass::Piece piece;
        piece.mesh = l.mesh;
        piece.pull = dressed_[i].pull;
        piece.highlight = l.highlight;
        piece.power = l.power;
        piece.tint = l.tint;
        piece.gear = !note.creature;
        piece.polish = w.weapon ? 1 - above_ : 0;
        piece.dyes = dyesOf(*w.materials);
        if (w.layer == 0) {
            piece.parts = piece.castParts = ~hidden;
            if (own && !dead) {
                piece.parts &= ~figureHead_;
            } else if (headPull > 0 && !(hidden & figureFace_)) {
                // The head by itself, as near as the clothes.
                FigurePass::Piece head = piece;
                head.parts = head.castParts = figureFace_;
                head.pull += headPull;
                pieces_.push_back(head);
                piece.parts &= ~figureFace_;
                piece.castParts &= ~figureFace_;
            }
        } else if (own && !dead) {
            piece.seen = !w.head;
        }
        if (there && cuts) {
            for (std::size_t o = 0; o < wornNow_.size(); ++o) {
                // (The shirt under a breastplate or a tunic ends above its edge: the leggings' waist is seen there.)
                if (isCovered(wornNow_[o].layer) || (bodied && dressed_[o].kind == worn::Kind::Shirt && worn::onLegs(dressed_[i].kind))) {
                    continue;
                }
                piece.cut |= cuts->bitOf(static_cast<std::size_t>(w.layer), static_cast<std::size_t>(wornNow_[o].layer));
            }
            piece.runs = piece.cut ? cuts->runs(assets_->meshes()[l.mesh].geometry) : std::span<const WornCuts::Run>{};
            piece.cut = piece.runs.empty() ? 0 : piece.cut; // (a layer that couldn't be cut is drawn whole)
        }
        if (dressed_[i].kind == worn::Kind::Cloak) {
            cloak = static_cast<std::int32_t>(pieces_.size());
            cloakBack = dressed_[i].back;
        }
        pieces_.push_back(piece);
    }
    if (!ready) {
        return false; // (its pictures till it's all there; it's sent for)
    }

    // This moment's pose.
    PersonState& state = personStates_[note.netCode];
    const std::size_t joints = g.joints.size();
    locals_.resize(joints);
    const auto when = [&](std::size_t samples) {
        return clip.seconds > 0 ? paceAt(f.time / 30, note.netCode, clip, samples) : sampleAt(note.key, clip, samples);
    };
    const At at = when(clip.samples);
    const auto* const track = g.samples.data() + clip.track;
    for (std::size_t j = 0; j < joints; ++j) {
        locals_[j] = between(track[at.a * joints + j], track[at.b * joints + j], at.t);
    }
    for (const WornNow& w : wornNow_) {
        const Figure::Layer& l = g.layers[static_cast<std::size_t>(w.layer)];
        const auto move = std::ranges::find(l.moves, static_cast<std::uint16_t>(clipIndex), &Figure::Move::clip);
        if (move == l.moves.end()) {
            continue;
        }
        const At m = when(move->samples);
        const std::size_t n = move->joints.size();
        const auto* const own_ = g.samples.data() + move->track;
        for (std::size_t j = 0; j < n; ++j) {
            locals_[move->joints[j]] = between(own_[m.a * n + j], own_[m.b * n + j], m.t);
        }
    }
    const bool fresh = f.time - state.seen > 15 || state.last.size() != joints || state.who != note.who;
    state.who = note.who;
    if (state.clip != clipIndex) {
        state.since = fresh ? -1e9 : f.time;
        state.from = state.last;
        state.clip = clipIndex;
    }
    if (const double gone = f.time - state.since; gone >= 0 && gone < kBlend && state.from.size() == joints) {
        const auto t = static_cast<float>(gone / kBlend);
        for (std::size_t j = 0; j < joints; ++j) {
            locals_[j] = between(state.from[j], locals_[j], t * t * (3 - 2 * t));
        }
    }
    state.last = locals_;

    // Which way it's turned.
    const bool turns = note.is.own && turned_ && pickFrom_ > 0 && !dead; // (third person: as we turn, not in the server's eighths)
    const float want = own && !dead ? yaw_ * 180 / kPi : turns ? bodyYaw_ * 180 / kPi : angleOf(note.direction) + (note.is.own ? outsideTurn_ : 0.0f);
    if (fresh || own) {
        state.yaw = want;
    } else {
        state.yaw += turned(state.yaw, want) * (1 - std::exp(-static_cast<float>(std::max(f.time - state.seen, 0.0)) / 30 * 16));
    }
    state.seen = peopleTime_ = f.time;

    globals_.resize(joints);
    for (std::size_t j = 0; j < joints; ++j) {
        const Matrix here = matrixOf(locals_[j]);
        const int up = g.joints[j].parent;
        globals_[j] = up >= 0 ? globals_[static_cast<std::size_t>(up)].after(here) : here;
    }
    // The cloak over all on the back as far as we look at it from behind; the arms and what they hold as much nearer, so
    // that it doesn't go over what's before it.
    float limbs = 0;
    if (cloak >= 0 && figureChest_ >= 0 && !(own && !dead)) {
        const auto& chest = globals_[static_cast<std::size_t>(figureChest_)].m;
        const float a = (state.yaw - 90) * kPi / 180, c = std::cos(a), s = std::sin(a);
        const float share = worn::cloakShare({s * chest[10] - c * chest[2], -s * chest[2] - c * chest[10], -chest[6]},
                                             {camX() - e.lightX, camY() - e.lightY, eyeZ_ + top_ - e.sightZ - chest[7]});
        limbs = share * worn::kCloakPull;
        pieces_[static_cast<std::size_t>(cloak)].pull += worn::cloakPull(share, cloakBack);
    }
    // The arms count as near as the clothes on the chest do: one hanging at the side is before them, not inside.
    limbsNow_.clear();
    if ((limbs > 0 || headPull > 0) && !(own && !dead)) {
        const float most = std::max(limbs, headPull);
        for (std::size_t j = 0; j < joints; ++j) {
            limbsNow_.push_back(std::max(limbs * figureLimbs_[plated ? 1 : 0][j], headPull * figureLimbs_[0][j]) / most);
        }
        limbs = most;
    }
    const float viewTurn = seenYaw() * 180 / kPi + 90; // (0 from above)
    const bool pictured = top_ > 0 && !own;
    if (pictured) {
        // From above as the pictures were taken: from 45 degrees up and near (Figure::from its foot), so what's high is
        // drawn larger (about where the lens looked, Figure::under over its foot), and its height and depth both shortened. Each joint takes the view's turn at its place; the figure
        // stands turned as the view then. (On the way down less and less: from further off, and shortened less.)
        constexpr float kHalf = 0.7071068f;
        const float kFrom = g.from / std::max(above_, 1e-3f), shorter = std::lerp(1.0f, kHalf, above_);
        const float size = e.scale * std::lerp(1.0f, g.size, above_);
        const float a = (state.yaw - 90 - viewTurn) * kPi / 180, c = std::cos(a) * size, d = std::sin(a) * size;
        for (Matrix& joint : globals_) {
            const auto from = joint.m;
            std::array<float, 12> seen{}; // rows: across, up the picture, toward the camera
            for (std::size_t k = 0; k < 4; ++k) {
                const float x = c * from[k] - d * from[8 + k], y = d * from[k] + c * from[8 + k], z = size * from[4 + k];
                seen[k] = x;
                seen[4 + k] = (z - y) * kHalf;
                seen[8 + k] = (z + y) * kHalf;
            }
            seen[7] -= g.under;
            const float more = kFrom / (kFrom - std::min(seen[11], kFrom / 2)), steep = more * more / kFrom;
            for (std::size_t k = 0; k < 4; ++k) {
                const float turning = k == 3 ? 0.0f : 1.0f;
                const float across = seen[k] * more + turning * seen[3] * steep * seen[8 + k];
                const float up = seen[4 + k] * more + turning * seen[7] * steep * seen[8 + k] + (g.under - turning * g.under);
                const float toward = seen[8 + k];
                joint.m[k] = across;
                joint.m[4 + k] = (toward + up) * kHalf * shorter;
                joint.m[8 + k] = (toward - up) * kHalf * shorter;
            }
        }
    }
    const auto place = [&](std::vector<Matrix>& out) {
        out.resize(joints);
        for (std::size_t j = 0; j < joints; ++j) {
            Matrix inverse;
            inverse.m = g.joints[j].inverse;
            out[j] = globals_[j].after(inverse);
        }
        return figures_->addJoints(out, own && !dead ? std::span<const float>(figureArms_) : std::span<const float>(limbsNow_));
    };

    FigurePass::Person person;
    person.own = own && !dead;
    person.ours = note.is.own;
    person.limbs = limbs;
    person.castJoints = person.joints = place(skin_);
    const Over on = over(e.lightX, e.lightY);
    float x = e.lightX + on.x, y = e.lightY + on.y;
    const float yaw = state.yaw - 90;
    if (person.own && figureNeck_ >= 0) {
        const auto neck = globals_[static_cast<std::size_t>(figureNeck_)].m;
        const float a = yaw * kPi / 180;
        const float mx = -neck[3], mz = -neck[11] - kNeckBehind;
        x = eyeX_ + mx * std::cos(a) - mz * std::sin(a);
        y = eyeY_ + mx * std::sin(a) + mz * std::cos(a);
        const float carried = note.creature ? 0.0f : carry(clip.name, fresh);
        // The arms brought up about the neck, less the further down we look.
        const float usual = armsUp_[static_cast<std::size_t>(clipIndex)];
        // (And more while both hands are down, as a blow ends: it's still seen.)
        float high = -90;
        for (const int h : figureHands_) {
            const auto& hand = globals_[static_cast<std::size_t>(std::max(h, 0))].m;
            high = std::max(high, std::atan2(hand[7] - neck[7], std::max(hand[11] - neck[11], 1.0f)) * 180 / kPi);
        }
        const float wanted = std::clamp(usual + std::max((kHandsLow - high) * 0.8f - std::max(usual, 0.0f), 0.0f), kArmsLeast, kArmsMost) * (1 - carried);
        armsNow_ = fresh ? wanted : armsNow_ + (wanted - armsNow_) * (1 - std::exp(-frameDt_ * 9));
        const float look = pitch_ * 180 / kPi, share = std::clamp(1 + look / 55, 0.0f, 1.0f);
        const float degrees = std::min(look >= 0 ? armsNow_ + look : armsNow_ > 0 ? std::max(armsNow_ + look, 0.0f) : armsNow_ * share, kArmsMost + 10);
        const float up = degrees * kPi / 180;
        person.raised = share;
        if (share > 0) {
            const float c = std::cos(up), s = std::sin(up);
            // (About the X axis, forward to up: y' = y c + z s, z' = z c - y s, from the neck.)
            Matrix raise;
            raise.m = {1, 0, 0, 0, 0, c, s, neck[7] - neck[7] * c - neck[11] * s - kArmsDown * share, 0, -s, c, neck[11] - neck[11] * c + neck[7] * s + kArmsOut * share};
            for (std::size_t j = 0; j < joints; ++j) {
                if (figureArms_[j] > 0) {
                    globals_[j] = raise.after(globals_[j]);
                }
            }
            person.joints = place(skin_);
        }
    }
    const float size = e.scale;
    const float under = e.sightArt ? swims(*e.sightArt, e.lightX, e.lightY) : 0;
    person.at = pictured ? Matrix::stood(x, y, e.sightZ + on.up - under, viewTurn, 1) : Matrix::stood(x, y, e.sightZ + on.up - under, yaw, size);
    person.alpha = static_cast<float>(opacity) / 255;
    person.sunk = flat() && e.clipBottom < 1e8f; // (going down a shaft)
    if (note.is.mono) {
        person.mono = *note.is.mono;
    }
    if (e.light) {
        person.light = *e.light;
    }
    if (!shadowsOn_ && opacity == 255) {
        person.flat = on.up + 0.3f; // (just over the floor)
        person.fall = shadowFall(note.creature);
    }
    note.figure = static_cast<std::int32_t>(figures_->add(person, pieces_));
    note.x = x;
    note.y = y;
    const float broad = note.creature ? g.height / 50 : 1;
    if (!shadowsOn_) {
        store_->wantLight(x, y, 30 * size * std::max(broad, 1.0f));
    }
    note.drawn = 1;
    ownDrawn_ = ownDrawn_ || own;

    // Its size here, for the crosshair (not our own), and for the plain shadow on the floor.
    if (!note.is.own && opacity >= 128) {
        float low = 1e9f, high = -1e9f, left = 1e9f, right = -1e9f;
        for (std::size_t j = 0; j < joints; ++j) {
            const auto& m = globals_[j].m;
            if (!note.creature && figureArms_[j] > 0 && g.joints[j].name.starts_with("item")) {
                continue;
            }
            const auto& p = person.at.m;
            const float wx = p[0] * m[3] + p[1] * m[7] + p[2] * m[11], wy = p[4] * m[3] + p[5] * m[7] + p[6] * m[11];
            const float side = -sin_ * wx + cos_ * wy;
            left = std::min(left, side);
            right = std::max(right, side);
            low = std::min(low, m[7] * size);
            high = std::max(high, m[7] * size);
        }
        const float z = e.sightZ + on.up, flesh = note.creature ? std::max(g.height * size * 0.09f, 4.0f) : 4; // (what's round the joints)
        pickBounds(x, y, (left + right) / 2, (right - left) / 2 + flesh, z + std::max(low - 4, 0.0f), z + high + std::max(flesh, 6.0f));
        if (pick_ && pickThing_ && pick_->x == x && pick_->y == y) {
            pick_ = SDL_FPoint{e.lightX, e.lightY};
        }
    }
    if (debugPeople_ && !note.creature) {
        std::string worn;
        for (const WornNow& w : wornNow_) {
            worn += " " + g.layers[static_cast<std::size_t>(w.layer)].name;
        }
        SDL_Log("view3d: person %u wears%s (%zu pictures), skin %d hair %d", note.netCode, worn.c_str(), note.worn.size(), wornNow_.empty() ? -1 : (*wornNow_[0].materials)[2][0],
                wornNow_.empty() ? -1 : (*wornNow_[0].materials)[1][0]);
        const auto m = globals_;
        for (const char* name : {"hand.R", "hand.L", "neck"}) {
            for (std::size_t j = 0; own && j < joints; ++j) {
                if (g.joints[j].name == name) {
                    const auto& p = person.at.m;
                    const float jx = m[j].m[3], jy = m[j].m[7], jz = m[j].m[11];
                    const Cam c = toCam(p[0] * jx + p[1] * jy + p[2] * jz + p[3], p[4] * jx + p[5] * jy + p[6] * jz + p[7], p[9] * jy + p[11]);
                    const SDL_FPoint s = project(c);
                    SDL_Log("view3d: own %s key %.2f %s: %.1f across %.1f ahead %.1f up; on the screen %.2f %.2f", clip.name.c_str(), note.key, name, c.x, c.depth, c.up,
                            s.x / static_cast<float>(viewW_), s.y / static_cast<float>(viewH_));
                }
            }
        }
    }
    return true;
}

} // namespace noxsdl
