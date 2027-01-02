// View3D in third person (view3d_third.hpp): the camera over our shoulder, where we turn, and what the crosshair
// is on from there.
#include "view3d.hpp"

#include "map_view.hpp"
#include "thing_art.hpp"

#include "noxcore/client/sight.hpp"

#include "view3d_third.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace noxsdl {

namespace {
constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kAbout = 150;     // what's further from us can't be between us and the camera
constexpr float kBroad = 12;      // a thing thinner than this is let between us (and seen through: seeThrough)
constexpr float kTall = 12;       // and one lower
constexpr float kAimLeast = 40;   // the crosshair's ground no nearer before us than this
constexpr float kAimMost = 600;   // nor further
constexpr float kTurnOver = 0.06f; // turning round (s)
} // namespace

// A thing that stands about: kept out of the camera's way (next frame's), by the box or the round it's walked round.
void View3D::keepOff(const TypeArt& art, float x, float y, float low, float high)
{
    const float away = std::hypot(x - mapX_, y - mapY_);
    const float broad = art.extentBox ? std::max(art.extentWidth, art.extentHeight) / 2 : art.extentRadius;
    if (!third_ || broad < kBroad || high - low < kTall || away > kAbout + broad) {
        return;
    }
    // (Its corners round the edge: boxCorners' are the top, left, right and bottom one.)
    third::Block block{{{{x - broad, y}, {x, y - broad}, {x + broad, y}, {x, y + broad}}}, low, high};
    if (art.extentBox) {
        const auto box = nox::client::SightRegion::boxCorners(art.extentWidth, art.extentHeight);
        block.corners = {{{x + box[0], y + box[1]}, {x + box[2], y + box[3]}, {x + box[6], y + box[7]}, {x + box[4], y + box[5]}}};
    }
    if (!third::within(block, mapX_, mapY_)) { // (not an arch or a canopy we're under)
        standing_.push_back(block);
    }
}

// The eye put back from our own (after it's placed there).
void View3D::moveBoom(const Frame& f, float dt)
{
    boom_ = 0;
    pickFrom_ = 0;
    blocked_.reset();
    const bool cut = dt <= 0 || viewCut_ || wayMap_ != boomMap_;
    boomMap_ = wayMap_;
    // (Watching, there's nobody to be behind: our own eyes.)
    const bool observing = std::ranges::any_of(people_, [](const PersonNote& n) { return n.is.own && n.is.observer; });
    const bool wanted = third_ && enabled_ && f.client && !observing;
    thirdWay_ = cut ? (wanted ? 1.0f : 0.0f) : std::clamp(thirdWay_ + (wanted ? dt : -dt) / third::kSeconds, 0.0f, 1.0f);
    const float share = thirdWay_ * thirdWay_ * (3 - 2 * thirdWay_) * (1 - above_);
    if (wanted) {
        pitch_ = std::clamp(pitch_, third::kLowest, third::kHighest);
    }
    if (share <= 0) {
        reach_ = {};
        standing_.clear();
        turned_ = false;
        return;
    }
    auto& faces = aboutUs_; // (the walls and what stands about: the last frame's)
    faces.clear();
    for (const WallLine& l : wallLines_) {
        if (std::hypot((l.ax + l.bx) / 2 - eyeX_, (l.ay + l.by) / 2 - eyeY_) < kAbout + 40) {
            faces.push_back({l.ax, l.ay, l.bx, l.by, l.half, -200, l.height});
        }
    }
    for (const std::size_t index : f.view.doorObjects_) {
        const auto& o = f.view.objects_[index];
        if (o.doorAngle && std::hypot(o.x - eyeX_, o.y - eyeY_) < kAbout) {
            const SDL_Point leaf = doorLeaf(*o.doorAngle);
            faces.push_back({o.x, o.y, o.x + static_cast<float>(leaf.x), o.y + static_cast<float>(leaf.y), 3, -200, 75});
        }
    }
    const third::Point eye{eyeX_, eyeY_, eyeZ_};
    const float floor = f.self ? f.self->z : 0.0f;
    ownZ_ = eyeZ_ - 49; // (our eyes over our feet: on stairs, a lift, in a jump)
    const third::Reach free = third::reach(eye, yaw_, pitch_, share, floor, faces, standing_);
    standing_.clear();
    reach_ = cut || thirdWay_ < 1 ? free : third::moved(reach_, free, dt);
    const third::Point at = third::place(eye, yaw_, pitch_, reach_, floor);
    eyeX_ = at[0];
    eyeY_ = at[1];
    eyeZ_ = at[2];
    boom_ = (eye[0] - at[0]) * std::cos(yaw_) + (eye[1] - at[1]) * std::sin(yaw_);
    pickFrom_ = std::max(boom_, 0.0f) + 6;
    // Which way we're turned: the way we walk, else to what the crosshair is on. (The server has it in eighths.)
    if (!windowWantsMouse_ || !turned_ || walking(f.attacking) || aiming()) {
        const auto [forward, side] = walkInput();
        const bool walks = walking(f.attacking) && !f.attacking && !aiming();
        const float want = walks ? yaw_ + std::atan2(side, forward) : aimYaw();
        bodyYaw_ = turned_ ? bodyYaw_ + std::remainder(want - bodyYaw_, 2 * kPi) * (1 - std::exp(-dt / kTurnOver)) : want;
        turned_ = true;
    }
}

float View3D::aimYaw() const
{
    if (pickFrom_ <= 0 || !target_) {
        return yaw_;
    }
    const float dx = target_->x - playerX_, dy = target_->y - playerY_;
    return std::hypot(dx, dy) > 4 ? std::atan2(dy, dx) : yaw_;
}

// What the crosshair is on from the camera, as the game takes it: a place on the ground, from where the server has us.
void View3D::aimFromBehind()
{
    const float ahead[2] = {std::cos(yaw_), std::sin(yaw_)};
    if (!pick_) {
        float t = kAimMost;
        if (const float slope = std::tan(pitch_); slope < -1e-3f) {
            t = std::min(stairsAhead().value_or(eyeZ_ / -slope), kAimMost);
        }
        pick_ = SDL_FPoint{eyeX_ + ahead[0] * t, eyeY_ + ahead[1] * t};
    }
    blocked_.reset();
    if (targetThing_) {
        findBlock();
        return;
    }
    const float before = (pick_->x - mapX_) * ahead[0] + (pick_->y - mapY_) * ahead[1];
    const float more = std::max(kAimLeast - before, 0.0f);
    pick_ = SDL_FPoint{pick_->x + ahead[0] * more + playerX_ - mapX_, pick_->y + ahead[1] * more + playerY_ - mapY_};
    findBlock();
}

// Where a shot from ourselves to there would strike a wall the camera sees past: at a corner, over the shoulder.
void View3D::findBlock()
{
    constexpr float kFlies = 30; // about as high as what we throw and cast
    constexpr float kThere = 14; // (the wall the crosshair is on is no news)
    const third::Point from{mapX_, mapY_, ownZ_ + kFlies}, to{pick_->x, pick_->y, ownZ_ + kFlies};
    const float way = std::hypot(to[0] - from[0], to[1] - from[1]), free = way * third::clear(from, to, aboutUs_);
    if (way - free > kThere && free > 2) {
        const float t = free / way;
        blocked_ = SDL_FPoint{from[0] + (to[0] - from[0]) * t, from[1] + (to[1] - from[1]) * t};
    }
}

std::array<float, 8> View3D::seeThrough(float zDepth, float zNear) const
{
    constexpr float kHead = 50, kFoot = 7;       // the line's ends, over our feet
    constexpr float kRoundHead = 15, kRoundFoot = 12; // and the room round them
    constexpr float kBefore = 15;                // what's less than this nearer than we are is beside us, or ours
    if (pickFrom_ <= 0 || sideEye_ || boom_ < third::kWhole) {
        return {};
    }
    const Over on = over(mapX_, mapY_);
    const Cam head = toCam(mapX_ + on.x, mapY_ + on.y, ownZ_ + kHead), foot = toCam(mapX_ + on.x, mapY_ + on.y, ownZ_ + kFoot);
    if (head.depth <= kBefore + 2) {
        return {};
    }
    const SDL_FPoint a = project(head), b = project(foot);
    const float unit = focal_ / head.depth;
    return {a.x, a.y, b.x, b.y, kRoundHead * unit, kRoundFoot * unit, zDepth + zNear / (head.depth - kBefore), 1};
}

} // namespace noxsdl
