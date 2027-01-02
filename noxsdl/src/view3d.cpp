// The first-person 3D view (see view3d.hpp for the design): building each frame's floor, walls,
// things and effects as camera-space triangles, the crosshair's pick, and the held weapon. The
// triangles go to the depth pass (view3d_gpu.cpp) when the GPU allows, else drawSorted.
#include "view3d.hpp"
#include "input.hpp"
#include "view3d_swoop.hpp"

#include "effects.hpp"
#include "effects_draw.hpp"
#include "flat_distance.hpp"
#include "pad/gamepad_manager.hpp"
#include "player_art.hpp"
#include "seen_facing.hpp"
#include "view3d_laps.hpp"
#include "wall_slot.hpp"

#include "noxcore/things/data_files.hpp"
#include "noxcore/things/object_class.hpp"
#include "noxcore/util/random.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <numbers>
#include <optional>
#include <random>
#include <string>

namespace noxsdl {

namespace {

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kFloorGrid = 32;      // the ground is drawn in squares this big
constexpr float kDrawDistance = far3d::kNearby; // the near world's end (view3d_far.hpp)
constexpr float kNear = 2;            // the near plane, world units in front of the eye
constexpr float kEyeHeight = 49;      // the eyes of a character 52.6 tall
constexpr float kWallThickness = 6;
// A wall's later picture layers (wallLayers) pulled this share nearer the eye each, along their rays: at
// the draw distance a quarter unit, several times the depth buffer's step there, and the same pixels.
constexpr float kLayerNudge = 3e-4f;
constexpr float kOwnHead = 12;         // nearer than this on the way, we're seen as in our own eyes
constexpr float kFromAbove = 400000;   // the view from above: its eye this far south and up (View3D::top_)
constexpr float kMouseTurn = 0.0035f;  // radians per mouse unit (noxsdl scales the raw counts to game pixels)
constexpr float kMaxPitch = 1.1f;
constexpr float kWalkSpeed = 320;      // the viewer's free flight, units a second
constexpr float kCell = 23;            // the wall grid
constexpr double kHeldAngle = 270;     // the held weapon's turn (clockwise degrees) from its ground picture
constexpr float kMinEye = 8;           // the eye never lower (down a pit)
constexpr float kRideHeight = 8;       // a teleport this far above or below the floor is a ride (View3D::Ride)
constexpr double kRideFrames = 20;     // a ride's band crosses the view in this many game frames
constexpr float kRideBand = 0.14f;     // the band's height, of the view's
constexpr float kRideStripHalf = 240;  // its picture: the floor this far to each side of the eye
constexpr float kRideStripSouth = 192; // and from this far south of it

/// NOXSDL_VIEW3D_DEBUG set: the debug log's lines (read once).
bool debugLog()
{
    static const bool on = SDL_getenv("NOXSDL_VIEW3D_DEBUG") != nullptr;
    return on;
}

// A wall cell's arms from its centre to its corners (sight.cpp's table): 1 NE, 2 NW,
// 4 SE, 8 SW. Directions 0 and 1 are the full diagonals.
constexpr std::uint8_t kEdgeFlags[] = {0x09, 0x06, 0x0F, 0x0B, 0x07, 0x0D, 0x0E, 0x03, 0x05, 0x0C, 0x0A};
// The base line of directions with no arms (map_view.cpp's table).
constexpr std::array<std::array<float, 4>, 15> kWallBase = {{
    {0, 23, 23, 0}, {0, 0, 23, 23}, {0, 11, 23, 11}, {0, 23, 23, 0}, {0, 0, 23, 23},
    {0, 23, 23, 0}, {0, 0, 23, 23}, {0, 0, 10, 10}, {13, 10, 23, 0}, {0, 23, 10, 13},
    {0, 0, 10, 10}, {13, 10, 23, 0}, {13, 13, 23, 23}, {13, 13, 23, 23}, {0, 23, 10, 13},
}};

/// A wall cell's arm: from its centre (or a base line's start) to a corner.
struct WallArm {
    float ax, ay, bx, by;
    bool capA, capB; ///< ends that may be free (closed when no other wall meets them)
};

// Appends a wall cell's arms (world units) to `out`: for the diagonal directions, an arm from the
// cell's centre to each corner its kEdgeFlags name; else the one base line from kWallBase.
void wallArms(const nox::map::Wall& w, std::vector<WallArm>& out)
{
    const float x0 = static_cast<float>(w.x) * kCell;
    const float y0 = static_cast<float>(w.y) * kCell;
    const std::size_t dir = w.direction & 0x7F;
    if (dir < std::size(kEdgeFlags)) {
        const float cx = x0 + 11.5f;
        const float cy = y0 + 11.5f;
        const std::uint8_t flags = kEdgeFlags[dir];
        struct Corner {
            std::uint8_t flag;
            float x, y;
        };
        const Corner corners[4] = {{1, x0 + kCell, y0}, {2, x0, y0}, {4, x0 + kCell, y0 + kCell}, {8, x0, y0 + kCell}};
        for (const auto& c : corners) {
            if (flags & c.flag) {
                out.push_back({cx, cy, c.x, c.y, false, true});
            }
        }
    } else if (dir < kWallBase.size()) {
        const auto& b = kWallBase[dir];
        out.push_back({x0 + b[0], y0 + b[1], x0 + b[2], y0 + b[3], true, true});
    }
}

// Radians (0 east, growing toward south as screen y does) to a Nox facing: 256 steps a turn.
std::uint8_t toFacing(float radians)
{
    const float turns = radians / (2 * kPi);
    return static_cast<std::uint8_t>(static_cast<int>(std::lround(turns * 256)) & 0xFF);
}

// A light colour times `f` (0-1).
Rgb scaled(Rgb c, float f)
{
    return {static_cast<std::uint8_t>(static_cast<float>(c[0]) * f), static_cast<std::uint8_t>(static_cast<float>(c[1]) * f),
            static_cast<std::uint8_t>(static_cast<float>(c[2]) * f)};
}

} // namespace

View3D::~View3D()
{
    releaseGpu();
}

void View3D::releaseGpu()
{
    crosshair_.forget();
    endRide(); // (its target and light map's textures)
    letShadowsGo();
    shadowsTried_ = false;
    figures_.reset();
    figuresTried_ = false;
    beyond_.floor.reset();
    beyond_.floorTried = false;
    beyond_.of = nullptr;
    store_.reset(); // (the models' buffers and textures: before the pass they're drawn in)
    storeTried_ = false;
    fires_.reset();
    firesTried_ = false;
    falls_.reset();
    fallsTried_ = false;
    skyPass_.reset();
    skyTried_ = false;
    mist_.reset();
    mistTried_ = false;
    fog_.reset();
    fogTried_ = false;
    spells_.reset();
    spellsTried_ = spellsOn_ = fieldsOn_ = false;
    depth_.reset(); // (its pipelines, shaders, buffers and textures, on the renderer's GPU device)
    depthTried_ = false;
    if (assets_ && assets_->first()) {
        assets_->first()->releaseTextures(); // (the held items'; made again on the next renderer)
    }
    releaseLava();
    releaseWater();
    if (floorTexture_) {
        SDL_DestroyTexture(floorTexture_);
        floorTexture_ = nullptr;
    }
    if (heldTarget_) {
        SDL_DestroyTexture(heldTarget_);
        heldTarget_ = nullptr;
    }
    if (dark_) {
        SDL_DestroyTexture(dark_);
        dark_ = nullptr;
    }
    for (const auto& [image, texture] : painted_) {
        SDL_DestroyTexture(texture);
    }
    painted_.clear();
    floorTextureSize_ = 0;
    floorSprite_.texture = nullptr;
}

void View3D::setLook(float yawDegrees, float pitchDegrees)
{
    yaw_ = yawDegrees * kPi / 180;
    pitch_ = std::clamp(pitchDegrees * kPi / 180, -kMaxPitch, kMaxPitch);
}

void View3D::setKeys(const view3dkeys::Keys& keys)
{
    keys_ = keys;
    walkHeld_ = {};
    keyLabelsChanged();
}

void View3D::keyLabelsChanged()
{
    for (std::size_t i = 0; i < slotLabels_.size(); ++i) {
        const view3dkeys::Cells& cells = keys_[view3dkeys::kFirstSlot + i];
        const auto code = cells[0] ? cells[0] : cells[1];
        slotLabels_[i] = code ? InputBindings::keyLabel(*code) : std::string();
    }
}

bool View3D::keyEvent(std::uint32_t code, bool down, bool repeat, std::string& control)
{
    const auto place = view3dkeys::find(keys_, code);
    if (!place) {
        return false;
    }
    const bool walk = place->control < view3dkeys::kWalks;
    if (walk && !down) {
        walkHeld_[place->control][place->cell] = false;
        return active();
    }
    if (!active() || windowWantsMouse_) {
        return false; // (typing, a window's own, or keyPastWindows)
    }
    if (walk) {
        walkHeld_[place->control][place->cell] = true;
    } else if (down && !repeat) {
        control = pressed(*place);
    }
    return true;
}

bool View3D::keyPastWindows(std::uint32_t code, std::string& control)
{
    const auto place = active() ? view3dkeys::find(keys_, code) : std::nullopt;
    const bool walk = place && place->control < view3dkeys::kWalks;
    if (!place || (walk && (code == nox::config::kWheelUp || code == nox::config::kWheelDown))) { // (a step has no release)
        return false;
    }
    if (walk) {
        walkHeld_[place->control][place->cell] = true;
    }
    control = pressed(*place);
    return true;
}

std::string_view View3D::pressed(view3dkeys::Place place)
{
    if (place.control >= view3dkeys::kFirstSlot && place.control < view3dkeys::kFirstSlot + view3dkeys::kSlots) {
        aimUntilMs_ = SDL_GetTicks() + kAimMs; // (facing the crosshair while it's cast)
    }
    return view3dkeys::gameControl(place.control);
}

bool View3D::walkKey(view3dkeys::Control control) const
{
    const auto& cells = walkHeld_[static_cast<std::size_t>(control)];
    return cells[0] || cells[1];
}

std::pair<float, float> View3D::walkKeys() const
{
    using enum view3dkeys::Control;
    return {static_cast<float>(walkKey(Forward) - walkKey(Back)), static_cast<float>(walkKey(Right) - walkKey(Left))};
}

bool View3D::handleEvent(SDL_Event& event, std::string& control)
{
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        const bool down = event.type == SDL_EVENT_KEY_DOWN;
        const SDL_Scancode code = event.key.scancode;
        if (code == SDL_SCANCODE_LALT) {
            altHeld_ = down;
            return false;
        }
        // First person's own keys (view3d_keys.hpp): the walks, and the game's controls run as its
        // own bindings would run them.
        const auto key = InputBindings::keyCode(code);
        return key && keyEvent(*key, down, event.key.repeat, control);
    }
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        walkHeld_ = {};
        buttonsTaken_ = 0;
        altHeld_ = false;
        return false;
    case SDL_EVENT_MOUSE_MOTION:
        if (!looking()) {
            return false;
        }
        yaw_ = std::remainder(yaw_ + event.motion.xrel * kMouseTurn, 2 * kPi);
        pitch_ = std::clamp(pitch_ - event.motion.yrel * kMouseTurn, -kMaxPitch, kMaxPitch);
        return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        // A button that is one of first person's keys: the press and its release.
        if (event.button.which != pad::GamepadManager::kPadMouse) {
            const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            const auto button = InputBindings::mouseCode(event.button.button);
            const std::uint32_t bit = 1u << (event.button.button & 31u);
            if (button && (down ? looking() : (buttonsTaken_ & bit) != 0)) {
                const bool taken = keyEvent(*button, down, false, control);
                if (!down) {
                    buttonsTaken_ &= ~bit;
                    return true;
                }
                if (taken) {
                    buttonsTaken_ |= bit;
                    return true;
                }
            } else if (button && !down) {
                keyEvent(*button, false, false, control); // (a walk pressed past a window: let go)
            }
        }
        if (looking() && event.button.which != pad::GamepadManager::kPadMouse) { // (the pad's clicks are on a window it has)
            event.button.x = -10000; // on no window: the crosshair is on the world
            event.button.y = -10000;
        }
        return false;
    case SDL_EVENT_MOUSE_WHEEL:
        if (looking() && event.wheel.y != 0) {
            // (A step has no release: never a walk.)
            const std::uint32_t step = event.wheel.y > 0 ? nox::config::kWheelUp : nox::config::kWheelDown;
            if (const auto place = view3dkeys::find(keys_, step); place && place->control >= view3dkeys::kWalks) {
                return keyEvent(step, true, false, control);
            }
        }
        if (looking()) {
            event.wheel.mouse_x = -10000;
            event.wheel.mouse_y = -10000;
        }
        return false;
    default:
        return false;
    }
}

std::optional<SDL_FPoint> View3D::cursorMouse(const Camera& camera, bool running) const
{
    return looking() ? aimMouse(camera, running) : std::nullopt;
}

std::optional<SDL_FPoint> View3D::aimMouse(const Camera& camera, bool running) const
{
    if (!active() || !target_) {
        return std::nullopt;
    }
    SDL_FPoint p = *target_;
    if (running && !targetThing_) {
        constexpr float kRunReach = 160;
        if (padWalks() && !aiming()) {
            // The pad's stick: out by its lean (a walk's distance, or a run's), along the same line.
            p = SDL_FPoint{playerX_ + std::cos(yaw_) * padReach_, playerY_ + std::sin(yaw_) * padReach_};
        } else if (std::hypot(p.x - playerX_, p.y - playerY_) < kRunReach) {
            p = SDL_FPoint{playerX_ + std::cos(yaw_) * kRunReach, playerY_ + std::sin(yaw_) * kRunReach};
        }
    }
    return SDL_FPoint{(p.x - camera.left()) * camera.zoom, (p.y - camera.top()) * camera.zoom};
}

std::optional<std::uint8_t> View3D::facing() const
{
    if (!active()) {
        return std::nullopt;
    }
    return toFacing(aimYaw());
}

bool View3D::aiming() const
{
    return SDL_GetTicks() < aimUntilMs_;
}

bool View3D::walking(bool attacking) const
{
    if (!active() || windowWantsKeys_) {
        return false;
    }
    const auto [forward, side] = walkInput();
    if (attacking || aiming()) {
        return forward > 0.3f; // (facing the crosshair: forward only; the stick mostly ahead)
    }
    return forward != 0 || side != 0;
}

std::uint8_t View3D::walkFacing(std::uint8_t fallback, bool attacking) const
{
    if (!walking(attacking)) {
        return fallback;
    }
    if (attacking || aiming()) {
        return toFacing(aimYaw());
    }
    const auto [forward, side] = walkInput();
    return toFacing(yaw_ + std::atan2(side, forward));
}

std::pair<float, float> View3D::walkInput() const
{
    const auto [forward, side] = walkKeys();
    if (forward != 0 || side != 0 || !padWalks()) {
        return {forward, side};
    }
    return {padForward_, padRight_};
}

bool View3D::padWalks() const
{
    return !windowWantsMouse_ && walkHeld_ == decltype(walkHeld_){} && (padForward_ != 0 || padRight_ != 0);
}

void View3D::padLook(float yaw, float pitch)
{
    if (!looking()) {
        return;
    }
    yaw_ = std::remainder(yaw_ + yaw, 2 * kPi);
    pitch_ = std::clamp(pitch_ + pitch, -kMaxPitch, kMaxPitch);
}

std::uint8_t View3D::seenDirection(std::uint8_t direction, float x, float y) const
{
    if (!drawsWorld()) {
        return direction;
    }
    const Over o = over(x, y);
    return seenFacing(direction, x + o.x - camX(), y + o.y - camY()).direction;
}

Camera View3D::worldCamera(const Camera& camera) const
{
    if (!drawsWorld()) {
        return camera;
    }
    Camera c = camera;
    c.zoom = 1;
    c.viewWidth = static_cast<int>(2 * kFloorRadius);
    c.viewHeight = static_cast<int>(2 * kFloorRadius);
    return c;
}

/// The nearest thing the crosshair's line goes by, as wide as it stands on the ground.
void View3D::nameTarget(const Frame& f)
{
    static const bool wanted = SDL_getenv("NOXSDL_VIEW3D_NAMES") != nullptr;
    if (!wanted) {
        return;
    }
    named_.clear();
    float nearest = 900;
    const float rise = std::tan(pitch_);
    const auto look = [&](const TypeArt& art, float x, float y) {
        const float dx = x - camX(), dy = y - camY();
        const float ahead = dx * cos_ + dy * sin_, across = std::abs(dy * cos_ - dx * sin_);
        const float wide = std::max(art.extentBox ? std::max(art.extentWidth, art.extentHeight) / 2 : art.extentRadius, 9.0f);
        const float up = eyeZ_ + top_ + rise * ahead;
        if (ahead > 8 && ahead < nearest && across < wide && up > -12 && up < 110) {
            nearest = ahead;
            named_ = art.name;
        }
    };
    for (const auto& o : f.view.objects_) {
        if (o.art && !o.art->editorOnly) {
            look(*o.art, o.x, o.y);
        }
    }
    for (const auto& e : f.extra) {
        if (e.sightArt) {
            look(*e.sightArt, e.lightX, e.lightY);
        }
    }
}

void View3D::drawCrosshair(SDL_Renderer* renderer, Reticle reticle) const
{
    if (above_ > 0.25f) {
        return; // (on the way down)
    }
    int w = 0, h = 0;
    SDL_GetCurrentRenderOutputSize(renderer, &w, &h);
    crosshair::Colour c;
    switch (reticle) {
    case Reticle::Plain:
        break;
    case Reticle::Enemy:
        c = SDL_Color{235, 40, 26, 255};
        break;
    case Reticle::Friend:
        c = SDL_Color{70, 160, 255, 255};
        break;
    case Reticle::Pickup:
        c = SDL_Color{255, 205, 60, 255};
        break;
    case Reticle::Use:
        c = SDL_Color{80, 235, 110, 255};
        break;
    case Reticle::Talk:
        c = SDL_Color{90, 240, 240, 255};
        break;
    case Reticle::Caution:
        c = SDL_Color{255, 140, 30, 255};
        break;
    case Reticle::Target:
        c = SDL_Color{230, 90, 255, 255};
        break;
    }
    if (debugLog()) {
        static std::uint64_t lastLog = 0;
        if (SDL_GetTicks() - lastLog > 1000) {
            lastLog = SDL_GetTicks();
            SDL_Log("view3d: crosshair %d at %dx%d, target %s", static_cast<int>(reticle), w, h, targetThing_ ? "thing" : "ground");
        }
    }
    // Sized to the output (1 at 600 high).
    const float s = std::max(1.0f, static_cast<float>(h) / 600.0f);
    if (const auto at = blocked_ ? onScreen(blocked_->x, blocked_->y, 30) : std::nullopt) {
        crosshair_.drawBlocked(renderer, at->x, at->y, s); // (third person: a wall's in our own way there)
    }
    crosshair_.draw(renderer, static_cast<float>(w) / 2, static_cast<float>(h) / 2, s, c);
}

// World to camera space: depth along the view's flat forward (cos_, sin_), x along its right
// (-sin_, cos_), up from the eye's height.
View3D::Cam View3D::toCam(float x, float y, float z) const
{
    const float dx = x - camX_;
    const float dy = y - camY_;
    return {-dx * sin_ + dy * cos_, dx * cos_ + dy * sin_, z - eyeZ_};
}

// Perspective: focal_ pixels per unit at depth 1; up counts from the horizon line, which the
// pitch moves (shear look), so verticals stay vertical.
SDL_FPoint View3D::project(const Cam& p) const
{
    const float k = focal_ / p.depth;
    return {centreX_ + p.x * k, horizon_ - p.up * k};
}

std::optional<SDL_FPoint> View3D::onScreen(float x, float y, float up) const
{
    const Over o = over(x, y);
    const Cam p = toCam(x + o.x, y + o.y, o.up + up);
    if (!drawsWorld() || above_ > 0 || p.depth < 8 || p.depth > seen()) {
        return std::nullopt;
    }
    return project(p);
}

// 1 out to fadeFrom(), falling to 0 at seen().
float View3D::fog(float distance) const
{
    return std::clamp((seen() + clearer() - distance) / (seen() - fadeFrom()), 0.0f, 1.0f);
}

// A vertex colour (0-1): the light (0-255) fogged by distance.
SDL_FColor View3D::shade(Rgb light, float distance) const
{
    const float f = fog(distance) / 255.0f;
    return {static_cast<float>(light[0]) * f, static_cast<float>(light[1]) * f, static_cast<float>(light[2]) * f, 1};
}

void View3D::emit(Batch& batch, const ClipVertex* poly, int n)
{
    // As triangles (a fan) in camera space: the depth pass clips them itself, the fallback
    // (drawSorted) to the near plane before projecting them.
    for (int i = 1; i + 1 < n; ++i) {
        tris_.push_back(poly[0]);
        tris_.push_back(poly[i]);
        tris_.push_back(poly[i + 1]);
        batch.count += 3;
    }
}

int View3D::clipTriangle(const ClipVertex* tri, ClipVertex* out) const
{
    // Sutherland-Hodgman against the near plane: up to 4 corners.
    int m = 0;
    for (int i = 0; i < 3; ++i) {
        const ClipVertex& a = tri[i];
        const ClipVertex& b = tri[(i + 1) % 3];
        const bool inA = a.p.depth >= kNear;
        const bool inB = b.p.depth >= kNear;
        if (inA) {
            out[m++] = a;
        }
        if (inA != inB) {
            const float t = (kNear - a.p.depth) / (b.p.depth - a.p.depth);
            ClipVertex v;
            v.p = {a.p.x + (b.p.x - a.p.x) * t, kNear, a.p.up + (b.p.up - a.p.up) * t};
            v.u = a.u + (b.u - a.u) * t;
            v.v = a.v + (b.v - a.v) * t;
            v.c = {a.c.r + (b.c.r - a.c.r) * t, a.c.g + (b.c.g - a.c.g) * t, a.c.b + (b.c.b - a.c.b) * t,
                   a.c.a + (b.c.a - a.c.a) * t};
            out[m++] = v;
        }
    }
    return m;
}

void View3D::addFace(const Sprite& s, float sx0, float sy0, float ax, float ay, float bx, float by, float mx0, float my0,
                     float mx1, float my1, float z0, float z1, const LightMap* light, bool twoSided, float zScale,
                     float zShift, float nudge)
{
    const float midX = (ax + bx) / 2;
    const float midY = (ay + by) / 2;
    if (!twoSided) {
        // Only the side facing the eye: the face runs a -> b with its outside on the left
        // (Nox's y is down, so (dy, -dx) of the edge points out).
        const float nx = by - ay;
        const float ny = -(bx - ax);
        if (nx * (camX_ - midX) + ny * (camY_ - midY) <= 0) {
            return;
        }
    }
    const Cam ca = toCam(ax, ay, 0);
    const Cam cb = toCam(bx, by, 0);
    // Wholly behind the eye, or too far off: nothing.
    if (ca.depth < kNear && cb.depth < kNear) {
        return;
    }
    const float distance = flatDistance(midX - eyeX_, midY - eyeY_);
    if (distance > kDrawDistance + 40) {
        return;
    }
    if (ca.depth > kNear && cb.depth > kNear) {
        // Off the sides of the view.
        const float pa = project(ca).x;
        const float pb = project(cb).x;
        if ((pa < 0 && pb < 0) || (pa > static_cast<float>(viewW_) && pb > static_cast<float>(viewW_))) {
            return;
        }
    }
    // The texture's size, for 0-1 coordinates; uvOf maps the sprite's logical pixels onto its texels
    // (HD art has more of them).
    float tw = 0, th = 0;
    SDL_GetTextureSize(s.texture, &tw, &th);
    if (tw <= 0 || th <= 0 || s.width <= 0 || s.height <= 0) {
        return;
    }
    // The sprite's own pixels in the texture (a material sprite's image is the left half).
    const float rw = s.imageWidth();
    const float rh = s.rect.h;
    const auto uvOf = [&](float t, float z) {
        const float px = std::clamp(mx0 + (mx1 - mx0) * t - sx0, 0.5f, s.width - 0.5f);
        const float py = std::clamp(my0 + (my1 - my0) * t - (z - zShift) * zScale - sy0, 0.5f, s.height - 0.5f);
        return SDL_FPoint{(s.rect.x + px * rw / s.width) / tw, (s.rect.y + py * rh / s.height) / th};
    };
    // Only the part of the face that's inside its sprite: across, the columns whose pixels are
    // in it; up, at each column, the heights between its bottom and top rows there (the sprite
    // pixel of (x, y, z) is (x, y - z), so the bounds slope along the face). Outside it nothing
    // would show but the edge pixels smeared.
    float tA = 0;
    float tB = 1;
    {
        const float p0 = mx0 - sx0;
        const float dp = mx1 - mx0;
        if (std::abs(dp) < 1e-4f) {
            if (p0 < 0 || p0 > s.width) {
                return;
            }
        } else {
            const float ta = (0 - p0) / dp;
            const float tb = (s.width - p0) / dp;
            tA = std::max(tA, std::min(ta, tb));
            tB = std::min(tB, std::max(ta, tb));
        }
        if (tB <= tA) {
            return;
        }
    }
    // The face's top and bottom at t: the heights where the sprite's top and bottom rows land there
    // (sprite row = y - z, times zScale), kept within z0-z1.
    const auto zTop = [&](float t) { return std::min(z1, (my0 + (my1 - my0) * t - sy0) / zScale + zShift); };
    const auto zBottom = [&](float t) { return std::max(z0, (my0 + (my1 - my0) * t - sy0 - s.height) / zScale + zShift); };

    // A grid fine enough that the affine mapping of each piece doesn't show.
    const float near = std::max(std::min(ca.depth, cb.depth), kNear);
    const float length = flatDistance(bx - ax, by - ay) * (tB - tA);
    const int columns = std::clamp(static_cast<int>(length * focal_ / near / 40) + 1, 1, 10);
    const int rows = std::clamp(static_cast<int>((z1 - z0) * focal_ / near / 60) + 1, 1, 8);

    Batch batch{s.texture, &s, static_cast<int>(tris_.size()), 0, 255, s.hd};  // opaque; filtered for HD art
    batch.foot[3] = light ? 1.0f : 0.0f;
    std::array<SDL_FColor, 11> colours{};
    // Each column edge's light and fog, shared by the quads either side of it.
    for (int i = 0; i <= columns; ++i) {
        const float t = tA + (tB - tA) * static_cast<float>(i) / static_cast<float>(columns);
        const float x = ax + (bx - ax) * t;
        const float y = ay + (by - ay) * t;
        colours[static_cast<std::size_t>(i)] =
            shade(light ? light->sample(x, y) : Rgb{255, 255, 255}, flatDistance(x - eyeX_, y - eyeY_));
    }
    // Each column a stack of `rows` quads between its bottom and top heights.
    for (int i = 0; i < columns; ++i) {
        const float t0 = tA + (tB - tA) * static_cast<float>(i) / static_cast<float>(columns);
        const float t1 = tA + (tB - tA) * static_cast<float>(i + 1) / static_cast<float>(columns);
        const float bottom0 = zBottom(t0);
        const float bottom1 = zBottom(t1);
        const float top0 = std::max(zTop(t0), bottom0);
        const float top1 = std::max(zTop(t1), bottom1);
        if (top0 - bottom0 < 0.01f && top1 - bottom1 < 0.01f) {
            continue;
        }
        for (int j = 0; j < rows; ++j) {
            const float fa = static_cast<float>(j) / static_cast<float>(rows);
            const float fb = static_cast<float>(j + 1) / static_cast<float>(rows);
            const auto corner = [&](float t, float z, const SDL_FColor& c) {
                ClipVertex v;
                v.p = toCam(ax + (bx - ax) * t, ay + (by - ay) * t, z);
                if (nudge > 0) {
                    // Along its ray toward the eye: the same pixel, a little nearer in depth.
                    v.p = {v.p.x * (1 - nudge), v.p.depth * (1 - nudge), v.p.up * (1 - nudge)};
                }
                const SDL_FPoint uv = uvOf(t, z);
                v.u = uv.x;
                v.v = uv.y;
                v.c = c;
                return v;
            };
            const SDL_FColor& c0 = colours[static_cast<std::size_t>(i)];
            const SDL_FColor& c1 = colours[static_cast<std::size_t>(i + 1)];
            const ClipVertex quad[4] = {corner(t0, bottom0 + (top0 - bottom0) * fa, c0),
                                        corner(t1, bottom1 + (top1 - bottom1) * fa, c1),
                                        corner(t1, bottom1 + (top1 - bottom1) * fb, c1),
                                        corner(t0, bottom0 + (top0 - bottom0) * fb, c0)};
            emit(batch, quad, 4);
        }
    }
    if (batch.count > 0) {
        // Sorted with everything else by the distance to the face's middle.
        items_.push_back({distance, false, static_cast<int>(batches_.size())});
        batches_.push_back(batch);
    }
}

// The height (world units) a wall material stands, measured once from its sprite and kept in
// wallHeights_; 60 when it can't be measured.
float View3D::wallHeight(const Frame& f, std::uint8_t material)
{
    if (const auto it = wallHeights_.find(material); it != wallHeights_.end()) {
        return it->second;
    }
    // Measured from the material's "\" piece: in the middle column of its cell the wall's base
    // is at y 11.5, and its top edge is the column's first opaque pixel (y - z there).
    float height = 60;
    const auto& walls = f.view.things_.walls;
    if (material < walls.size() && !walls[material].directions[1].empty()) {
        const auto& image = walls[material].directions[1][0][0];
        if (const auto* d = f.sprites.decoded(f.sprites.indexOf(image.image)); d && d->width > 0) {
            const float sx0 = -50.0f + static_cast<float>(image.x) + static_cast<float>(d->offsetX);
            const float sy0 = -72.0f - static_cast<float>(image.y) + static_cast<float>(d->offsetY);
            const int column = static_cast<int>(11.5f - sx0);
            if (column >= 0 && column < d->width) {
                for (int row = 0; row < d->height; ++row) {
                    if (d->rgba[(static_cast<std::size_t>(row) * d->width + column) * 4 + 3] > 0) {
                        // (A few units under it: the sprite's top edge is a staircase of pixels
                        // whose transparent steps would show as a saw along the box's top.)
                        height = std::clamp(11.5f - (sy0 + static_cast<float>(row)) - 4, 24.0f, 160.0f);
                        break;
                    }
                }
            }
        }
        SDL_Log("view3d: wall %s stands %.0f high", walls[material].name.c_str(), height);
    }
    wallHeights_[material] = height;
    return height;
}

// The ground's squares in the view (floorSquares_) and the part of the world floorTexture_ holds this frame: the
// rectangle round them, on whole units. The whole of kFloorRadius round the eye where a facade's painting stands up
// from it (addFacades), whose picture lies north of where it stands.
void View3D::planFloor(const Frame& f)
{
    floorSquares_.clear();
    if (flat()) {
        // (The view's own rectangle and a little round it, on whole units, as MapView::drawFloor has it.)
        findFacades(f);
        floorLeft_ = std::floor(seenLeft_) - 1;
        floorTop_ = std::floor(seenTop_) - 1;
        floorWide_ = std::min(std::ceil(seenRight_) + 1 - floorLeft_, 2 * kFloorRadius);
        floorHigh_ = std::min(std::ceil(seenBottom_) + 1 - floorTop_, 2 * kFloorRadius);
        return;
    }
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    const int i0 = static_cast<int>(std::floor((eyeX_ - kDrawDistance) / kFloorGrid));
    const int i1 = static_cast<int>(std::floor((eyeX_ + kDrawDistance) / kFloorGrid));
    const int j0 = static_cast<int>(std::floor((eyeY_ - kDrawDistance) / kFloorGrid));
    const int j1 = static_cast<int>(std::floor((eyeY_ + kDrawDistance) / kFloorGrid));
    for (int j = j0; j <= j1; ++j) {
        for (int i = i0; i <= i1; ++i) {
            const float x = static_cast<float>(i) * kFloorGrid;
            const float y = static_cast<float>(j) * kFloorGrid;
            const float d = flatDistance(x + kFloorGrid / 2 - eyeX_, y + kFloorGrid / 2 - eyeY_);
            if (d > kDrawDistance + kFloorGrid) {
                continue;
            }
            const Cam corners[4] = {toCam(x, y, 0), toCam(x + kFloorGrid, y, 0), toCam(x + kFloorGrid, y + kFloorGrid, 0),
                                    toCam(x, y + kFloorGrid, 0)};
            // Culled: squares wholly behind the near plane, or (all in front) wholly off one side.
            bool anyFront = false;
            bool allFront = true;
            for (const auto& c : corners) {
                anyFront = anyFront || c.depth >= kNear;
                allFront = allFront && c.depth >= kNear;
            }
            if (!anyFront) {
                continue;
            }
            if (allFront) {
                bool left = true;
                bool right = true;
                for (const auto& c : corners) {
                    const float at = project(c).x;
                    left = left && at < 0;
                    right = right && at > static_cast<float>(viewW_);
                }
                if (left || right) {
                    continue;
                }
            }
            floorSquares_.push_back({x, y, d});
            x0 = std::min(x0, x);
            y0 = std::min(y0, y);
            x1 = std::max(x1, x + kFloorGrid);
            y1 = std::max(y1, y + kFloorGrid);
        }
    }
    const float cx = std::round(eyeX_), cy = std::round(eyeY_);
    if (ride_ && !sideEye_) {
        // (A ride's band is cut from the floor a little south of the eye: compositeRide.)
        x0 = std::min(x0, cx - kRideStripHalf);
        x1 = std::max(x1, cx + kRideStripHalf);
        y1 = std::max(y1, cy + kRideStripSouth + 2 * kRideStripHalf * kRideBand * static_cast<float>(viewH_) / static_cast<float>(viewW_) + 2);
    }
    findFacades(f);
    if (above_ >= 1) {
        // From above: the 2D view's rectangle (a building's painted front too is where its picture is), one size
        // wherever we are.
        floorLeft_ = std::floor(seenLeft_) - 2;
        floorTop_ = std::floor(seenTop_) - 2;
        floorWide_ = std::min(std::ceil(seenRight_ - seenLeft_) + 5, 2 * kFloorRadius);
        floorHigh_ = std::min(std::ceil(seenBottom_ - seenTop_) + 5, 2 * kFloorRadius);
        std::erase_if(floorSquares_, [&](const FloorSquare& s) {
            return s.x > floorLeft_ + floorWide_ - 1 || s.y > floorTop_ + floorHigh_ - 1 || s.x + kFloorGrid < floorLeft_ + 1 ||
                   s.y + kFloorGrid < floorTop_ + 1;
        });
        return;
    }
    if (floorSquares_.empty() || !facadeTiles_.empty()) {
        x0 = cx - kFloorRadius;
        y0 = cy - kFloorRadius;
        x1 = cx + kFloorRadius;
        y1 = cy + kFloorRadius;
    }
    // (A texel more all round, which the filter reaches.)
    floorLeft_ = std::max(x0 - 1, cx - kFloorRadius);
    floorTop_ = std::max(y0 - 1, cy - kFloorRadius);
    floorWide_ = std::min(x1 + 1, cx + kFloorRadius) - floorLeft_;
    floorHigh_ = std::min(y1 + 1, cy + kFloorRadius) - floorTop_;
}

// The floor's HD tiles behind us and beside: asked for a band a frame over the whole of kFloorRadius, so none is
// waited for when we turn round to them.
void View3D::askFloorAhead(const Frame& f)
{
    if (!f.sprites.usingPack() || !f.sprites.waitsForHd() || !facadeTiles_.empty() || sideEye_ || flat()) {
        return; // (all of it drawn, or nothing to wait for)
    }
    constexpr int kBands = 16;
    constexpr float kBand = 2 * kFloorRadius / kBands;
    floorBand_ = (floorBand_ + 1) % kBands;
    const float top = std::round(eyeY_) - kFloorRadius + static_cast<float>(floorBand_) * kBand;
    const float left = std::round(eyeX_) - kFloorRadius;
    const bool water = f.view.scanWater(f.sprites);
    const bool hd = floorTexelsPerUnit_ >= f.view.sdFloorBelow_;
    f.view.tilesNear(left - kCell, top - kCell, left + 2 * kFloorRadius, top + kBand);
    for (const std::uint32_t index : f.view.near_) {
        const auto& t = f.view.tiles_[index];
        if (t.y >= top && t.y < top + kBand) {
            f.view.hdTile(t, f.sprites, nullptr, water && hd && f.view.waterOf(t) != 0);
        }
    }
}

// Redraws floorTexture_ (made as needed): the floor planFloor found in view, from above, with the things that lie on
// it, its top left at the texture's.
void View3D::drawFloorTexture(const Frame& f)
{
    // The floor round the eye as the 2D view draws it, seen from straight above.
    // Twice the texels per world unit with the HD pack.
    float texels = f.sprites.usingPack() ? 2.0f : 1.0f;
    int size = static_cast<int>(2 * kFloorRadius * texels);
    planFloor(f);
    if (flat()) {
        // (As sharp as the 2D view's.)
        texels = std::clamp(std::ceil(f.camera.zoom), 1.0f, 4.0f);
        size = std::max({size, static_cast<int>(floorWide_ * texels), static_cast<int>(floorHigh_ * texels)});
    }
    if (!floorTexture_ || floorTextureSize_ < size) {
        if (floorTexture_) {
            SDL_DestroyTexture(floorTexture_);
        }
        floorTexture_ = SDL_CreateTexture(f.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, size, size);
        floorTextureSize_ = size;
        if (!floorTexture_) {
            SDL_Log("view3d: floor texture %dx%d: %s", size, size, SDL_GetError());
            return;
        }
    }
    floorTexelsPerUnit_ = texels;
    askFloorAhead(f);
    // A camera whose view is that rectangle (whole units).
    Camera above;
    above.zoom = texels;
    const auto look = [&](float wide, float high) {
        above.viewWidth = static_cast<int>(std::lround(wide * texels));
        above.viewHeight = static_cast<int>(std::lround(high * texels));
        above.x = floorLeft_ + wide / 2;
        above.y = floorTop_ + high / 2;
    };
    look(floorWide_, floorHigh_);

    // Drawn into the texture, then the previous render target put back.
    SDL_Texture* const previous = SDL_GetRenderTarget(f.renderer);
    SDL_SetRenderTarget(f.renderer, floorTexture_);
    SDL_SetRenderDrawColor(f.renderer, 0, 0, 0, SDL_ALPHA_OPAQUE);
    SDL_RenderClear(f.renderer);
    planGround(f);
    // (As MapView::drawFloor, straight into the texture: the tiles, what's over them, their light.)
    const bool water = f.view.prepareWater(f.renderer, f.sprites);
    f.view.drawTiles(f.renderer, above, f.sprites, texels >= f.view.sdFloorBelow_, water, f.light);
    if (!ground_.empty()) {
        drawGround(f, f.renderer, above);
    }
    cutWater(f);
    if (flat()) {
        drawDecalsAbove(f, above); // (lit with the floor)
    }
    if (shadowsOn_) {
        drawFloorLight(f);
    } else if (f.light && f.light->perPixel()) {
        const SDL_FPoint lit = floorLit();
        look(lit.x, lit.y);
        f.light->drawPerPixel(f.renderer, above);
        look(floorWide_, floorHigh_);
    } else if (f.light) {
        f.light->drawOverlay(f.renderer, above);
    }
    laps().lap("floor tiles");
    placeLava(f);
    if (flat()) {
        drawFloorAbove(f, above);
        finishLava(f);
        SDL_SetRenderTarget(f.renderer, previous);
        paintBeyond(f);
        makeDark(f);
        return;
    }

    // (Debug: lists the floor types in use, once.)
    if (debugLog()) {
        static bool listed = false;
        if (!listed) {
            listed = true;
            std::map<std::uint8_t, std::pair<int, SDL_FPoint>> used;
            for (const auto& t : f.view.tiles_) {
                auto& u = used[t.floor];
                if (u.first++ == 0) {
                    u.second = {t.x, t.y};
                }
            }
            for (const auto& [floor, u] : used) {
                if (floor < f.view.things_.floors.size()) {
                    const auto& def = f.view.things_.floors[floor];
                    SDL_Log("view3d: floor type %s: %dx%d cells, %d frames, %d tiles, e.g. at %.0f,%.0f", def.name.c_str(), def.cols,
                            def.rows, def.frames, u.first, u.second.x, u.second.y);
                }
            }
        }
    }
    // What lies on the floor goes into it, drawn as in 2D (BELOW things, pressure plates).
    const auto lightAt = [&](float x, float y) { return f.light ? f.light->sample(x, y) : Rgb{255, 255, 255}; };
    // (The floor's decals first, as the 2D scene draws them: a cave lift's stone ring under its pit.)
    // (The map's objects within the texture's reach from the object grid, in their order.)
    f.view.objectGrid_.find(eyeX_ - kFloorRadius - 1, eyeY_ - kFloorRadius - 1, eyeX_ + kFloorRadius + 1, eyeY_ + kFloorRadius + 1,
                            objectsNear_);
    for (int pass = 0; pass < 2; ++pass) {
        for (const std::uint32_t index : objectsNear_) {
            const auto& o = f.view.objects_[index];
            // Skipped: no art, neither a floor type nor a plate, drawn from the server's copy instead (its
            // extent is in liveCodes) or as its model, or past the texture's reach.
            if (!o.art || !(floorType(*o.art) || o.plate) || stood(index) || (f.liveCodes && f.liveCodes->contains(o.extent)) ||
                std::hypot(o.x - eyeX_, o.y - eyeY_) > kFloorRadius) {
                continue;
            }
            if (o.art->floorDecal != (pass == 0)) {
                continue;
            }
            if (o.plate) {
                f.view.drawPlate(f.renderer, above, o);
                continue;
            }
            const auto image = mapObjectImage(*o.art, o.extent, o.doorAngle, o.frame, o.enabled, o.xStatus, o.xStatusSince, f.time);
            if (!image) {
                continue;
            }
            if (const Sprite* s = o.colours ? f.sprites.tinted(*image, *o.colours) : f.sprites.get(*image)) {
                if (debugLog() && (s->width > 100 || s->height > 100)) {
                    static std::set<std::string> logged;
                    if (logged.insert(o.art->name).second) {
                        SDL_Log("view3d: floor %s at %.0f,%.0f: %.0fx%.0f below %d box %.0fx%.0f r%.0f z %.0f-%.0f Z %.0f classes %08X",
                                o.art->name.c_str(), o.x, o.y, s->width, s->height, o.art->below ? 1 : 0, o.art->extentWidth,
                                o.art->extentHeight, o.art->extentRadius, o.art->zSizeMin, o.art->zSizeMax, o.art->z, o.art->classes);
                    }
                }
                f.view.drawSprite(f.renderer, f.sprites, above, *s, o.x - o.art->halfWidth, o.y - o.art->halfHeight - o.art->z,
                                  lightAt(o.x, o.y));
                coverLava(*s, {o.x - o.art->halfWidth, o.y - o.art->halfHeight - o.art->z, s->width, s->height}, 255);
            }
        }
    }
    // The live drawables MapView sorts as lying on the floor (their sort y pushed back by kBelow).
    for (std::size_t i = 0; i < f.extra.size(); ++i) {
        const auto& e = f.extra[i];
        if (e.sprite && !stoodExtra_[i] && e.sortY < e.lightY - MapView::kBelow / 2 && !unseen(e)) {
            const Over o = over(e.lightX, e.lightY);
            if (o.raised()) {
                continue; // (on a building's stairs: addThings lays it there)
            }
            f.view.drawSprite(f.renderer, f.sprites, above, *e.sprite, e.x + o.x, e.y + o.y, e.light ? *e.light : lightAt(e.lightX, e.lightY),
                              -1e9f, 1e9f, e.alpha);
            coverLava(*e.sprite, {e.x + o.x, e.y + o.y, e.sprite->width, e.sprite->height}, e.alpha);
        }
    }
    finishLava(f);
    SDL_SetRenderTarget(f.renderer, previous);
    paintBeyond(f);
}

// Lays floorTexture_ on the ground (z 0) as fogged, textured quads, queued as the farthest batch
// so it's under everything.
void View3D::addFloor(const Frame& f)
{
    if (!floorTexture_) {
        return;
    }
    Batch batch{floorTexture_, nullptr, static_cast<int>(tris_.size()), 0, 255, true};
    batch.foot[3] = 3;
    // The ground's squares in view (planFloor).
    const float size = static_cast<float>(floorTextureSize_);
    if (flat()) {
        batch.place = DepthPass::Place::Floor;
        const auto corner = [&](float x, float y) {
            ClipVertex v;
            v.p = toCam(x, y, 0);
            v.u = (x - floorLeft_) * floorTexelsPerUnit_ / size;
            v.v = (y - floorTop_) * floorTexelsPerUnit_ / size;
            return v;
        };
        const float right = floorLeft_ + floorWide_, bottom = floorTop_ + floorHigh_;
        const ClipVertex quad[4] = {corner(floorLeft_, floorTop_), corner(right, floorTop_), corner(right, bottom), corner(floorLeft_, bottom)};
        emit(batch, quad, 4);
    }
    const SDL_FColor white{1, 1, 1, 1};
    for (const auto& [x0, y0, d] : floorSquares_) {
        // Split finer near the eye, so the affine texture mapping of each piece doesn't show.
        const int split = d < 90 ? 4 : d < 260 ? 2 : 1;
        const float g = kFloorGrid / static_cast<float>(split);
        for (int b = 0; b < split; ++b) {
            for (int a = 0; a < split; ++a) {
                const auto corner = [&](float x, float y) {
                    ClipVertex v;
                    v.p = toCam(x, y, 0);
                    v.u = std::clamp((x - floorLeft_) * floorTexelsPerUnit_ / size, 0.0f, 1.0f);
                    v.v = std::clamp((y - floorTop_) * floorTexelsPerUnit_ / size, 0.0f, 1.0f);
                    const float f2 = fog(flatDistance(x - eyeX_, y - eyeY_));
                    v.c = {white.r * f2, white.g * f2, white.b * f2, 1};
                    return v;
                };
                const float xa = x0 + static_cast<float>(a) * g;
                const float ya = y0 + static_cast<float>(b) * g;
                const ClipVertex quad[4] = {corner(xa, ya), corner(xa + g, ya), corner(xa + g, ya + g), corner(xa, ya + g)};
                emit(batch, quad, 4);
            }
        }
    }
    items_.push_back({1e9f, false, static_cast<int>(batches_.size())}); // under everything
    batches_.push_back(batch);
    addLava(batch);
    addWater(f, batch);
}

// The floor tiles a facade is painted on (facadeTiles_), found once a map; none where the pack has its model.
void View3D::findFacades(const Frame& f)
{
    if (facadeModelled()) {
        facadeTiles_.clear();
        facadesOf_ = {};
        return;
    }
    const std::pair<std::uint64_t, std::size_t> map{f.view.serial(), f.view.tiles_.size()};
    if (facadesOf_ == map) {
        return;
    }
    facadesOf_ = map;
    facadeTiles_.clear();
    const auto& floors = f.view.things_.floors;
    std::vector<std::uint8_t> painted;
    for (const auto& floor : floors) {
        painted.push_back(floor.name.find("Facade") != std::string::npos ? 1 : 0);
    }
    for (std::size_t i = 0; i < f.view.tiles_.size(); ++i) {
        if (const auto floor = f.view.tiles_[i].floor; floor < painted.size() && painted[floor]) {
            facadeTiles_.push_back(static_cast<std::uint32_t>(i));
        }
    }
}

void View3D::addFacades(const Frame& f)
{
    if (!floorTexture_ || facadeTiles_.empty()) {
        return;
    }
    // The ground facade tiles cover, on a grid of kRes units over the floor texture's area (a
    // tile is a 46-unit diamond from its top-left).
    constexpr float kRes = 4;
    constexpr float kTile = 46;
    const float span = 2 * kFloorRadius;
    const int n = static_cast<int>(span / kRes);
    facadeCover_.assign(static_cast<std::size_t>(n) * n, 0);
    if (debugLog()) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            std::map<int, float> south; // by 100-unit x band: the southernmost facade tile bottom
            for (const std::uint32_t index : facadeTiles_) {
                const auto& t = f.view.tiles_[index];
                auto& s = south[static_cast<int>(t.x) / 100];
                s = std::max(s, t.y + kTile);
            }
            for (const auto& [band, y] : south) {
                SDL_Log("view3d: facade x %d-%d: base y %.0f", band * 100, band * 100 + 99, y);
            }
        }
    }
    // Mark the cells each facade tile's diamond covers.
    bool any = false;
    for (const std::uint32_t index : facadeTiles_) {
        const auto& t = f.view.tiles_[index];
        // The grid cells under the tile: a cell counts when its centre is inside the diamond
        // (|dx| + |dy| within half the tile from the tile's middle).
        const int c0 = static_cast<int>((t.x - floorLeft_) / kRes);
        const int r0 = static_cast<int>((t.y - floorTop_) / kRes);
        const int cells = static_cast<int>(kTile / kRes) + 1;
        for (int r = std::max(r0, 0); r < std::min(r0 + cells, n); ++r) {
            for (int c = std::max(c0, 0); c < std::min(c0 + cells, n); ++c) {
                const float px = floorLeft_ + (static_cast<float>(c) + 0.5f) * kRes - t.x;
                const float py = floorTop_ + (static_cast<float>(r) + 0.5f) * kRes - t.y;
                if (std::abs(px - kTile / 2) + std::abs(py - kTile / 2) <= kTile / 2) {
                    facadeCover_[static_cast<std::size_t>(r) * n + c] = 1;
                    any = true;
                }
            }
        }
    }
    if (!any) {
        return;
    }
    // The picture includes the ground in front of what it shows (a courtyard before a cliff), so
    // where the building stands is where the map stops you: its invisible blockers (Extent*:
    // ExtentStoneCylinderLarge, ExtentBoxLarge...) line the foot of a facade. Per column, the
    // southern edge of those inside the facade (smoothed between them) is the base, and the
    // facade's run of rows north of it the height. South of it the facade stays on the floor;
    // a column with no blocker over it, too.
    const auto covered = [&](int c, float y) {
        const int r = static_cast<int>((y - floorTop_) / kRes);
        return c >= 0 && c < n && r >= 0 && r < n && facadeCover_[static_cast<std::size_t>(r) * n + c];
    };
    std::vector<float> base(static_cast<std::size_t>(n), -1), height(static_cast<std::size_t>(n), 0);
    // Each column's base: the southern edge of the Extent blockers standing in the facade.
    for (const auto& o : f.view.objects_) {
        if (!o.art || o.art->name.rfind("Extent", 0) != 0) {
            continue;
        }
        // Its reach: half the box's longer side, or its radius, plus 12 of slack.
        const float r = (o.art->extentBox ? std::max(o.art->extentWidth, o.art->extentHeight) * 0.5f : o.art->extentRadius) + 12;
        const int c0 = static_cast<int>((o.x - r - floorLeft_) / kRes);
        const int c1 = static_cast<int>((o.x + r - floorLeft_) / kRes);
        for (int c = std::max(c0, 0); c <= std::min(c1, n - 1); ++c) {
            const float dx = floorLeft_ + (static_cast<float>(c) + 0.5f) * kRes - o.x;
            if (std::abs(dx) > r) {
                continue;
            }
            const float y = o.y + std::sqrt(r * r - dx * dx) * 0.5f; // (between centre and edge)
            if (covered(c, o.y) && y > base[static_cast<std::size_t>(c)]) {
                base[static_cast<std::size_t>(c)] = y;
            }
        }
    }
    {
        // Smoothed along the facade (a 9-column average of the columns that have one).
        std::vector<float> smooth(base);
        for (int c = 0; c < n; ++c) {
            if (base[static_cast<std::size_t>(c)] < 0) {
                continue;
            }
            float sum = 0;
            int k = 0;
            for (int d = -4; d <= 4; ++d) {
                if (c + d >= 0 && c + d < n && base[static_cast<std::size_t>(c + d)] >= 0) {
                    sum += base[static_cast<std::size_t>(c + d)];
                    ++k;
                }
            }
            smooth[static_cast<std::size_t>(c)] = sum / static_cast<float>(k);
        }
        base.swap(smooth);
    }
    // Each column's height: the run of covered rows north of its base.
    for (int c = 0; c < n; ++c) {
        if (base[static_cast<std::size_t>(c)] < 0) {
            continue;
        }
        float top = base[static_cast<std::size_t>(c)] - kRes;
        while (covered(c, top - kRes)) {
            top -= kRes;
        }
        // (At most what the floor texture holds above the base, and no taller than a cliff's art.)
        height[static_cast<std::size_t>(c)] =
            std::min({base[static_cast<std::size_t>(c)] - top, base[static_cast<std::size_t>(c)] - floorTop_ - 8, 450.0f});
    }
    // The floor texture as a sprite, for addFace's mapping (logical size: world units).
    const float size = static_cast<float>(floorTextureSize_);
    floorSprite_ = Sprite{};
    floorSprite_.texture = floorTexture_;
    floorSprite_.width = span;
    floorSprite_.height = span;
    floorSprite_.rect = {0, 0, size, size};
    floorSprite_.hd = true;
    // Each column's surface, its base meeting the next column's (no steps), both sides.
    const auto edgeBase = [&](int c) {
        const float a = c > 0 ? base[static_cast<std::size_t>(c - 1)] : -1;
        const float b = c < n ? base[static_cast<std::size_t>(c)] : -1;
        return a < 0 ? b : b < 0 ? a : (a + b) / 2;
    };
    // The standing surfaces, one per kRes column.
    for (int c = 0; c < n; ++c) {
        if (base[static_cast<std::size_t>(c)] < 0) {
            continue;
        }
        const float x0 = floorLeft_ + static_cast<float>(c) * kRes;
        const float x1 = x0 + kRes;
        const float y0 = edgeBase(c);
        const float y1 = edgeBase(c + 1);
        const float mid = (x0 + x1) / 2;
        if (std::hypot(mid - eyeX_, (y0 + y1) / 2 - eyeY_) > kDrawDistance + 40) {
            continue;
        }
        // Not where the base runs nearly north-south (the oblique picture has nothing for a
        // surface turned so: its columns smear), nor a sliver of a column or two.
        if (std::abs(y1 - y0) > 2.5f * kRes) {
            continue;
        }
        // Only columns in a run of at least 4 with a base (counting stops at 4).
        int run = 1;
        for (int d = c - 1; d >= 0 && base[static_cast<std::size_t>(d)] >= 0 && run < 4; --d) {
            ++run;
        }
        for (int d = c + 1; d < n && base[static_cast<std::size_t>(d)] >= 0 && run < 4; ++d) {
            ++run;
        }
        if (run < 4) {
            continue;
        }
        addFace(floorSprite_, floorLeft_, floorTop_, x0, y0, x1, y1, x0, y0, x1, y1, 0, height[static_cast<std::size_t>(c)],
                nullptr, true);
    }
}
void View3D::addWallFace(const Sprite& s, float sx0, float sy0, float ax, float ay, float bx, float by, float mx0, float my0,
                         float mx1, float my1, float height, const LightMap* light, float nudge)
{
    // Taller than pictured (the pictures alone make walls barely over a head), the picture
    // stretched up evenly: one piece, no seam.
    addFace(s, sx0, sy0, ax, ay, bx, by, mx0, my0, mx1, my1, 0, height * (1 + raised()), light, false, 1 / (1 + raised()), 0,
            nudge);
}

const nox::things::WallImage* View3D::wallImage(const Frame& f, const nox::map::Wall& w)
{
    // As drawScene picks it: the windowed pieces for window walls, the cracked one for a wall that
    // can be broken; the back image always (there's no front in 3D).
    const auto& walls = f.view.things_.walls;
    if (w.material >= walls.size()) {
        return nullptr;
    }
    const auto& dirs = walls[w.material].directions;
    std::size_t dir = w.direction & 0x7F;
    std::size_t variant = w.variant;
    if (f.view.windows_.contains(MapView::wallKey(w.x, w.y)) && dir <= 1) {
        dir += 11;  // directions 11 and 12: the windowed pieces of 0 and 1
        if (dir < dirs.size() && variant >= dirs[dir].size()) {
            variant = 0;  // (fewer windowed variants: the first)
        }
    }
    if (dir >= dirs.size() || variant >= dirs[dir].size()) {
        return nullptr;
    }
    const auto& slots = dirs[dir][variant];
    return &slots[wallSlot(slots, false, f.view.breakableStanding_.contains(MapView::wallKey(w.x, w.y)))];
}

void View3D::wallLayers(const Frame& f, const nox::map::Wall& w, std::vector<WallLayer>& out)
{
    out.clear();
    const auto* image = wallImage(f, w);
    if (!image) {
        return;
    }
    // A picture's top-left in the world: a wall image sits at (23x - 50 + dx, 23y - 72 - dy) plus the
    // image's own offset, as map_view.hpp describes.
    const auto layer = [&](const nox::map::Wall& c, const nox::things::WallImage& im) {
        const Sprite* s = f.sprites.get(im.image);
        if (!s || !s->texture) {
            return WallLayer{};
        }
        return WallLayer{s, static_cast<float>(c.x) * kCell - 50 + static_cast<float>(im.x) + s->offsetX,
                         static_cast<float>(c.y) * kCell - 72 - static_cast<float>(im.y) + s->offsetY};
    };
    // Its own, then the neighbours it carries straight on into across the corners its arms reach:
    // in the 2D view their pictures overlap its own and fill each other's clear ends. Each is its
    // own sprite (the pack's HD one when there is one), drawn as a layer on the same faces, so
    // nothing is combined on the CPU (the HD pictures are on the GPU only) and no copy is kept.
    struct Part {
        WallLayer layer;
        int row, column; ///< its cell: the 2D view draws the walls row by row (byRow)
    };
    std::array<Part, 5> parts{};
    int n = 0;
    if (const WallLayer own = layer(w, *image); own.sprite) {
        parts[static_cast<std::size_t>(n++)] = {own, w.y, w.x};
    } else {
        return;
    }
    const std::size_t dir = w.direction & 0x7F;
    if (dir < std::size(kEdgeFlags)) {
        constexpr int kCorner[4][3] = {{1, 1, -1}, {2, -1, -1}, {4, 1, 1}, {8, -1, 1}}; // flag, dx, dy
        constexpr std::uint8_t kOpposite[4] = {8, 4, 2, 1};  // the neighbour's arm back into the shared corner
        for (int k = 0; k < 4; ++k) {
            if (!(kEdgeFlags[dir] & kCorner[k][0])) {
                continue;
            }
            const nox::map::Wall* const beside =
                wallPoints_.find(WallPoints::cell(MapView::wallKey(w.x + kCorner[k][1], w.y + kCorner[k][2]))).wall;
            if (!beside) {
                continue;
            }
            const nox::map::Wall& c = *beside;
            const std::size_t cd = c.direction & 0x7F;
            if (cd >= std::size(kEdgeFlags) || !(kEdgeFlags[cd] & kOpposite[k])) {
                continue; // (not carrying on into this corner)
            }
            if (const auto* ci = wallImage(f, c)) {
                if (const WallLayer l = layer(c, *ci); l.sprite) {
                    parts[static_cast<std::size_t>(n++)] = {l, c.y, c.x};
                }
            }
        }
    }
    // In the 2D view's order (row by row, west to east): each over the ones before.
    std::sort(parts.begin(), parts.begin() + n,
              [](const Part& a, const Part& b) { return a.row != b.row ? a.row < b.row : a.column < b.column; });
    for (int i = 0; i < n; ++i) {
        out.push_back(parts[static_cast<std::size_t>(i)].layer);
    }
    if (debugLog()) {
        static std::set<std::pair<std::uint8_t, bool>> logged; // (again when it turns HD)
        if (logged.insert({w.material, out[0].sprite->hd}).second) {
            float tw = 0, th = 0;
            SDL_GetTextureSize(out[0].sprite->texture, &tw, &th);
            const std::int32_t index = f.sprites.indexOf(image->image);
            const auto* packed = f.sprites.hdPackEntry(index);
            SDL_Log("view3d: wall %s image %d: %s, %.0fx%.0f logical, %.0fx%.0f in its texture; the pack's %s (%s)",
                    f.view.things_.walls[w.material].name.c_str(), static_cast<int>(index), out[0].sprite->hd ? "HD" : "original",
                    out[0].sprite->width, out[0].sprite->height, out[0].sprite->rect.w, out[0].sprite->rect.h,
                    packed ? "HD entry" : "none", std::string(f.sprites.packName(index)).c_str());
        }
    }
}

void View3D::addWalls(const Frame& f)
{
    const auto& things = f.view.things_;
    const float tanPitch = std::tan(pitch_);  // the crosshair ray's rise per unit of depth
    // Which corners walls end at, to close the free ends only; and of a wall set (its models are cut to fit their own
    // kind alone).
    wallPoints_.clear();
    const auto inRange = [&](const nox::map::Wall& w) {
        return std::hypot(static_cast<float>(w.x) * kCell + 11.5f - eyeX_, static_cast<float>(w.y) * kCell + 11.5f - eyeY_) <=
               kDrawDistance + 40;
    };
    // The ways arms leave each point (centres and corners), as a bit per compass octant: an arm
    // is run on past a point only where nothing carries straight on from it (an angle), else
    // the two would overlap in one plane.
    const auto octant = [](float dx, float dy) {
        const int a = static_cast<int>(std::lround(std::atan2(dy, dx) / (kPi / 4))) & 7;
        return static_cast<std::uint8_t>(1u << a);
    };
    static std::vector<WallArm> arms;
    // The walls near the eye, from the wall grid (those a walk of them all finds in range, in its
    // order): a wall's centre, half a cell into it, within the draw distance and 40.
    const auto& all = f.view.walls();
    f.view.wallGrid().findAround(eyeX_, eyeY_, eyeX_, eyeY_, kDrawDistance + 40 + kCell, wallsNear_);
    // First pass, over the walls in range: count the arms ending at each point and the ways they
    // leave it.
    for (const std::uint32_t index : wallsNear_) {
        const auto& w = all[index];
        if (!inRange(w)) {
            continue;
        }
        wallPoints_.at(WallPoints::cell(MapView::wallKey(w.x, w.y))).wall = &w; // (wallLayers' neighbours)
        arms.clear();
        wallArms(w, arms);
        for (const auto& a : arms) {
            const auto end = [&](float x, float y) {
                ++wallPoints_.at(WallPoints::point(x, y)).ends;
                ++wallPoints_.at(WallPoints::point(x, y, w.material)).ends;
            };
            end(a.bx, a.by);
            if (a.capA) {
                end(a.ax, a.ay);
            }
            wallPoints_.at(WallPoints::point(a.ax, a.ay)).ways |= octant(a.bx - a.ax, a.by - a.ay);
            wallPoints_.at(WallPoints::point(a.bx, a.by)).ways |= octant(a.ax - a.bx, a.ay - a.by);
        }
    }

    wallLines_.clear();
    const float h = kWallThickness / 2;
    // Second pass: each arm stood up as a box kWallThickness thick.
    for (const std::uint32_t index : wallsNear_) {
        const auto& w = all[index];
        if (!inRange(w) || w.material >= things.walls.size()) {
            continue;
        }
        // The pack's model of it when there's one (drawn whole, below), else its pictures on boxes.
        const WallAsset* model = wallAsset(f, w);
        if (model && !wallHigh(*model) && !store_->ready(model->piece->mesh)) {
            model = nullptr; // (on its way)
        }
        if (model || flat()) {
            wallLayers_.clear(); // (from above only where it is: addWallAbove draws what's seen of it)
        } else {
            wallLayers(f, w, wallLayers_);
            if (wallLayers_.empty()) {
                continue;
            }
        }
        const float pictured = wallHeight(f, w.material);
        const float height = model && flat() ? assets_->meshes()[model->piece->mesh].hi[1] * (assets_->first() ? 1 : 1 + raised()) : model ? addWallAsset(w, *model) : pictured * (1 + raised());
        if (model && shadowsOn_) {
            shadowWalls_.push_back({&w, model});
        }
        // The minimap's seen walls: in a game those the 2D view would mark (reached by the sight, or
        // drawn there); with no sight, one whose centre is in front of (or just behind) the eye.
        if (const std::uint16_t cell = MapView::wallKey(w.x, w.y); !f.view.seenWalls_.test(cell)) {
            if (sight_) {
                f.view.seenWalls_.sightReached(sight_->region(), w.x, w.y);
                if (sight_->wallRegion().wallDraw(w.x, w.y, w.direction, f.view.windows_.contains(cell))) {
                    f.view.seenWalls_.drawn(cell);
                }
            } else if (toCam(static_cast<float>(w.x) * kCell + 11.5f, static_cast<float>(w.y) * kCell + 11.5f, 0).depth > -30) {
                f.view.seenWalls_.drawn(cell);
            }
        }
        arms.clear();
        wallArms(w, arms);
        for (const auto& arm : arms) {
            const float len = std::hypot(arm.bx - arm.ax, arm.by - arm.ay);
            if (len < 0.5f) {
                continue;
            }
            const float dx = (arm.bx - arm.ax) / len;
            const float dy = (arm.by - arm.ay) / len;
            // From a centre, back by the half thickness, so arms at an angle close their corner;
            // and on through a corner another wall meets at an angle, for the same reason (else
            // a wedge between them shows what's behind). Where the next piece carries straight
            // on the two meet exactly at the corner (no overlap to fight over in the depth
            // buffer): its picture's clear ends are filled from the neighbour's (wallLayers).
            const WallPoints::Entry& from = wallPoints_.find(WallPoints::point(arm.ax, arm.ay));
            const WallPoints::Entry& to = wallPoints_.find(WallPoints::point(arm.bx, arm.by));
            const bool straightOnA = from.ways & octant(-dx, -dy);
            const bool straightOnB = to.ways & octant(dx, dy);
            const bool sharedEnd = to.ends > 1;
            const float backA = arm.capA || straightOnA ? 0.0f : h;
            const float onB = !sharedEnd || straightOnB ? 0.0f : h;
            const float ax = arm.ax - dx * backA;
            const float ay = arm.ay - dy * backA;
            const float bx = arm.bx + dx * onB;
            const float by = arm.by + dy * onB;
            const float nx = -dy * h; // a side's offset
            const float ny = dx * h;
            wallLines_.push_back({ax, ay, bx, by, height, model ? model->half : h, model != nullptr});
            // The two sides, textured from the centre line; the free ends closed. Each picture a
            // layer, later ones a hair nearer the eye (the 2D view's order wins the depth test).
            const bool capB = arm.capB && !sharedEnd; // (end caps only where no other arm meets the end)
            const bool capA = arm.capA && from.ends == 1;
            for (std::size_t i = 0; i < wallLayers_.size(); ++i) {
                const auto& [s, sx0, sy0] = wallLayers_[i];
                const float nudge = kLayerNudge * static_cast<float>(i);
                addWallFace(*s, sx0, sy0, ax - nx, ay - ny, bx - nx, by - ny, ax, ay, bx, by, pictured, f.light, nudge);
                addWallFace(*s, sx0, sy0, bx + nx, by + ny, ax + nx, ay + ny, bx, by, ax, ay, pictured, f.light, nudge);
                if (capB) {
                    addWallFace(*s, sx0, sy0, bx - nx, by - ny, bx + nx, by + ny, bx, by, bx, by, pictured, f.light, nudge);
                }
                if (capA) {
                    addWallFace(*s, sx0, sy0, ax + nx, ay + ny, ax - nx, ay - ny, ax, ay, ax, ay, pictured, f.light, nudge);
                }
            }
            // The crosshair's ray (flat forward, rising by the pitch) against the wall's line.
            if (const auto hit = crosshairCross(ax, ay, bx, by)) {
                const auto [t, u] = *hit;
                const float z = eyeZ_ + t * tanPitch;
                // A hit: in front, nearer than any so far, within the wall's length and its height.
                if (t > std::max(kNear, pickFrom_) && t < pickDepth_ && u >= 0 && u <= 1 && z >= 0 && z <= height) {
                    pickDepth_ = t;
                    pick_ = SDL_FPoint{ax + (bx - ax) * u, ay + (by - ay) * u}; // the wall's foot there
                    pickThing_ = false;
                }
            }
        }
    }
}

std::optional<std::pair<float, float>> View3D::crosshairCross(float ax, float ay, float bx, float by) const
{
    const float ex = bx - ax;
    const float ey = by - ay;
    const float denom = cos_ * ey - sin_ * ex;  // cross(forward, edge): 0 when they're parallel
    if (std::abs(denom) <= 1e-5f) {
        return std::nullopt;
    }
    const float qx = ax - eyeX_;
    const float qy = ay - eyeY_;
    return std::pair{(qx * ey - qy * ex) / denom, (qx * sin_ - qy * cos_) / denom};
}

bool View3D::addOnWall(const Frame& f, const Sprite& s, float sx, float sy, const MapView::Object& o, const LightMap* light)
{
    (void)f;
    // The nearest wall line to it, within reach of a thing hung on it.
    constexpr float kReach = 26;
    const WallLine* best = nullptr;
    float bestDistance = kReach;
    for (const auto& l : wallLines_) {
        const float ex = l.bx - l.ax;
        const float ey = l.by - l.ay;
        const float len2 = ex * ex + ey * ey;
        if (len2 < 1e-3f) {
            continue;
        }
        // The nearest point of the line (u clamped to the segment).
        const float u = std::clamp(((o.x - l.ax) * ex + (o.y - l.ay) * ey) / len2, 0.0f, 1.0f);
        const float d = flatDistance(o.x - (l.ax + ex * u), o.y - (l.ay + ey * u));
        if (d < bestDistance) {
            bestDistance = d;
            best = &l;
        }
    }
    if (!best) {
        return false;
    }
    // A plane along the wall, just off its face on the thing's side, long enough for the whole
    // picture (addFace keeps only the part inside it); seen from that side only.
    const float ex = best->bx - best->ax;
    const float ey = best->by - best->ay;
    const float len = std::hypot(ex, ey);
    const float dx = ex / len;
    const float dy = ey / len;
    float nx = -dy;
    float ny = dx;
    if (nx * (o.x - best->ax) + ny * (o.y - best->ay) < 0) {
        nx = -nx;
        ny = -ny;
    }
    const float off = kWallThickness / 2 + 0.75f;
    const float px = best->ax + nx * off - dx * 60;
    const float py = best->ay + ny * off - dy * 60;
    const float qx = best->bx + nx * off + dx * 60;
    const float qy = best->by + ny * off + dy * 60;
    // (addFace shows the side (dy, -dx) of a -> b points to: ours is n.)
    if (dy * nx - dx * ny > 0) {
        addFace(s, sx, sy, px, py, qx, qy, px, py, qx, qy, 0, 250, light, false);  // (250 tall: addFace keeps only the picture's rows)
    } else {
        addFace(s, sx, sy, qx, qy, px, py, qx, qy, px, py, 0, 250, light, false);
    }
    // The crosshair on its picture: its foot (a lever's use, as the 2D cursor on it).
    if (const auto hit = crosshairCross(px, py, qx, qy)) {
        const auto [t, u] = *hit;
        if (t > std::max(kNear, pickFrom_) && t < pickDepth_ && u >= 0 && u <= 1) {
            const float hx = px + (qx - px) * u;
            const float hy = py + (qy - py) * u;
            const float z = eyeZ_ + t * std::tan(pitch_);
            // A hit only on the picture's own rectangle (sprite row = y - z, as in 2D).
            const float col = hx - sx;
            const float row = hy - z - sy;
            if (col >= 0 && col < s.width && row >= 0 && row < s.height) {
                pickDepth_ = t;
                pick_ = SDL_FPoint{o.x, o.y};
                pickThing_ = true;
            }
        }
    }
    return true;
}

void View3D::addCap(const Sprite& s, float sx0, float sy0, const SDL_FPoint* corners, int n, float z, const LightMap* light,
                    float zScale)
{
    float tw = 0, th = 0;
    SDL_GetTextureSize(s.texture, &tw, &th);
    if (tw <= 0 || th <= 0 || s.width <= 0 || s.height <= 0 || n < 3 || n > 8) {
        return;
    }
    float cx = 0, cy = 0;
    for (int i = 0; i < n; ++i) {
        cx += corners[i].x / static_cast<float>(n);
        cy += corners[i].y / static_cast<float>(n);
    }
    const float distance = std::hypot(cx - eyeX_, cy - eyeY_);
    const float rw = s.imageWidth();  // (a material sprite's image is the left half when its material bytes are beside it)
    const SDL_FColor colour = shade(light ? light->sample(cx, cy) : Rgb{255, 255, 255}, distance);
    // A fan from the centre, each triangle split once more, so the affine mapping holds.
    Batch batch{s.texture, &s, static_cast<int>(tris_.size()), 0, 255, s.hd};
    batch.foot[3] = light ? 1.0f : 0.0f;
    const auto vertex = [&](float x, float y) {
        ClipVertex v;
        v.p = toCam(x, y, z);
        const float px = std::clamp(x - sx0, 0.5f, s.width - 0.5f);
        const float py = std::clamp(y - z * zScale - sy0, 0.5f, s.height - 0.5f);
        v.u = (s.rect.x + px * rw / s.width) / tw;
        v.v = (s.rect.y + py * s.rect.h / s.height) / th;
        v.c = colour;
        return v;
    };
    for (int i = 0; i < n; ++i) {
        const SDL_FPoint& a = corners[i];
        const SDL_FPoint& b = corners[(i + 1) % n];
        const float mx = (a.x + b.x) / 2;
        const float my = (a.y + b.y) / 2;
        const ClipVertex t1[3] = {vertex(cx, cy), vertex(a.x, a.y), vertex(mx, my)};
        const ClipVertex t2[3] = {vertex(cx, cy), vertex(mx, my), vertex(b.x, b.y)};
        emit(batch, t1, 3);
        emit(batch, t2, 3);
    }
    if (batch.count > 0) {
        items_.push_back({distance - 0.5f, false, static_cast<int>(batches_.size())}); // over its own sides
        batches_.push_back(batch);
    }
}

// The bounding box of an image's pixels with alpha over 16 (the whole image if none); cached by
// image.
SDL_Rect View3D::opaqueBounds(const Frame& f, std::int32_t image)
{
    if (image >= nox::things::kModImageBase && f.sprites.modImages().get() != opaqueMods_) {
        // (noxcpp) A mod's pictures changed (another game's set): their numbers name others now.
        opaqueMods_ = f.sprites.modImages().get();
        opaque_.erase(opaque_.lower_bound(nox::things::kModImageBase), opaque_.end());
    }
    if (const auto it = opaque_.find(image); it != opaque_.end()) {
        return it->second;
    }
    SDL_Rect r{0, 0, 0, 0};
    if (const auto* d = image >= 0 ? f.sprites.decoded(image) : nullptr; d && d->width > 0 && d->height > 0) {
        int x0 = d->width, y0 = d->height, x1 = -1, y1 = -1;
        for (int y = 0; y < d->height; ++y) {
            for (int x = 0; x < d->width; ++x) {
                if (d->rgba[(static_cast<std::size_t>(y) * d->width + x) * 4 + 3] > 16) {
                    x0 = std::min(x0, x);
                    y0 = std::min(y0, y);
                    x1 = std::max(x1, x);
                    y1 = std::max(y1, y);
                }
            }
        }
        if (x1 >= x0) {
            r = {x0, y0, x1 - x0 + 1, y1 - y0 + 1};
        } else {
            r = {0, 0, d->width, d->height};
        }
    }
    opaque_[image] = r;
    return r;
}

std::int32_t View3D::castShadow(const Frame& f, const Sprite& s, std::int32_t image, float sx, float sy, float base, float up)
{
    if (image < 0) {
        return -1;
    }
    const ShadowInfo& sh = shadowInfo(f, image);
    if (!sh.any || sh.body.w <= 0 || sh.body.h <= 0) {
        return -1;
    }
    if (shadowsOn_) {
        return image; // (castCard's instead)
    }
    const float distance = std::hypot(sx + static_cast<float>(sh.body.x + sh.body.w / 2) - eyeX_, base - eyeY_);
    if (up > 1) {
        // (As drawShadows lays it, but over what's drawn.)
        float tw = 0, th = 0;
        if (!depth_ || distance > kDrawDistance || !SDL_GetTextureSize(s.texture, &tw, &th) || tw <= 0 || th <= 0) {
            return image;
        }
        Batch batch{s.texture, &s, static_cast<int>(tris_.size()), 0, static_cast<std::uint8_t>(kShadowAlpha * 255), s.hd};
        const auto corner = [&](int x, int y) {
            const float row = sy + static_cast<float>(y);
            const float h = std::max(0.0f, base - row);
            ClipVertex cv;
            cv.p = toCam(sx + static_cast<float>(x) + h * kShadowX, std::max(base, row) + h * kShadowY, up + 0.3f);
            cv.u = (s.rect.x + static_cast<float>(x) * s.imageWidth() / s.width) / tw;
            cv.v = (s.rect.y + static_cast<float>(y) * s.rect.h / s.height) / th;
            cv.c = {0, 0, 0, kShadowAlpha};
            return cv;
        };
        const SDL_Rect& b = sh.body;
        const ClipVertex quad[4] = {corner(b.x, b.y), corner(b.x + b.w, b.y), corner(b.x + b.w, b.y + b.h), corner(b.x, b.y + b.h)};
        emit(batch, quad, 4);
        items_.push_back({distance + 8, false, static_cast<int>(batches_.size())}); // (before who casts it)
        batches_.push_back(batch);
        return image;
    }
    if (distance < kFloorRadius) {
        Caster c;
        c.sprite = &s;
        c.body = sh.body;
        c.left = sx + static_cast<float>(sh.body.x);
        c.base = base;
        c.top = sy + static_cast<float>(sh.body.y);
        casters_.push_back(c);
    }
    return image;
}

void View3D::drawShadows(const Frame& f)
{
    if (casters_.empty() || !floorTexture_ || shadowsOn_) {
        return;
    }
    SDL_Texture* const previous = SDL_GetRenderTarget(f.renderer);
    SDL_SetRenderTarget(f.renderer, floorTexture_);
    SDL_BlendMode blend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(f.renderer, &blend);
    SDL_SetRenderDrawBlendMode(f.renderer, SDL_BLENDMODE_BLEND); // (the boxes' untextured shadows)
    const auto at = [&](float x, float y) {
        return SDL_FPoint{(x - floorLeft_) * floorTexelsPerUnit_, (y - floorTop_) * floorTexelsPerUnit_};
    };
    const SDL_FColor dark{0, 0, 0, kShadowAlpha};
    static constexpr int kQuad[6] = {0, 1, 2, 0, 2, 3};
    for (const Caster& c : casters_) {
        if (c.sprite) {
            // The body's rows: row y (height base - y) falls (x + h kShadowX, base + h kShadowY);
            // rows under the base lie where they are.
            const Sprite& s = *c.sprite;
            float tw = 0, th = 0;
            if (!s.texture || !SDL_GetTextureSize(s.texture, &tw, &th) || tw <= 0 || th <= 0 || s.width <= 0 || s.height <= 0) {
                continue;
            }
            const float right = c.left + static_cast<float>(c.body.w);
            const float bottomRow = c.top + static_cast<float>(c.body.h);
            const float hTop = std::max(0.0f, c.base - c.top);
            const float hBottom = std::max(0.0f, c.base - bottomRow);
            const float u0 = (s.rect.x + static_cast<float>(c.body.x) * s.imageWidth() / s.width) / tw;
            const float u1 = (s.rect.x + static_cast<float>(c.body.x + c.body.w) * s.imageWidth() / s.width) / tw;
            const float v0 = (s.rect.y + static_cast<float>(c.body.y) * s.rect.h / s.height) / th;
            const float v1 = (s.rect.y + static_cast<float>(c.body.y + c.body.h) * s.rect.h / s.height) / th;
            const auto ground = [&](float x, float h, float y) { return at(x + h * kShadowX, (h > 0 ? c.base : y) + h * kShadowY); };
            const SDL_Vertex v[4] = {{ground(c.left, hTop, c.top), dark, {u0, v0}},
                                     {ground(right, hTop, c.top), dark, {u1, v0}},
                                     {ground(right, hBottom, bottomRow), dark, {u1, v1}},
                                     {ground(c.left, hBottom, bottomRow), dark, {u0, v1}}};
            SDL_RenderGeometry(f.renderer, s.texture, v, 4, kQuad, 6);
        } else {
            // The box: the outline of its foot and its top laid along the light (a convex hull).
            SDL_FPoint p[8];
            for (int i = 0; i < 4; ++i) {
                p[i] = c.corners[i];
                p[i + 4] = {c.corners[i].x + c.height * kShadowX, c.corners[i].y + c.height * kShadowY};
            }
            std::sort(std::begin(p), std::end(p), [](const SDL_FPoint& a, const SDL_FPoint& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
            SDL_FPoint hull[16];
            int n = 0;
            const auto cross = [](const SDL_FPoint& o, const SDL_FPoint& a, const SDL_FPoint& b) {
                return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
            };
            for (int i = 0; i < 8; ++i) {
                while (n >= 2 && cross(hull[n - 2], hull[n - 1], p[i]) <= 0) {
                    --n;
                }
                hull[n++] = p[i];
            }
            for (int i = 6, lower = n + 1; i >= 0; --i) {
                while (n >= lower && cross(hull[n - 2], hull[n - 1], p[i]) <= 0) {
                    --n;
                }
                hull[n++] = p[i];
            }
            --n; // (the first again)
            if (n < 3) {
                continue;
            }
            SDL_Vertex v[16];
            int indices[42];
            int k = 0;
            for (int i = 0; i < n; ++i) {
                v[i] = {at(hull[i].x, hull[i].y), dark, {0, 0}};
            }
            for (int i = 1; i + 1 < n; ++i) {
                indices[k++] = 0;
                indices[k++] = i;
                indices[k++] = i + 1;
            }
            SDL_RenderGeometry(f.renderer, nullptr, v, n, indices, k);
        }
    }
    SDL_SetRenderDrawBlendMode(f.renderer, blend);
    SDL_SetRenderTarget(f.renderer, previous);
}

const View3D::ShadowInfo& View3D::columnFit(const Frame& f, std::int32_t image)
{
    const ShadowInfo& info = shadowInfo(f, image);
    if (info.columnMeasured) {
        return info;
    }
    info.columnMeasured = true;
    static_assert(std::tuple_size_v<decltype(info.columnRadius)> == kColumnRings + 1);
    const auto* d = image >= 0 ? f.sprites.decoded(image) : nullptr;
    const SDL_Rect body = info.body;
    if (!d || info.width <= 0 || d->width != info.width || body.w < 6 || body.h < 6) {
        return info;
    }
    // Its solid pixels' span at a row (not its ground shadow; the two rows a ring's middle falls
    // between): its half width and middle (the art isn't always centred in its picture).
    struct Span {
        float half = 0, middle = 0;
    };
    const auto spanAt = [&](float row) {
        int left = body.x + body.w, right = body.x - 1;
        const int r0 = static_cast<int>(std::floor(row));
        for (int y = std::max(body.y, r0); y <= std::min(body.y + body.h - 1, r0 + 1); ++y) {
            for (int x = body.x; x < body.x + body.w; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * d->width + x;
                if (d->rgba[i * 4 + 3] > 16 && !info.mask[i]) {
                    left = std::min(left, x);
                    right = std::max(right, x);
                }
            }
        }
        if (right < left) {
            return Span{1, static_cast<float>(body.x) + static_cast<float>(body.w) / 2};
        }
        return Span{std::max(static_cast<float>(right - left + 1) / 2, 1.0f), static_cast<float>(left + right + 1) / 2};
    };
    const auto halfAt = [&](float row) { return spanAt(row).half; };
    // The base's ring spans its radius below its middle row, the lid's its radius above its own:
    // each found from the other (three rounds settle it).
    const float top = static_cast<float>(body.y);
    const float bottom = static_cast<float>(body.y + body.h);
    float base = static_cast<float>(body.w) / 2;
    float lid = base;
    for (int round = 0; round < 3; ++round) {
        base = std::max(halfAt(bottom - base), 1.0f);
        lid = std::max(halfAt(top + lid), 1.0f);
    }
    const float side = bottom - top - base - lid;
    if (side < 6) {
        return info; // (wider than tall: a lump, not a column)
    }
    info.columnSide = side;
    info.columnBaseRow = bottom - base;
    for (int j = 0; j <= kColumnRings; ++j) {
        const float z = side * static_cast<float>(j) / kColumnRings;
        const Span span = spanAt(info.columnBaseRow - z);
        info.columnRadius[static_cast<std::size_t>(j)] = span.half;
        info.columnMiddle[static_cast<std::size_t>(j)] = span.middle;
    }
    // A ring within the lid's rows (or the base's) no wider there than the lid's own ellipse is
    // hidden behind it in the picture (a column's thin top under a wide cap): as the nearest ring
    // that isn't.
    std::array<bool, kColumnRings + 1> hidden{};
    for (int j = 1; j < kColumnRings; ++j) {
        const float z = side * static_cast<float>(j) / kColumnRings;
        const float r = info.columnRadius[static_cast<std::size_t>(j)];
        const auto under = [&](float radius, float rows) {
            return rows < radius && r <= std::sqrt(radius * radius - rows * rows) + 1;
        };
        hidden[static_cast<std::size_t>(j)] = under(lid, side - z) || under(base, z);
    }
    for (int j = 1; j < kColumnRings; ++j) {
        if (!hidden[static_cast<std::size_t>(j)]) {
            continue;
        }
        for (int k = 1; k < kColumnRings; ++k) {
            const int seen = j <= kColumnRings / 2 ? j + k : j - k; // (toward the middle)
            if (seen <= 0 || seen >= kColumnRings) {
                break;
            }
            if (!hidden[static_cast<std::size_t>(seen)]) {
                info.columnRadius[static_cast<std::size_t>(j)] = info.columnRadius[static_cast<std::size_t>(seen)];
                break;
            }
        }
    }
    return info;
}

const View3D::ShadowInfo& View3D::shadowInfo(const Frame& f, std::int32_t image)
{
    if (image >= nox::things::kModImageBase && f.sprites.modImages().get() != shadowMods_) {
        // (noxcpp) A mod's pictures changed (another game's set): their numbers name others now.
        shadowMods_ = f.sprites.modImages().get();
        std::erase_if(painted_, [](const auto& p) {
            const bool mods = p.first >= nox::things::kModImageBase;
            if (mods) {
                SDL_DestroyTexture(p.second);
            }
            return mods;
        });
        std::erase_if(shadows_, [](const auto& kv) { return kv.first >= nox::things::kModImageBase; });
        if (depth_) {
            depth_->forgetMasks();
        }
    }
    auto [it, created] = shadows_.try_emplace(image);
    ShadowInfo& info = it->second;
    if (!created) {
        return info;
    }
    const auto* d = image >= 0 ? f.sprites.decoded(image) : nullptr;
    if (!d || d->width <= 0 || d->height <= 0) {
        return info;
    }
    static_cast<BakedShadow&>(info) = findBakedShadow(d->rgba, d->width, d->height);
    if (debugLog()) {
        // (Debug: NOXSDL_VIEW3D_SHADOWDUMP=<folder>: each picture looked at, its shadow in red.)
        if (const char* dir = SDL_getenv("NOXSDL_VIEW3D_SHADOWDUMP"); dir && *dir) {
            if (SDL_Surface* out = SDL_CreateSurface(info.width, info.height, SDL_PIXELFORMAT_RGBA32)) {
                for (int y = 0; y < info.height; ++y) {
                    auto* row = static_cast<std::uint8_t*>(out->pixels) + static_cast<std::size_t>(y) * out->pitch;
                    for (int x = 0; x < info.width; ++x) {
                        const std::size_t i = static_cast<std::size_t>(y) * info.width + x;
                        const std::uint8_t* q = &d->rgba[i * 4];
                        const bool m = info.mask[i] != 0;
                        row[x * 4 + 0] = m ? 255 : q[0];
                        row[x * 4 + 1] = m ? 0 : q[1];
                        row[x * 4 + 2] = m ? 0 : q[2];
                        row[x * 4 + 3] = q[3] > 16 ? 255 : 0;
                    }
                }
                SDL_SaveBMP(out, (std::string(dir) + "/shadow_" + std::to_string(image) + ".bmp").c_str());
                SDL_DestroySurface(out);
            }
        }
    }
    return info;
}

const TypeArt* View3D::oppositeVariant(const Frame& f, const TypeArt& art)
{
    if (const auto it = opposite_.find(&art); it != opposite_.end()) {
        return it->second;
    }
    const TypeArt* found = nullptr;
    // Its name's number (Desk3: "Desk", 3); the family runs 1 to 4 or 1 to 8 (Desk1-4, the chairs
    // 1-8), and the one facing the other way is half the family round.
    std::size_t digits = art.name.size();
    while (digits > 0 && std::isdigit(static_cast<unsigned char>(art.name[digits - 1]))) {
        --digits;
    }
    if (f.art && digits > 0 && digits < art.name.size() && art.name.size() - digits <= 2) {
        const std::string base = art.name.substr(0, digits);
        const int n = std::atoi(art.name.c_str() + digits);
        const auto has = [&](int k) { return f.art->get(base + std::to_string(k)) != nullptr; };
        const int family = has(8) && !has(9) ? 8 : has(4) && !has(5) ? 4 : 0;
        if (family > 0 && n >= 1 && n <= family) {
            const int other = (n - 1 + family / 2) % family + 1;
            const TypeArt* o = f.art->get(base + std::to_string(other));
            // (The same box: the same extent, not turned a quarter.)
            if (o && o->extentBox && o->extentWidth == art.extentWidth && o->extentHeight == art.extentHeight) {
                found = o;
            }
        }
    }
    opposite_[&art] = found;
    return found;
}

std::optional<float> View3D::rayPrism(const SDL_FPoint* poly, int n, float z0, float z1) const
{
    // The ray: (eye + forward t) across the ground, at height eyeZ + t tan(pitch); t from the near
    // plane (or from us: pickFrom_) on. Clipped by each side's half-plane (inside: away from its outward normal) and by
    // the heights.
    const float first = std::max(kNear, pickFrom_);
    float tMin = first;
    float tMax = kDrawDistance;
    float cx = 0, cy = 0;
    for (int i = 0; i < n; ++i) {
        cx += poly[i].x / static_cast<float>(n);
        cy += poly[i].y / static_cast<float>(n);
    }
    for (int i = 0; i < n; ++i) {
        const SDL_FPoint& a = poly[i];
        const SDL_FPoint& b = poly[(i + 1) % n];
        float nx = b.y - a.y;
        float ny = -(b.x - a.x);
        if (nx * (cx - a.x) + ny * (cy - a.y) > 0) {
            nx = -nx; // (pointing out, whichever way the corners run)
            ny = -ny;
        }
        const float along = nx * cos_ + ny * sin_;
        const float from = nx * (eyeX_ - a.x) + ny * (eyeY_ - a.y);
        if (std::abs(along) < 1e-6f) {
            if (from > 0) {
                return std::nullopt; // (parallel, outside)
            }
            continue;
        }
        const float t = -from / along;
        if (along > 0) {
            tMax = std::min(tMax, t);
        } else {
            tMin = std::max(tMin, t);
        }
    }
    const float rise = std::tan(pitch_);
    if (std::abs(rise) < 1e-6f) {
        if (eyeZ_ < z0 || eyeZ_ > z1) {
            return std::nullopt;
        }
    } else {
        const float ta = (z0 - eyeZ_) / rise;
        const float tb = (z1 - eyeZ_) / rise;
        tMin = std::max(tMin, std::min(ta, tb));
        tMax = std::min(tMax, std::max(ta, tb));
    }
    if (tMin > tMax) {
        return std::nullopt;
    }
    return tMin;
}

void View3D::pickBounds(float fx, float fy, float across, float half, float z0, float z1)
{
    const Over o = over(fx, fy);
    // A box facing the eye: its footprint a square of `half` each way round the middle of what's
    // drawn, turned to the view (its sides along our right and our forward).
    const float rx = -sin_; // (our right: facing east, south)
    const float ry = cos_;
    const float mx = fx + o.x + rx * across;
    const float my = fy + o.y + ry * across;
    const SDL_FPoint square[4] = {{mx + (cos_ + rx) * half, my + (sin_ + ry) * half},
                                  {mx + (cos_ - rx) * half, my + (sin_ - ry) * half},
                                  {mx + (-cos_ - rx) * half, my + (-sin_ - ry) * half},
                                  {mx + (-cos_ + rx) * half, my + (-sin_ + ry) * half}};
    if (const auto t = rayPrism(square, 4, z0 + o.up, z1 + o.up); t && *t < pickDepth_) {
        pickDepth_ = *t;
        pick_ = SDL_FPoint{fx, fy};
        pickThing_ = true;
    }
}

void View3D::pickFlat(float fx, float fy, float x0, float y0, float x1, float y1)
{
    // What lies in the floor: the ground rectangle it's drawn over (the 2D view's, which is where
    // the floor texture has it), padded as an item's box, a little above the floor so a ray low
    // over it still meets its side.
    constexpr float kPad = 8;
    constexpr float kHeight = 10;
    const Over o = over(fx, fy);
    x0 += o.x;
    x1 += o.x;
    y0 += o.y;
    y1 += o.y;
    const SDL_FPoint rect[4] = {{x0 - kPad, y0 - kPad}, {x1 + kPad, y0 - kPad}, {x1 + kPad, y1 + kPad}, {x0 - kPad, y1 + kPad}};
    if (const auto t = rayPrism(rect, 4, o.up, o.up + kHeight); t && *t < pickDepth_) {
        pickDepth_ = *t;
        pick_ = SDL_FPoint{fx, fy};
        pickThing_ = true;
    }
}

bool View3D::addFurniture(const Frame& f, const Sprite& s, std::int32_t image, const TypeArt& art, float ox, float oy,
                          const LightMap* light, const Sprite* back, std::int32_t backImage)
{
    if (!art.extentBox) {
        return addColumn(f, s, image, art, ox, oy, light);
    }
    // The extent's box as the game lays it (physics.cpp boxCorners): its width along "\", its
    // height along "/". Clockwise on the screen: top, right, bottom, left.
    constexpr float kBoxHalf = 0.35355339f; // 1 / (2 sqrt 2)
    const float a = art.extentWidth * kBoxHalf;
    const float b = art.extentHeight * kBoxHalf;
    const SDL_FPoint c[4] = {{ox + b - a, oy - a - b}, {ox + a + b, oy + a - b}, {ox + a - b, oy + a + b}, {ox - a - b, oy + b - a}};
    const float height = std::clamp(art.zSizeMax, 4.0f, 200.0f);
    const float distance = std::hypot(ox - eyeX_, oy - eyeY_);
    if (distance > kDrawDistance + 40) {
        return true; // (handled: too far to draw)
    }
    // The box's outline in the 2D view (x, y - z): its picture's body (its solid pixels but the
    // art's ground shadow) fitted to it, so the picture covers the box exactly.
    float bx0 = c[0].x, bx1 = c[0].x, by0 = c[0].y, by1 = c[0].y;
    for (const auto& p : c) {
        bx0 = std::min(bx0, p.x);
        bx1 = std::max(bx1, p.x);
        by0 = std::min(by0, p.y);
        by1 = std::max(by1, p.y);
    }
    by0 -= height;
    struct Fit {
        const Sprite* s = nullptr;
        SDL_Rect body{};
        float tw = 0, th = 0;
    };
    const auto fitOf = [&](const Sprite* sp, std::int32_t im) {
        Fit fit;
        if (!sp || !sp->texture || sp->width <= 0 || sp->height <= 0) {
            return fit;
        }
        SDL_GetTextureSize(sp->texture, &fit.tw, &fit.th);
        const ShadowInfo& sh = shadowInfo(f, im);
        fit.body = sh.width > 0 ? sh.body : SDL_Rect{0, 0, static_cast<int>(sp->width), static_cast<int>(sp->height)};
        if (fit.tw > 0 && fit.th > 0 && fit.body.w > 0 && fit.body.h > 0) {
            fit.s = sp;
        }
        return fit;
    };
    const Fit front = fitOf(&s, image);
    if (debugLog()) {
        static std::set<std::string> told;
        if (told.insert(art.name).second) {
            SDL_Log("view3d: furniture %s box %.0fx%.0f h %.0f fit %d body %d,%d %dx%d tex %.0fx%.0f back %d", art.name.c_str(),
                    art.extentWidth, art.extentHeight, height, front.s ? 1 : 0, front.body.x, front.body.y, front.body.w,
                    front.body.h, front.tw, front.th, back ? 1 : 0);
        }
    }
    if (!front.s) {
        return true;
    }
    // A picture far taller than the box's outline (a statue on a low base) isn't furniture.
    if (static_cast<float>(front.body.h) > 1.5f * (by1 - by0)) {
        return false;
    }
    const Fit hidden = back ? fitOf(back, backImage) : Fit{};
    // A point's texel: (x, y - z) in the outline, to the same place in the body.
    const auto uvOf = [&](const Fit& fit, float x, float y, float z) {
        const Sprite& sp = *fit.s;
        const float u = std::clamp((x - bx0) / (bx1 - bx0), 0.0f, 1.0f);
        const float v = std::clamp((y - z - by0) / (by1 - by0), 0.0f, 1.0f);
        const float px = std::clamp(static_cast<float>(fit.body.x) + u * static_cast<float>(fit.body.w), 0.5f, sp.width - 0.5f);
        const float py = std::clamp(static_cast<float>(fit.body.y) + v * static_cast<float>(fit.body.h), 0.5f, sp.height - 0.5f);
        return SDL_FPoint{(sp.rect.x + px * sp.imageWidth() / sp.width) / fit.tw, (sp.rect.y + py * sp.rect.h / sp.height) / fit.th};
    };
    const auto colourAt = [&](float x, float y) {
        return shade(light ? light->sample(x, y) : Rgb{255, 255, 255}, std::hypot(x - eyeX_, y - eyeY_));
    };
    const float nearDepth = std::max(toCam(ox, oy, 0).depth, kNear);
    // A side from p to q, 0 to height, its outside on the left of p -> q (Nox's y is down).
    const auto side = [&](const SDL_FPoint& p, const SDL_FPoint& q) {
        const float nx = q.y - p.y;
        const float ny = -(q.x - p.x);
        if (nx * (camX_ - (p.x + q.x) / 2) + ny * (camY_ - (p.y + q.y) / 2) <= 0) {
            return; // (facing away)
        }
        // Seen in 2D (facing the bottom of the screen): the picture as drawn. Hidden: the other
        // way's picture (or its own) at the point turned half round the centre, which is on the
        // side parallel to this one that the picture shows.
        const bool shown = ny > 0;
        const Fit& fit = shown || !hidden.s ? front : hidden;
        Batch batch{fit.s->texture, fit.s, static_cast<int>(tris_.size()), 0, 255, fit.s->hd};
        batch.foot[3] = light ? 1.0f : 0.0f;
        batch.shadowImage = &fit == &front ? image : backImage;
        const float length = std::hypot(q.x - p.x, q.y - p.y);
        const int columns = std::clamp(static_cast<int>(length * focal_ / nearDepth / 40) + 1, 1, 6);
        const int rows = std::clamp(static_cast<int>(height * focal_ / nearDepth / 60) + 1, 1, 4);
        const auto vertex = [&](float t, float z) {
            const float x = p.x + (q.x - p.x) * t;
            const float y = p.y + (q.y - p.y) * t;
            ClipVertex v;
            v.p = toCam(x, y, z);
            const SDL_FPoint uv = shown ? uvOf(fit, x, y, z) : uvOf(fit, 2 * ox - x, 2 * oy - y, z);
            v.u = uv.x;
            v.v = uv.y;
            v.c = colourAt(x, y);
            return v;
        };
        for (int i = 0; i < columns; ++i) {
            const float t0 = static_cast<float>(i) / static_cast<float>(columns);
            const float t1 = static_cast<float>(i + 1) / static_cast<float>(columns);
            for (int j = 0; j < rows; ++j) {
                const float z0 = height * static_cast<float>(j) / static_cast<float>(rows);
                const float z1 = height * static_cast<float>(j + 1) / static_cast<float>(rows);
                const ClipVertex quad[4] = {vertex(t0, z0), vertex(t1, z0), vertex(t1, z1), vertex(t0, z1)};
                emit(batch, quad, 4);
            }
        }
        if (batch.count > 0) {
            items_.push_back({std::hypot((p.x + q.x) / 2 - eyeX_, (p.y + q.y) / 2 - eyeY_), false, static_cast<int>(batches_.size())});
            batches_.push_back(batch);
        }
    };
    for (int i = 0; i < 4; ++i) {
        side(c[i], c[(i + 1) % 4]);
    }
    // The top, as the picture shows it (seen from above), when the eye is over it.
    if (eyeZ_ > height) {
        Batch batch{front.s->texture, front.s, static_cast<int>(tris_.size()), 0, 255, front.s->hd};
        batch.foot[3] = light ? 1.0f : 0.0f;
        batch.shadowImage = image;
        const auto vertex = [&](float x, float y) {
            ClipVertex v;
            v.p = toCam(x, y, height);
            const SDL_FPoint uv = uvOf(front, x, y, height);
            v.u = uv.x;
            v.v = uv.y;
            v.c = colourAt(x, y);
            return v;
        };
        // A fan from the centre, each triangle split once more (the light per vertex).
        for (int i = 0; i < 4; ++i) {
            const SDL_FPoint& p = c[i];
            const SDL_FPoint& q = c[(i + 1) % 4];
            const float mx = (p.x + q.x) / 2;
            const float my = (p.y + q.y) / 2;
            const ClipVertex t1[3] = {vertex(ox, oy), vertex(p.x, p.y), vertex(mx, my)};
            const ClipVertex t2[3] = {vertex(ox, oy), vertex(mx, my), vertex(q.x, q.y)};
            emit(batch, t1, 3);
            emit(batch, t2, 3);
        }
        if (batch.count > 0) {
            items_.push_back({distance - 0.5f, false, static_cast<int>(batches_.size())}); // (over its own sides)
            batches_.push_back(batch);
        }
    }
    // Its own shadow on the floor (drawShadows), in place of its art's baked one (a type whose
    // shadow is a thing of its own, lying in the floor, has none).
    if (distance < kFloorRadius && shadowInfo(f, image).any) {
        Caster caster;
        std::copy(std::begin(c), std::end(c), caster.corners);
        caster.height = height;
        casters_.push_back(caster);
    }
    // The crosshair on the box: its foot.
    if (const auto t = rayPrism(c, 4, 0, height); t && *t < pickDepth_) {
        pickDepth_ = *t;
        pick_ = SDL_FPoint{ox, oy};
        pickThing_ = true;
    }
    return true;
}

bool View3D::addColumn(const Frame& f, const Sprite& s, std::int32_t image, const TypeArt& art, float ox, float oy,
                       const LightMap* light)
{
    const float distance = std::hypot(ox - eyeX_, oy - eyeY_);
    if (distance > kDrawDistance + 40) {
        return true; // (handled: too far to draw)
    }
    float tw = 0, th = 0;
    if (!s.texture || s.width <= 0 || s.height <= 0 || !SDL_GetTextureSize(s.texture, &tw, &th) || tw <= 0 || th <= 0) {
        return true;
    }
    const ShadowInfo& fit = columnFit(f, image);
    if (fit.columnSide <= 0) {
        return false; // (not a column: a billboard)
    }
    // The picture's rows and columns are world units; the whole shrunk if it's much wider than
    // its extent (half again at most: not more, or we'd stand inside it).
    float widest = 0;
    for (const float r : fit.columnRadius) {
        widest = std::max(widest, r);
    }
    const float scale = std::min(1.0f, 1.5f * art.extentRadius / widest);
    const float height = fit.columnSide * scale;
    constexpr int kSides = 12;
    const auto angleOf = [](int i) {
        return 2 * std::numbers::pi_v<float> * static_cast<float>(i) / kSides - std::numbers::pi_v<float> / 2;
    };
    const auto colourAt = [&](float x, float y) {
        return shade(light ? light->sample(x, y) : Rgb{255, 255, 255}, std::hypot(x - eyeX_, y - eyeY_));
    };
    // A point on ring j (dx, dy from the centre, z up) as the picture shows it: dx across from
    // the ring's middle, its row the base's middle row up by z and down by dy (screen = x,
    // y - z), a little inside its outline (whose edge pixels are part see-through). A side the 2D
    // view doesn't show takes its mirror image across the east-west line (on the side it does:
    // the two meet without a seam, the picture's same edge at each side).
    constexpr float kInside = 0.9f;
    const auto vertex = [&](int j, float dx, float dy, float z, bool shown) {
        const float across = kInside / scale;
        const float px = std::clamp(fit.columnMiddle[static_cast<std::size_t>(j)] + dx * across, 0.5f, s.width - 0.5f);
        const float py = std::clamp(fit.columnBaseRow + (shown ? dy : -dy) * across - z / scale, 0.5f, s.height - 0.5f);
        ClipVertex v;
        v.p = toCam(ox + dx, oy + dy, z);
        v.u = (s.rect.x + px * s.imageWidth() / s.width) / tw;
        v.v = (s.rect.y + py * s.rect.h / s.height) / th;
        v.c = colourAt(ox + dx, oy + dy);
        return v;
    };
    Batch batch{s.texture, &s, static_cast<int>(tris_.size()), 0, 255, s.hd};
    batch.foot[3] = light ? 1.0f : 0.0f;
    batch.shadowImage = image;
    for (int i = 0; i < kSides; ++i) {
        const float a0 = angleOf(i);
        const float a1 = angleOf(i + 1);
        const float am = (a0 + a1) / 2;
        const float nx = std::cos(am);
        const float ny = std::sin(am);
        const float mr = fit.columnRadius[kColumnRings / 2] * scale;
        if (nx * (camX_ - (ox + nx * mr)) + ny * (camY_ - (oy + ny * mr)) <= 0) {
            continue; // (facing away)
        }
        const bool shown = ny > 0; // (facing the bottom of the screen, as the 2D view shows it)
        for (int j = 0; j < kColumnRings; ++j) {
            const float r0 = fit.columnRadius[static_cast<std::size_t>(j)] * scale;
            const float r1 = fit.columnRadius[static_cast<std::size_t>(j + 1)] * scale;
            const float z0 = height * static_cast<float>(j) / kColumnRings;
            const float z1 = height * static_cast<float>(j + 1) / kColumnRings;
            const ClipVertex quad[4] = {vertex(j, r0 * std::cos(a0), r0 * std::sin(a0), z0, shown),
                                        vertex(j, r0 * std::cos(a1), r0 * std::sin(a1), z0, shown),
                                        vertex(j + 1, r1 * std::cos(a1), r1 * std::sin(a1), z1, shown),
                                        vertex(j + 1, r1 * std::cos(a0), r1 * std::sin(a0), z1, shown)};
            emit(batch, quad, 4);
        }
    }
    if (batch.count > 0) {
        items_.push_back({distance, false, static_cast<int>(batches_.size())});
        batches_.push_back(batch);
    }
    // The lid when the eye is over it, as the picture shows it (seen from above).
    const float lid = fit.columnRadius[kColumnRings] * scale;
    if (eyeZ_ > height) {
        Batch cap{s.texture, &s, static_cast<int>(tris_.size()), 0, 255, s.hd};
        cap.foot[3] = light ? 1.0f : 0.0f;
        cap.shadowImage = image;
        for (int i = 0; i < kSides; ++i) {
            const float a0 = angleOf(i);
            const float a1 = angleOf(i + 1);
            const ClipVertex tri[3] = {vertex(kColumnRings, 0, 0, height, true),
                                       vertex(kColumnRings, lid * std::cos(a0), lid * std::sin(a0), height, true),
                                       vertex(kColumnRings, lid * std::cos(a1), lid * std::sin(a1), height, true)};
            emit(cap, tri, 3);
        }
        if (cap.count > 0) {
            items_.push_back({distance - 0.5f, false, static_cast<int>(batches_.size())}); // (over its own sides)
            batches_.push_back(cap);
        }
    }
    // Round its widest: its own shadow on the floor (the square of its area, on a corner) and
    // the crosshair's prism (its foot).
    const float outer = widest * scale;
    if (distance < kFloorRadius && fit.any) {
        const float d = outer * 1.2533141f; // sqrt(pi / 2)
        Caster caster;
        caster.corners[0] = {ox, oy - d};
        caster.corners[1] = {ox + d, oy};
        caster.corners[2] = {ox, oy + d};
        caster.corners[3] = {ox - d, oy};
        caster.height = height;
        casters_.push_back(caster);
    }
    SDL_FPoint ring[kSides];
    for (int i = 0; i < kSides; ++i) {
        ring[i] = {ox + outer * std::cos(angleOf(i)), oy + outer * std::sin(angleOf(i))};
    }
    if (const auto t = rayPrism(ring, kSides, 0, height); t && *t < pickDepth_) {
        pickDepth_ = *t;
        pick_ = SDL_FPoint{ox, oy};
        pickThing_ = true;
    }
    if (debugLog()) {
        static std::set<std::string> told;
        if (told.insert(art.name).second) {
            std::string radii;
            for (const float r : fit.columnRadius) {
                radii += " " + std::to_string(static_cast<int>(r * 2)) + "/2";
            }
            SDL_Log("view3d: column %s r %.1f scale %.2f side %.0f radii%s", art.name.c_str(), art.extentRadius, scale,
                    fit.columnSide, radii.c_str());
        }
    }
    return true;
}

void View3D::findModelPack(std::span<const std::filesystem::path> candidates)
{
    if (!modelPath_.empty() || modelSearched_) {
        return;
    }
    modelSearched_ = true;
    for (const auto& p : candidates) {
        std::error_code ec;
        if (!p.empty() && std::filesystem::is_regular_file(p, ec)) {
            modelPath_ = p;
            return;
        }
    }
}

void View3D::addSolid(const Frame& f, const Sprite& s, std::int32_t image, float sx, float sy, const TypeArt& art,
                      float ox, float oy, const LightMap* light)
{
    // The extent's box as the game lays it (physics.cpp boxCorners): its width along "\", its
    // height along "/". Clockwise on the screen: top, right, bottom, left.
    constexpr float kBoxHalf = 0.35355339f; // 1 / (2 sqrt 2)
    // (A round one as the square of its radius.)
    float a = art.extentBox ? art.extentWidth * kBoxHalf : std::max(art.extentRadius, 3.0f) / 2;
    float b = art.extentBox ? art.extentHeight * kBoxHalf : std::max(art.extentRadius, 3.0f) / 2;
    const SDL_Rect seen = opaqueBounds(f, image);
    const bool measured = seen.w > 0 && seen.h > 0;
    // Widened a little where its picture is wider than its extent (an obelisk's crystal over a
    // small base), so less of it is cut off at the sides; not much, or we'd stand inside it.
    const float pictureWidth = measured ? static_cast<float>(seen.w) : s.width;
    const float grow = std::clamp(pictureWidth / std::max(2 * (a + b), 1.0f), 1.0f, 1.5f);
    a *= grow;
    b *= grow;
    const SDL_FPoint c[4] = {{ox + b - a, oy - a - b}, {ox + a + b, oy + a - b}, {ox + a - b, oy + a + b}, {ox - a - b, oy + b - a}};
    // The picture is turned to face us, as a billboard is, and wrapped round the sides we see:
    // in a frame turned toward the eye (across: our right; out: toward us), a side's column is
    // its place across, and its rows rise from the front edge of the footprint there (what's
    // nearest us at that column): an obelisk's drawn base (a V) sits on the box's front edges, from
    // any side. (Only obelisks are drawn so: on a wide thing it tilts the picture up at one end.)
    float outX = camX_ - ox;
    float outY = camY_ - oy;
    const float outLen = std::max(std::hypot(outX, outY), 1e-3f);
    outX /= outLen;
    outY /= outLen;
    const float acrossX = outY; // (out (0, 1), south: across (1, 0), east, as the 2D view)
    const float acrossY = -outX;
    float ax_[4], ay_[4];
    float nearest = -1e9f;
    for (int i = 0; i < 4; ++i) {
        ax_[i] = (c[i].x - ox) * acrossX + (c[i].y - oy) * acrossY;
        ay_[i] = (c[i].x - ox) * outX + (c[i].y - oy) * outY;
        nearest = std::max(nearest, ay_[i]);
    }
    // The footprint's front (nearest us, largest `out`) at a place across: over the edges spanning
    // it; `nearest` where none does.
    const auto frontAt = [&](float across) {
        float best = -1e9f;
        for (int i = 0; i < 4; ++i) {
            const int j = (i + 1) % 4;
            const float lo = std::min(ax_[i], ax_[j]);
            const float hi = std::max(ax_[i], ax_[j]);
            if (across < lo - 1e-3f || across > hi + 1e-3f) {
                continue;
            }
            const float t = hi - lo > 1e-3f ? (across - ax_[i]) / (ax_[j] - ax_[i]) : 0.0f;
            best = std::max(best, ay_[i] + (ay_[j] - ay_[i]) * std::clamp(t, 0.0f, 1.0f));
        }
        return best > -1e8f ? best : nearest;
    };
    const float top = sy + (measured ? static_cast<float>(seen.y) : 0.0f);
    // As tall as it's pictured standing (the 2D view's front corner up to the top row), the same
    // from any side; the whole picture fitted up its sides, nothing laid back as a top.
    const float pictured = std::clamp(oy + nearest - top, 8.0f, 250.0f); // (from this side's front)
    float height = std::clamp(c[2].y - top, 8.0f, 250.0f);
    if (art.nameObelisk) {
        height = 54; // obelisks: a little over our eyes
    }
    const float zScale = pictured / height;  // sprite rows per unit of height up the sides
    // The crosshair on a side: its foot (the thing itself).
    const auto pickSide = [&](const SDL_FPoint& p, const SDL_FPoint& q, float tall) {
        const auto hit = crosshairCross(p.x, p.y, q.x, q.y);
        if (!hit) {
            return;
        }
        const auto [t, u] = *hit;
        const float z = eyeZ_ + t * std::tan(pitch_);
        if (t > std::max(kNear, pickFrom_) && t < pickDepth_ && u >= 0 && u <= 1 && z >= 0 && z <= tall) {
            pickDepth_ = t;
            pick_ = SDL_FPoint{ox, oy};
            pickThing_ = true;
        }
    };
    if (debugLog()) {
        static std::set<std::string> logged;
        if (logged.insert(art.name).second) {
            SDL_Log("view3d: solid %s: sprite %.0fx%.0f at %.0f,%.0f (object %.0f,%.0f), opaque %d,%d %dx%d, grow %.2f, "
                    "front y %.0f, pictured %.0f, height %.0f",
                    art.name.c_str(), s.width, s.height, sx, sy, ox, oy, seen.x, seen.y, seen.w, seen.h, grow, c[2].y,
                    pictured, height);
        }
    }
    for (int i = 0; i < 4; ++i) {
        const SDL_FPoint& p = c[i];
        const SDL_FPoint& q = c[(i + 1) % 4];
        const int ip = i;
        const int iq = (i + 1) % 4;
        addFace(s, sx, sy, p.x, p.y, q.x, q.y, ox + ax_[ip], oy + frontAt(ax_[ip]), ox + ax_[iq], oy + frontAt(ax_[iq]), 0, height,
                light, false, zScale);
        pickSide(p, q, height);
    }
    // Its top only when the eye is above it.
    if (eyeZ_ > height) {
        addCap(s, sx, sy, c, 4, height, light, zScale);
    }
    solidSpots_.push_back({ox, oy});
}

void View3D::addBoard(const Sprite& s, float sx, float sy, float bx, float by, Rgb light, std::uint8_t alpha, float bias,
                      std::int32_t shadowImage, float up)
{
    const Cam c = toCam(bx, by, up);
    if (c.depth < kNear + 4) {
        return;
    }
    const float distance = std::hypot(bx - eyeX_, by - eyeY_);
    if (distance > kDrawDistance) {
        return;
    }
    // Each pixel row of the 2D sprite at the height it stands for (row y: height by - y), its
    // columns across from the base as they are in 2D.
    const float k = focal_ / c.depth;
    const SDL_FRect dst{centreX_ + (c.x + (sx - bx)) * k, horizon_ + (sy - by + eyeZ_ - up) * k, s.width * k, s.height * k};
    if (dst.x > static_cast<float>(viewW_) || dst.x + dst.w < 0 || dst.y > static_cast<float>(viewH_) || dst.y + dst.h < 0) {
        return;
    }
    const Rgb lit = scaled(light, fog(distance));
    if (depth_) {
        // With the depth buffer: a quad facing us at the base's depth (its rectangle kept for
        // the crosshair's pick).
        float tw = 0, th = 0;
        SDL_GetTextureSize(s.texture, &tw, &th);
        if (tw > 0 && th > 0) {
            Batch batch{s.texture, &s, static_cast<int>(tris_.size()), 0, alpha, s.hd};
            batch.shadowImage = shadowImage;
            batch.foot = {bx, by, up + 18, light == Rgb{255, 255, 255} ? 0.0f : 2.0f};
            const float u0 = s.rect.x / tw;
            const float u1 = (s.rect.x + s.imageWidth()) / tw;
            const float v0 = s.rect.y / th;
            const float v1 = (s.rect.y + s.rect.h) / th;
            const float left = c.x + (sx - bx);
            const float top = by - sy + up - eyeZ_;
            const SDL_FColor colour{lit[0] / 255.0f, lit[1] / 255.0f, lit[2] / 255.0f, alpha / 255.0f};
            const auto corner = [&](float x, float up, float u, float v, float back = 0) {
                ClipVertex cv;
                cv.p = {x, c.depth - bias * 0.01f + back, up};
                cv.u = u;
                cv.v = v;
                cv.c = colour;
                return cv;
            };
            // A bent card: the rows above its base row stand up facing us, leaning back (setTilt:
            // the art is drawn from above, its tops seen from above); the rows below it are where
            // the 2D view shows them, on the floor in front of the base (feet, shadows, the near
            // half of what lies on the ground), so laid flat toward us rather than sunk under it.
            const float baseRow = std::clamp(by - sy, 0.0f, s.height); // (row of height 0)
            const float vBase = v0 + (v1 - v0) * baseRow / s.height;
            if (baseRow > 0) {
                const float back = baseRow * tiltTan_; // (the top row's; the bottom stands)
                const ClipVertex quad[4] = {corner(left, top, u0, v0, back), corner(left + s.width, top, u1, v0, back),
                                            corner(left + s.width, top - baseRow, u1, vBase),
                                            corner(left, top - baseRow, u0, vBase)};
                emit(batch, quad, 4);
            }
            if (baseRow < s.height) {
                // On the floor: a row r below the base lies r units nearer us, a hair above it.
                const auto flat = [&](float x, float rows, float u, float v) {
                    ClipVertex cv;
                    cv.p = {x, c.depth - bias * 0.01f - rows, 0.05f + up - eyeZ_};
                    cv.u = u;
                    cv.v = v;
                    cv.c = colour;
                    return cv;
                };
                const float below = s.height - baseRow;
                const ClipVertex quad[4] = {flat(left, 0, u0, vBase), flat(left + s.width, 0, u1, vBase),
                                            flat(left + s.width, below, u1, v1), flat(left, below, u0, v1)};
                emit(batch, quad, 4);
            }
            items_.push_back({distance - bias, false, static_cast<int>(batches_.size())});
            batches_.push_back(batch);
        }
        boards_.push_back({&s, dst, lit, alpha, k});
        return;
    }
    // Without the depth pass: a plain screen rectangle, sorted with the batches by distance.
    items_.push_back({distance - bias, true, static_cast<int>(boards_.size())});
    boards_.push_back({&s, dst, lit, alpha, k});
}

void View3D::addParticle(float x, float y, float z, float radius, SDL_Color colour, float alpha, int mode, int seed)
{
    if (radius <= 0 || alpha <= 0 || unseen(x, y)) {
        return;
    }
    const Over o = over(x, y);
    const Cam c = toCam(x + o.x, y + o.y, z + o.up);
    if (c.depth < kNear) {
        return;
    }
    const float distance = std::hypot(x + o.x - eyeX_, y + o.y - eyeY_);
    if (distance > kDrawDistance) {
        return;
    }
    const float f = fog(distance) / 255.0f;
    // (Fading out as it comes right up to the eye, where it'd fill the view.)
    const float nearFade = std::clamp((c.depth - kNear) / 30.0f, 0.0f, 1.0f);
    const SDL_FColor fc{static_cast<float>(colour.r) * f, static_cast<float>(colour.g) * f, static_cast<float>(colour.b) * f,
                        std::min(alpha, 1.0f) * nearFade};
    // The look in the coordinates' whole part (view3d_particle.frag.hlsl): u / 4 the mode, v / 4 a seed.
    const float u0 = static_cast<float>(mode * 4);
    const float v0 = static_cast<float>((seed & 255) * 4);
    const auto corner = [&](float dx, float dy, float u, float v) {
        ClipVertex cv;
        cv.p = {c.x + dx, c.depth, c.up + dy};
        cv.u = u0 + u;
        cv.v = v0 + v;
        cv.c = fc;
        return cv;
    };
    ParticleQuad q;
    q.depth = c.depth;
    q.v[0] = corner(-radius, radius, 0, 0);
    q.v[1] = corner(radius, radius, 1, 0);
    q.v[2] = corner(radius, -radius, 1, 1);
    q.v[3] = corner(-radius, -radius, 0, 1);
    (mode == 0 ? addedQuads_ : blendedQuads_).push_back(q);
}

void View3D::addRibbon(float ax, float ay, float az, float bx, float by, float bz, float width, SDL_Color colour, float alpha,
                       bool added)
{
    const Over oa = over(ax, ay);
    const Over ob = over(bx, by);
    const Cam a = toCam(ax + oa.x, ay + oa.y, az + oa.up);
    const Cam b = toCam(bx + ob.x, by + ob.y, bz + ob.up);
    if ((a.depth < kNear && b.depth < kNear) || alpha <= 0 || (unseen(ax, ay) && unseen(bx, by))) {
        return;
    }
    const float distance = std::hypot((ax + bx) / 2 - eyeX_, (ay + by) / 2 - eyeY_);
    if (distance > kDrawDistance) {
        return;
    }
    // Across the line as it's seen (on the screen), `width` world units each side at each end.
    float dx = b.x - a.x;
    float dy = b.up - a.up;
    // Both in front: the direction on the screen (x and up over depth); else the camera-space one.
    if (a.depth > kNear && b.depth > kNear) {
        dx = b.x / b.depth - a.x / a.depth;
        dy = b.up / b.depth - a.up / a.depth;
    }
    const float len = std::hypot(dx, dy);
    if (len < 1e-6f) {
        dx = 1;
        dy = 0;
    } else {
        dx /= len;
        dy /= len;
    }
    const float nx = -dy * width;
    const float ny = dx * width;
    const float f = fog(distance) / 255.0f;
    const float nearFade = std::clamp((std::min(a.depth, b.depth) - kNear) / 20.0f, 0.0f, 1.0f);
    const SDL_FColor fc{static_cast<float>(colour.r) * f, static_cast<float>(colour.g) * f, static_cast<float>(colour.b) * f,
                        std::min(alpha, 1.0f) * nearFade};
    const auto corner = [&](const Cam& p, float sign, float u, float v) {
        ClipVertex cv;
        cv.p = {p.x + nx * sign, p.depth, p.up + ny * sign};
        cv.u = 12 + u; // (mode 3, the ribbon)
        cv.v = v;
        cv.c = fc;
        return cv;
    };
    ParticleQuad q;
    q.depth = (a.depth + b.depth) / 2;
    q.v[0] = corner(a, 1, 0, 0);
    q.v[1] = corner(b, 1, 1, 0);
    q.v[2] = corner(b, -1, 1, 1);
    q.v[3] = corner(a, -1, 0, 1);
    (added ? addedQuads_ : blendedQuads_).push_back(q);
}

void View3D::addRing(const Ring& r)
{
    const float distance = std::hypot(r.x - eyeX_, r.y - eyeY_);
    if (distance > kDrawDistance) {
        return;
    }
    // The 2D view's band (3 game pixels: a solid middle between half see-through edges) as a
    // ribbon on the floor, a hair above it, bright down its middle; segments round the circle.
    constexpr float kHalfWidth = 2.5f;
    constexpr float kLift = 1;
    const float f = fog(distance) / 255.0f;
    const SDL_FColor fc{static_cast<float>(r.colour.r) * f, static_cast<float>(r.colour.g) * f,
                        static_cast<float>(r.colour.b) * f, static_cast<float>(r.colour.a) / 255.0f};
    const int n = std::clamp(static_cast<int>(r.radius * 0.75f), 24, 96);
    const auto corner = [&](float angle, float radius, float u, float v) {
        ClipVertex cv;
        const float x = r.x + std::cos(angle) * radius;
        const float y = r.y + std::sin(angle) * radius;
        const Over o = over(x, y);
        cv.p = toCam(x + o.x, y + o.y, o.up + kLift);
        cv.u = 20 + u; // (mode 5, a ribbon without a halo: v across it)
        cv.v = v;
        cv.c = fc;
        return cv;
    };
    for (int i = 0; i < n; ++i) {
        const float a0 = 2 * kPi * static_cast<float>(i) / static_cast<float>(n);
        const float a1 = 2 * kPi * static_cast<float>(i + 1) / static_cast<float>(n);
        ParticleQuad q;
        q.v[0] = corner(a0, r.radius - kHalfWidth, 0, 0);
        q.v[1] = corner(a1, r.radius - kHalfWidth, 1, 0);
        q.v[2] = corner(a1, r.radius + kHalfWidth, 1, 1);
        q.v[3] = corner(a0, r.radius + kHalfWidth, 0, 1);
        if (q.v[0].p.depth < kNear && q.v[1].p.depth < kNear && q.v[2].p.depth < kNear && q.v[3].p.depth < kNear) {
            continue;
        }
        q.depth = (q.v[0].p.depth + q.v[2].p.depth) / 2;
        blendedQuads_.push_back(q);
    }
}

void View3D::addEffects(const Frame& f)
{
    // What Effects::drawParticles and its parts draw in 2D (sizes, colours and intensities as
    // there), each at its real height instead of up the screen.
    const Effects& fx = *f.effects;
    // How far into the current game frame we are (0-1): positions are drawn between their last and
    // current ones.
    const float t = fx.stepBlend();
    const auto intensity = [](int i) { return static_cast<float>(std::min(i, 255)) / 255.0f; };

    // MSG_FX_PARTICLEFX's particles (drawParticle): a glow and a core.
    for (const auto& p : fx.particles_) {
        // 16.16 fixed point; the 2D view draws it at y - z, so its height is its ground y less that.
        const float x = p.prevX + (static_cast<float>(p.x) / 0x10000 - p.prevX) * t;
        const float drawn = p.prevY + (static_cast<float>(p.y - p.z) / 0x10000 - p.prevY) * t;
        const float ground = static_cast<float>(p.y) / 0x10000;
        const float z = ground - drawn;
        if (p.glowRadius > 0 && p.glowIntensity > 0) {
            addParticle(x, ground, z, p.glowRadius, p.glow, intensity(p.glowIntensity), 0);
        }
        if (p.size > 0) {
            addParticle(x, ground, z, std::max(0.75f, static_cast<float>(p.size) * 0.5f), p.color, 1, 1);
        }
    }
    // The sparks: shrinking from 3 to a point and fading over their lives; twinkles.
    for (const auto& s : fx.sparks_) {
        const float x = s.prevX + (static_cast<float>(s.fx >> 12) - s.prevX) * t;
        const float ground = s.prevY + (static_cast<float>(s.fy >> 12) - s.prevY) * t;
        const float z = s.prevZ + (static_cast<float>(s.z) - s.prevZ) * t + s.zBase;
        if (s.twinkle) {
            const auto& pal = s.twinkleUseAlt ? s.twinkleAlt : s.twinkleMain;
            if (s.twinkleSize > 0) {
                addParticle(x, ground, z, static_cast<float>(s.twinkleSize * 2 + 1 + 4), pal.glow,
                            intensity((s.twinkleSize + 1) << 5), 0);
                addParticle(x, ground, z, std::max(0.75f, static_cast<float>(s.twinkleSize) * 0.5f), pal.core, 1, 1);
            }
            continue;
        }
        if (!s.type) {
            continue;
        }
        // Its size (0-4) and glow (0-128, in steps of 32) shrink with the life left.
        const int total = std::max(s.total, 1);
        const int size = s.remaining * 4 / total;
        const int glow = std::min(s.remaining * 5 / total, 4) << 5;
        if (glow > 0) {
            addParticle(x, ground, z, static_cast<float>(size * 2 + 1 + 4), s.type->palette.glow, intensity(glow), 0);
        }
        addParticle(x, ground, z, static_cast<float>(std::clamp(size, 1, 3)) * 0.5f + 0.25f, s.type->palette.core, 1, 1);
    }
    // Soft puffs of smoke and gas, lit where they are.
    if (fxdraw::anyPuffsOn()) {
        for (const auto& p : fx.puffs_) {
            const float x = p.prevX + (p.x - p.prevX) * t;
            const float y = p.prevY + (p.y - p.prevY) * t;
            const float z = p.prevZ + (p.z - p.prevZ) * t;
            const float radius = p.prevRadius + (p.radius - p.prevRadius) * t;
            const float life = static_cast<float>(p.end - p.start);
            const float age = (static_cast<float>(fx.time_) - static_cast<float>(p.start)) / std::max(life, 1.0f);
            const float fade = age < 0.2f ? std::max(age, 0.0f) / 0.2f : std::max(0.0f, (1.0f - age) / 0.8f);
            SDL_Color c = p.color;
            if (f.light) {
                const Rgb l = f.light->sample(x, y);
                c.r = static_cast<std::uint8_t>(c.r * l[0] / 255);
                c.g = static_cast<std::uint8_t>(c.g * l[1] / 255);
                c.b = static_cast<std::uint8_t>(c.b * l[2] / 255);
            }
            addParticle(x, y, z, radius, c, static_cast<float>(p.color.a) / 255.0f * fade, 2, static_cast<int>(p.seed));
        }
    }
    // Glow orbs (drain mana, heal, charm), 22 up: a glow, a core and a trail.
    for (const auto& o : fx.orbs_) {
        const float x = static_cast<float>(o.prevX) + static_cast<float>(o.x - o.prevX) * t;
        const float ground = static_cast<float>(o.prevY) + static_cast<float>(o.y - o.prevY) * t;
        constexpr float kOrbHeight = 22;
        addParticle(x, ground, kOrbHeight, static_cast<float>(o.radius + 4), o.palette.glow, intensity(5 << 5), 0);
        addParticle(x, ground, kOrbHeight, std::max(0.75f, static_cast<float>(o.radius >> 1) * 0.5f), o.palette.core, 1, 1);
        addRibbon(x, ground, kOrbHeight, x - static_cast<float>(o.x - o.prevX), ground - static_cast<float>(o.y - o.prevY),
                  kOrbHeight, 0.5f, o.palette.core, 1);
    }
    // Turn Undead's ring: blue glows shrinking as they fly out.
    if (!fx.killers_.empty()) {
        if (const TypeArt* killer = fx.art_.get(fx.killerArt_, "UndeadKiller")) {
            for (const auto& k : fx.killers_) {
                const SDL_FPoint p = fx.killerPosition(k, fx.time_);
                const int distance = static_cast<int>(std::hypot(p.x - static_cast<float>(k.originX), p.y - static_cast<float>(k.originY)));
                int size = 8 - distance / 40;
                if (size < 0) {
                    size = 1;
                }
                addParticle(p.x, p.y, killer->z, static_cast<float>(size + 4), {100, 100, 255, 255}, intensity(12 << 5), 0);
            }
        }
    }
    // What drawables draw of their own: magic and missile glows, pixies.
    if (fx.anchors_) {
        for (const auto& [netCode, d] : fx.drawableFx_) {
            const auto a = fx.anchors_->find(netCode);
            if (a == fx.anchors_->end()) {
                continue;
            }
            const TypeArt* art = fx.art_.get(a->second.typeId);
            if (!art) {
                continue;
            }
            const Anchor& at = a->second;
            if (art->drawFn == DrawFn::Magic || art->drawFn == DrawFn::MagicMissile) {
                const float z = art->z + at.z;
                const SDL_Color c = art->drawFn == DrawFn::Magic ? SDL_Color{0, 200, 255, 255} : SDL_Color{255, 255, 50, 255};
                addParticle(at.x, at.y, z, static_cast<float>(d.magicSize * 2 + 1 + 4), c, intensity(((d.magicSize >> 1) + 3) << 5), 0);
                addParticle(at.x, at.y, z, std::max(0.75f, static_cast<float>(d.magicSize) * 0.5f), {255, 255, 255, 255}, 1, 1);
            } else if (art->drawFn == DrawFn::Pixie) {
                const float z = art->z + d.bob;
                addParticle(at.x, at.y, z, 14, {255, 200, 0, 255}, intensity(4 << 5), 0);
                addRibbon(at.x, at.y, z, d.fromX, d.fromY, z, 0.5f, {255, 255, 100, 255}, 1);
            }
        }
    }
    // Beams between their ends, from a caster's hands to the middle of what's hit (from above both 20 up, as the 2D view has
    // them): lightning (blue, green) and energy bolts, a jagged path drawn afresh each game frame, a wide glow under a bright core.
    constexpr float kRayHeight = 20;
    const auto heightOf = [&](const Effects::RayEnd& end) {
        constexpr float kHands = 35;
        const auto at = end.netCode && fx.anchors_ ? fx.anchors_->find(end.netCode) : Anchors::const_iterator{};
        if (!end.netCode || !fx.anchors_ || at == fx.anchors_->end()) {
            return kRayHeight;
        }
        const TypeArt* const art = at->second.player ? nullptr : fx.art_.get(at->second.typeId);
        const float middle = at->second.player ? kHands : art ? std::clamp((art->zSizeMin + art->zSizeMax) / 2, 8.0f, 60.0f) : kRayHeight;
        return at->second.z + std::lerp(middle, kRayHeight, above_);
    };
    for (const auto& r : fx.rays_) {
        SDL_Color core{};
        SDL_Color glow{};
        switch (r.kind) {
        case Effects::Ray::Kind::Lightning:
        case Effects::Ray::Kind::ChainLightning:
            core = {255, 255, 255, 255};
            glow = {128, 128, 255, 255};
            break;
        case Effects::Ray::Kind::GreenBolt:
            core = {40, 225, 40, 255};
            glow = {150, 220, 150, 255};
            break;
        case Effects::Ray::Kind::EnergyBolt:
            core = {255, 255, 255, 255};
            glow = {255, 255, 0, 255};
            break;
        case Effects::Ray::Kind::Plasma:
            break; // (its strands, below)
        default:
            continue; // (drain, heal, charm: their orbs; the harpoon's rope: not yet)
        }
        const auto a = fx.endPoint(r.from);
        const auto b = fx.endPoint(r.to);
        if (!a || !b) {
            continue;
        }
        const float za = heightOf(r.from), zb = heightOf(r.to);
        const float whole = std::max(std::hypot(b->x - a->x, b->y - a->y), 1e-3f);
        const auto up = [&](const SDL_FPoint& p) { return std::lerp(za, zb, std::clamp(((p.x - a->x) * (b->x - a->x) + (p.y - a->y) * (b->y - a->y)) / (whole * whole), 0.0f, 1.0f)); };
        if (r.plasma) {
            PlasmaBeam::Path path;
            for (std::size_t i = 0; i < PlasmaBeam::kStrands; ++i) {
                const SDL_Color strand = i == 1 ? SDL_Color{255, 255, 255, 255} : SDL_Color{0x28, 0xB4, 0xFF, 255};
                path.clear();
                r.plasma->lay(i, *a, *b, path);
                for (const auto& [p, q] : path) {
                    addRibbon(p.x, p.y, up(p), q.x, q.y, up(q), i == 1 ? 4.0f : 3.0f, strand, 0.3f);
                    addRibbon(p.x, p.y, up(p), q.x, q.y, up(q), i == 1 ? 1.2f : 0.6f, strand, 1);
                }
            }
            continue;
        }
        const float len = whole;
        // A piece every 14 units or so (2-24), the inner points jittered up to 6 each way; seeded from
        // the ray, so the path is the same until its seed changes.
        const int pieces = std::clamp(static_cast<int>(len / 14), 2, 24);
        std::minstd_rand rng(r.seed ? r.seed : 1);
        nox::util::uniform_real_distribution<float> jitter(-6, 6);
        float px = a->x, py = a->y, pz = za;
        for (int i = 1; i <= pieces; ++i) {
            const float s = static_cast<float>(i) / static_cast<float>(pieces);
            float qx = a->x + (b->x - a->x) * s;
            float qy = a->y + (b->y - a->y) * s;
            float qz = std::lerp(za, zb, s);
            if (i < pieces) {
                qx += jitter(rng);
                qy += jitter(rng);
                qz += jitter(rng);
            }
            addRibbon(px, py, pz, qx, qy, qz, r.kind == Effects::Ray::Kind::EnergyBolt ? 3.0f + r.width : 4.0f, glow, 0.55f);
            addRibbon(px, py, pz, qx, qy, qz, 0.9f, core, 1);
            px = qx;
            py = qy;
            pz = qz;
        }
    }
    // Missiles' and arrows' trails, 28 up (32 for arrows), fading as they expire.
    for (const auto& l : fx.tailLinks_) {
        const double left = static_cast<double>(l.end) - fx.time_;
        if (left <= 0) {
            continue;
        }
        const bool arrow = l.kind == Effects::TailLink::Kind::Arrow || l.kind == Effects::TailLink::Kind::WeakArrow;
        const float lift = 28 + (arrow ? 4.0f : 0.0f);
        const float fade = static_cast<float>(left / static_cast<double>(std::max<std::uint32_t>(l.end - l.start, 1)));
        const SDL_Color c = arrow ? SDL_Color{220, 220, 220, 255}
                            : l.kind == Effects::TailLink::Kind::MagicMissile ? SDL_Color{255, 255, 120, 255}
                                                                              : SDL_Color{120, 200, 255, 255};
        addRibbon(l.x1, l.y1, lift, l.x2, l.y2, lift, 0.6f, c, 0.6f * fade, false);
    }
    addSpells(f);
}

void View3D::addFlat(const Sprite& s, float sx, float sy, float up, Rgb light, std::uint8_t alpha)
{
    const float distance = std::hypot(sx + s.width / 2 - eyeX_, sy + s.height / 2 - eyeY_);
    float tw = 0, th = 0;
    if (!depth_ || distance > kDrawDistance || !SDL_GetTextureSize(s.texture, &tw, &th) || tw <= 0 || th <= 0) {
        return;
    }
    const SDL_FColor colour = shade(light, distance);
    const auto corner = [&](float u, float v) {
        ClipVertex cv;
        cv.p = toCam(sx + u * s.width, sy + v * s.height, up + 0.3f);
        cv.u = (s.rect.x + u * s.imageWidth()) / tw;
        cv.v = (s.rect.y + v * s.rect.h) / th;
        cv.c = {colour.r, colour.g, colour.b, alpha / 255.0f};
        return cv;
    };
    Batch batch{s.texture, &s, static_cast<int>(tris_.size()), 0, alpha, s.hd};
    batch.foot[3] = light == Rgb{255, 255, 255} ? 0.0f : 1.0f;
    const ClipVertex quad[4] = {corner(0, 0), corner(1, 0), corner(1, 1), corner(0, 1)};
    emit(batch, quad, 4);
    items_.push_back({distance, false, static_cast<int>(batches_.size())});
    batches_.push_back(batch);
}

float View3D::standingBase(const Frame& f, std::int32_t image, float sy, float height)
{
    // The row under its lowest solid pixel (but its baked shadow's: not drawn): standing there,
    // the whole picture is upright.
    if (const ShadowInfo& sh = shadowInfo(f, image); sh.any && sh.body.h > 0) {
        return sy + static_cast<float>(sh.body.y + sh.body.h);
    }
    const SDL_Rect seen = opaqueBounds(f, image);
    return sy + (seen.h > 0 ? static_cast<float>(seen.y + seen.h) : height);
}

bool View3D::itemType(const TypeArt& art)
{
    namespace oc = nox::things::ObjectClass;
    return (art.classes & oc::Pickup) && !(art.classes & (oc::Monster | oc::Player | oc::Immobile)) && art.zSizeMax <= 30;
}

bool View3D::interactiveType(const TypeArt& art)
{
    namespace oc = nox::things::ObjectClass;
    constexpr std::uint32_t kUseable = 0x80;
    return itemType(art) || (art.classes & (oc::Monster | oc::Player)) || ((art.classes & oc::Immobile) && (art.subclasses & kUseable));
}

bool View3D::solidType(const TypeArt& art)
{
    // (Not what animates, a brazier's flames: its frames differ in size, and a box cut them.)
    const bool animated = art.draw.kind == nox::things::DrawKind::Animate ||
                          art.draw.kind == nox::things::DrawKind::Conditional ||
                          art.draw.kind == nox::things::DrawKind::AnimateState;
    // IMMOBILE (beds, desks, bookcases) or OBSTACLE (tables, benches, crates; drawn from the
    // map's copy like everything that stands still). Round: barrels, columns, pillars (a statue's
    // a picture of a figure, not a column: it stays a billboard).
    namespace oc = nox::things::ObjectClass;
    const bool shaped = art.extentBox ? art.extentWidth >= 8 && art.extentHeight >= 8 : art.nameRound && art.extentRadius >= 4;
    return shaped && (art.classes & (oc::Immobile | oc::Obstacle)) && !(art.classes & (oc::Monster | oc::Player)) &&
           !art.hanging && !animated && !floorType(art);
}

bool View3D::floorType(const TypeArt& art)
{
    // BELOW things, and what only looks raised from above: shadows (a tent's, a rock's) and a
    // bridge's raised pieces, whose deck is the floor's own tiles: drawn into the floor where the
    // 2D view shows them.
    return art.below || art.nameShadowOrBridge;
}

void View3D::addCanopy(const Sprite& s, float sx, float sy, float raised, const LightMap* light)
{
    // A roof (a trader's tent top, drawn `raised` up): its picture laid on a level at canopy
    // height over the ground it covers in the 2D view (a pixel at row y over ground y + raised).
    constexpr float kCanopyHeight = 58;
    const SDL_FPoint corners[4] = {{sx, sy + raised}, {sx + s.width, sy + raised}, {sx + s.width, sy + s.height + raised},
                                   {sx, sy + s.height + raised}};
    addCap(s, sx, sy, corners, 4, kCanopyHeight, light, raised / kCanopyHeight);
}

void View3D::addThings(const Frame& f)
{
    namespace oc = nox::things::ObjectClass;
    const auto lightAt = [&](float x, float y) { return f.light ? f.light->sample(x, y) : Rgb{255, 255, 255}; };
    const float tanPitch = std::tan(pitch_);
    const float cx = centreX_;
    const float cy = static_cast<float>(viewH_) / 2;
    // The crosshair on a billboard: the thing's foot is the cursor (as clicking its foot circle).
    // What can be used, fought or picked up (items, creatures, players, levers) is hit on its 3D
    // bounds: a box facing the eye round what's drawn of it (pickBounds); an item on its card as
    // drawn, padded (small things lying there are hard to put a crosshair on). Scenery is hit
    // on its picture's solid pixels (a clear corner of a tree doesn't hide what's behind it).
    // (sx, sy): the picture's top-left as the 2D view draws it; `base` the world y its rows stand
    // on (row y is at height base - y).
    const auto pickBoard = [&](std::size_t board, float bx, float by, float sx, float sy, float base, std::int32_t image,
                               bool interactive, bool item) {
        if (board >= boards_.size()) {
            return;
        }
        const auto& b = boards_[board];
        // See-through boards (alpha under 128) aren't hit, nor anything behind a nearer hit (an
        // item's card by its own depth: it stands off its foot).
        if (b.alpha < 128 || b.scale <= 0 || !b.sprite) {
            return;
        }
        const Over o = over(bx, by);
        const float depth = item ? focal_ / b.scale : toCam(bx + o.x, by + o.y, 0).depth;
        if (depth >= pickDepth_ || depth < pickFrom_) {
            return;
        }
        if (interactive || item) {
            // What's drawn of it: its solid pixels but the art's ground shadow (else the whole picture).
            SDL_Rect body{0, 0, static_cast<int>(b.sprite->width), static_cast<int>(b.sprite->height)};
            if (image >= 0) {
                if (const ShadowInfo& sh = shadowInfo(f, image); sh.width > 0) {
                    body = sh.body;
                }
            }
            if (item) {
                // An item stands on its lowest solid row (standingBase), which can be well off its
                // foot (a staff's picture is 128 square): hit on the card as it's drawn, what's drawn
                // of it padded each way, at the card's own depth.
                constexpr float kItemPad = 8; // world units
                const float x0 = b.dst.x + (static_cast<float>(body.x) - kItemPad) * b.scale;
                const float x1 = b.dst.x + (static_cast<float>(body.x + body.w) + kItemPad) * b.scale;
                const float y0 = b.dst.y + (static_cast<float>(body.y) - kItemPad) * b.scale;
                const float y1 = b.dst.y + (static_cast<float>(body.y + body.h) + kItemPad) * b.scale;
                const float card = focal_ / b.scale;
                if (cx >= x0 && cx <= x1 && cy >= y0 && cy <= y1 && card < pickDepth_) {
                    pickDepth_ = card;
                    pick_ = SDL_FPoint{bx, by};
                    pickThing_ = true;
                }
                return;
            }
            const float left = sx + static_cast<float>(body.x);
            const float half = static_cast<float>(body.w) / 2;
            const float across = left + half - bx;
            const float top = base - (sy + static_cast<float>(body.y));
            const float bottom = std::max(0.0f, base - (sy + static_cast<float>(body.y + body.h)));
            pickBounds(bx, by, across, half, bottom, top);
            return;
        }
        if (cx < b.dst.x || cx >= b.dst.x + b.dst.w || cy < b.dst.y || cy >= b.dst.y + b.dst.h) {
            return;
        }
        if (const auto* d = image >= 0 ? f.sprites.decoded(image) : nullptr; d && d->width > 0) {
            const int x = static_cast<int>((cx - b.dst.x) / b.scale);
            const int y = static_cast<int>((cy - b.dst.y) / b.scale);
            if (x < 0 || y < 0 || x >= d->width || y >= d->height || d->rgba[(static_cast<std::size_t>(y) * d->width + x) * 4 + 3] <= 16) {
                return; // (a clear pixel)
            }
        }
        pickDepth_ = depth;
        pick_ = SDL_FPoint{bx, by};
        pickThing_ = true;
    };

    // What's drawn while this stands is a light's own picture: its bright parts are in the halo.
    struct Glowing {
        std::vector<Batch>& batches;
        std::size_t first;
        Glowing(std::vector<Batch>& all, bool on) : batches(all), first(on ? all.size() : ~std::size_t{0}) {}
        ~Glowing()
        {
            for (std::size_t i = first; i < batches.size(); ++i) {
                batches[i].glows = true;
            }
        }
    };
    static bool listed = false;
    if (!listed && debugLog()) {
        listed = true;
        std::set<std::string> seen;
        for (const auto& o : f.view.objects_) {
            if (o.art && (std::hypot(o.x - eyeX_, o.y - eyeY_) < 400 || o.art->z >= 8) && seen.insert(o.art->name).second) {
                SDL_Log("view3d: object %s at %.0f,%.0f: %s %.0fx%.0f r%.0f z %.0f-%.0f Z %.0f classes %08X hanging %d",
                        o.art->name.c_str(), o.x, o.y, o.art->extentBox ? "box" : "circle", o.art->extentWidth,
                        o.art->extentHeight, o.art->extentRadius, o.art->zSizeMin, o.art->zSizeMax, o.art->z, o.art->classes,
                        o.art->hanging ? 1 : 0);
            }
        }
    }
    addAssets(f);
    addLintels();
    // (The map's objects within the draw distance from the object grid, in their order.)
    f.view.objectGrid_.find(eyeX_ - kDrawDistance - 1, eyeY_ - kDrawDistance - 1, eyeX_ + kDrawDistance + 1, eyeY_ + kDrawDistance + 1,
                            objectsNear_);
    for (const std::uint32_t index : objectsNear_) {
        const auto& o = f.view.objects_[index];
        if (!o.art || floorType(*o.art) || o.plate || stood(index)) {
            continue; // (in the floor; drawn as its model)
        }
        if (hiddenWhileOff(*o.art, o.enabled)) {
            continue; // an unlit candle, a sign turned off
        }
        // Solid things (IMMOBILE with a box extent) are boxes, from the map's copy even when
        // the server sends one too (its image kept current by setStatics); the live one isn't drawn.
        const bool solid = solidType(*o.art) && !o.doorAngle;
        // Things on walls (hangings: shields, banners, torches; switches, levers, buttons:
        // IMMOBILE USEABLE) lie on the wall's face, likewise from the map's copy.
        constexpr std::uint32_t kUseable = 0x80;
        const bool onWall = o.art->hanging || ((o.art->classes & oc::Immobile) && (o.art->subclasses & kUseable));
        // What doesn't move or turn (not a creature, not a door) is drawn from the map's copy,
        // a box with its picture wrapped toward us (addSolid); the server's copy, if it sends one, isn't drawn.
        const bool still = !o.doorAngle && !(o.art->classes & (oc::Monster | oc::Player));
        if (f.liveCodes && f.liveCodes->contains(o.extent) && !solid && !onWall && !still) {
            continue; // the server's copy is in `extra`
        }
        if (std::hypot(o.x - eyeX_, o.y - eyeY_) > kDrawDistance || hidden(o.x, o.y, 30, 100)) {
            continue;
        }
        const auto image = mapObjectImage(*o.art, o.extent, o.doorAngle, o.frame, o.enabled, o.xStatus, o.xStatusSince, f.time);
        if (!image) {
            continue;
        }
        const Sprite* s = o.colours ? f.sprites.tinted(*image, *o.colours) : f.sprites.get(*image);
        if (!s) {
            continue;
        }
        const bool selfLit = (o.art->classes & oc::Light) && o.enabled;
        if (o.enabled && spellLook(*o.art) && addSpell(f, *o.art, o.x, o.y, 0, ageOf(f, *o.art, f.sprites.indexOf(*image)), o.extent)) {
            solidSpots_.push_back({o.x, o.y});
            continue;
        }
        if (selfLit && addFreeFire(*o.art, o.x, o.y, 0, LightSource::mapOwner(o.extent), o.extent)) {
            if (f.liveCodes && f.liveCodes->contains(o.extent)) {
                solidSpots_.push_back({o.x, o.y});
            }
            continue;
        }
        const Rgb light = selfLit ? Rgb{255, 255, 255} : lightAt(o.x, o.y);
        const Glowing glowing(batches_, selfLit);
        const float sx = o.x - o.art->halfWidth + s->offsetX;
        const float sy = o.y - o.art->halfHeight - o.art->z + s->offsetY;
        if (solid && o.art->z >= 60) {
            addCanopy(*s, sx, sy, o.art->z, selfLit ? nullptr : f.light); // (a roof: a tent's top)
            solidSpots_.push_back({o.x, o.y});
            continue;
        }
        if (o.doorAngle) {
            // A door: a slab along its leaf like a wall's piece (both sides and its ends), textured
            // from its sprite as walls are and raised with them, so it fills its doorway. A leaf
            // running nearly north-south shows as a line in the oblique view: a billboard.
            const SDL_Point leaf = doorLeaf(*o.doorAngle);
            if (std::abs(leaf.x) >= 10) {  // (a leaf under 10 across: a billboard, below)
                const float bx = o.x + static_cast<float>(leaf.x);
                const float by = o.y + static_cast<float>(leaf.y);
                // Every door as tall as the walls (raised with them), its picture fitted to that
                // from the leaf's back end up to its top opaque row: so a pair's two leaves (their
                // images' margins differ) always match.
                const SDL_Rect seen = opaqueBounds(f, f.sprites.indexOf(*image));
                const float opaqueTop = sy + static_cast<float>(seen.h > 0 ? seen.y : 0);
                const float pictured = std::clamp(std::min(o.y, by) - opaqueTop, 20.0f, 150.0f);
                constexpr float kDoorPictured = 58; // (as the walls about it)
                const float height = kDoorPictured * (1 + raised());
                const float fit = pictured / height;
                const float len = std::hypot(bx - o.x, by - o.y);
                const float half = 2; // (a door's thickness, half)
                const float nx = -(by - o.y) / len * half;
                const float ny = (bx - o.x) / len * half;
                const LightMap* lit = f.light;
                addFace(*s, sx, sy, o.x - nx, o.y - ny, bx - nx, by - ny, o.x, o.y, bx, by, 0, height, lit, false, fit);
                addFace(*s, sx, sy, bx + nx, by + ny, o.x + nx, o.y + ny, bx, by, o.x, o.y, 0, height, lit, false, fit);
                addFace(*s, sx, sy, bx - nx, by - ny, bx + nx, by + ny, bx, by, bx, by, 0, height, lit, false, fit);
                addFace(*s, sx, sy, o.x + nx, o.y + ny, o.x - nx, o.y - ny, o.x, o.y, o.x, o.y, 0, height, lit, false, fit);
                // The crosshair on the leaf: like a wall, a ground point there, not a thing.
                if (const auto hit = crosshairCross(o.x, o.y, bx, by)) {
                    const auto [t, u] = *hit;
                    const float z = eyeZ_ + t * tanPitch;
                    if (t > std::max(kNear, pickFrom_) && t < pickDepth_ && u >= 0 && u <= 1 && z >= 0 && z <= height) {
                        pickDepth_ = t;
                        pick_ = SDL_FPoint{o.x + (bx - o.x) * u, o.y + (by - o.y) * u};
                        pickThing_ = false;
                    }
                }
                continue;
            }
        }
        if (onWall && addOnWall(f, *s, sx, sy, o, selfLit ? nullptr : f.light)) {
            solidSpots_.push_back({o.x, o.y}); // (the server's copy not drawn too)
            continue;
        }
        if (still && o.art->nameObelisk) {
            // Obelisks: a box, their picture wrapped toward us.
            addSolid(f, *s, f.sprites.indexOf(*image), sx, sy, *o.art, o.x, o.y, selfLit ? nullptr : f.light);
            solidSpots_.push_back({o.x, o.y}); // (the server's copy not drawn too)
            continue;
        }
        if (still && solid && !o.art->editorOnly) {
            // Furniture and the like: a box of its extent and height, its picture projected on it;
            // its hidden sides from the type facing the other way.
            const TypeArt* other = oppositeVariant(f, *o.art);
            const Sprite* back = other && other->still ? f.sprites.get(*other->still) : nullptr;
            const std::int32_t backImage = back ? f.sprites.indexOf(*other->still) : -1;
            if (addFurniture(f, *s, f.sprites.indexOf(*image), *o.art, o.x, o.y, selfLit ? nullptr : f.light, back, backImage)) {
                solidSpots_.push_back({o.x, o.y}); // (the server's copy not drawn too)
                continue;
            }
        }
        // Else a billboard (a hanging with no wall by it drawn just in front of where it'd be); an
        // item on the ground stands upright on its lowest solid pixel, unbent (as Doom's pickups).
        const std::size_t before = boards_.size();
        const bool item = itemType(*o.art);
        const float base = item ? standingBase(f, f.sprites.indexOf(*image), sy, s->height) : o.y;
        // (Its baked shadow cast by us instead, but a hanging's.)
        const Over on = o.art->hanging ? Over{} : overThing(o.x, o.y);
        const std::int32_t shadow = o.art->hanging ? -1 : castShadow(f, *s, f.sprites.indexOf(*image), sx + on.x, sy + on.y, base + on.y, on.up);
        addBoard(*s, sx + on.x, sy + on.y, o.x + on.x, base + on.y, light, 255, o.art->hanging ? 8.0f : 0.0f, shadow, on.up);
        if (!o.art->hanging && !(o.art->classes & oc::Light)) {
            castCard(*s, f.sprites.indexOf(*image), sx + on.x, base + on.y, sy + on.y, on.up, o.x + on.x, true);
        }
        if (boards_.size() > before) {
            pickBoard(before, o.x, o.y, sx, sy, base, f.sprites.indexOf(*image), interactiveType(*o.art), item);
        }
        if (f.liveCodes && f.liveCodes->contains(o.extent)) {
            solidSpots_.push_back({o.x, o.y});
        }
    }

    // Solid things the server sends (an obelisk the map's copy isn't drawn for; tables, benches,
    // crates: what can be pushed is the server's alone) as boxes too, from the drawable: its
    // image as the 2D view picks it (an obelisk's charge, SlaveDraw).
    if (f.client && f.art) {
        for (const auto& [netCode, d] : f.client->world().drawables()) {
            const TypeArt* a = f.art->get(d.typeId);
            if (!a || hiddenWhileOff(*a, d.enabled, f.client->world().game().gameFlags) || a->editorOnly) {
                continue;
            }
            if (!solidType(*a) || stoodLive(SightMap::liveKey(netCode))) {
                continue;
            }
            const auto x = static_cast<float>(d.x);
            const auto y = static_cast<float>(d.y);
            if (std::hypot(x - eyeX_, y - eyeY_) > kDrawDistance ||
                std::ranges::any_of(solidSpots_, [&](const SDL_FPoint& p) { return std::abs(p.x - x) < 3 && std::abs(p.y - y) < 3; })) {
                continue; // (far, or the map's copy is drawn)
            }
            if (sight_ && (offView(x, y) || // (Frame::sight: where the 2D view doesn't show it)
                           !sight_->drawableSeen(*a, SightMap::liveKey(netCode), x, y, static_cast<float>(d.z), 0, {}))) {
                continue;
            }
            Pose pose;
            pose.direction = d.direction;
            pose.animState = d.animState;
            pose.variant = d.frame.value_or(static_cast<std::uint8_t>(netCode));
            pose.netCode = netCode;
            pose.time = f.time;
            pose.animStart = f.animStart ? f.animStart(netCode) : 0.0;
            pose.enabled = d.enabled;
            pose.xStatus = d.xStatus;
            pose.serverState = true;
            const auto image = pickImage(*a, pose);
            const Sprite* s = image ? f.sprites.get(*image) : nullptr;
            if (!s) {
                continue;
            }
            const bool selfLit = (a->classes & oc::Light) != 0;
            const float sx = x - a->halfWidth + s->offsetX;
            const float sy = y - a->halfHeight - a->z + s->offsetY;
            if (a->z >= 60) {
                addCanopy(*s, sx, sy, a->z, selfLit ? nullptr : f.light);
            } else if (a->nameObelisk) {
                addSolid(f, *s, f.sprites.indexOf(*image), sx, sy, *a, x, y, selfLit ? nullptr : f.light);
            } else {
                const TypeArt* other = oppositeVariant(f, *a);
                const Sprite* back = other && other->still ? f.sprites.get(*other->still) : nullptr;
                const std::int32_t backImage = back ? f.sprites.indexOf(*other->still) : -1;
                if (!addFurniture(f, *s, f.sprites.indexOf(*image), *a, x, y, selfLit ? nullptr : f.light, back, backImage)) {
                    continue; // (a billboard, from its scene sprite)
                }
            }
            solidSpots_.push_back({x, y}); // (its scene sprite not drawn too)
        }
    }
    // The items the server sends (their scene sprites stand like the map's items): where they
    // lie, and their image's bottom.
    struct LiveItem {
        float x, y;
        std::int32_t image;
    };
    std::vector<LiveItem> items;
    if (f.client && f.art) {
        for (const auto& [netCode, d] : f.client->world().drawables()) {
            const TypeArt* a = f.art->get(d.typeId);
            if (!a || !d.enabled || !itemType(*a)) {
                continue;
            }
            Pose pose;
            pose.direction = d.direction;
            pose.variant = d.frame.value_or(static_cast<std::uint8_t>(netCode));
            pose.netCode = netCode;
            pose.time = f.time;
            if (const auto image = pickImage(*a, pose)) {
                items.push_back({static_cast<float>(d.x), static_cast<float>(d.y), f.sprites.indexOf(*image)});
            }
        }
    }
    for (std::size_t i = 0; i < f.extra.size(); ++i) {
        const auto& e = f.extra[i];
        if (!e.sprite || stoodExtra_[i]) {
            continue; // (drawn otherwise, or as its model)
        }
        if (e.person >= 0) {
            if (unseen(e)) {
                expectPerson(e);
            } else if (addPerson(f, e)) {
                continue;
            }
        }
        if (e.sortY < e.lightY - MapView::kBelow / 2) {
            // Lying in the floor (drawn into its texture: a staff, a sword on the ground): hit on
            // a flat box over what's drawn of it, padded as an item's, if it's an item or usable.
            if (unseen(e)) {
                continue;
            }
            if (const Over on = over(e.lightX, e.lightY); on.raised()) {
                addFlat(*e.sprite, e.x + e.sprite->offsetX + on.x, e.y + e.sprite->offsetY + on.y, on.up,
                        e.light ? *e.light : lightAt(e.lightX, e.lightY), e.alpha);
            }
            if (f.client && std::hypot(e.lightX - mapX_, e.lightY - mapY_) < 12) {
                continue;
            }
            const auto item = std::ranges::find_if(items, [&](const LiveItem& i) {
                return std::abs(i.x - e.lightX) < 2 && std::abs(i.y - e.lightY) < 2;
            });
            if (item == items.end() && !(e.sightArt && interactiveType(*e.sightArt))) {
                continue;
            }
            SDL_Rect body{0, 0, static_cast<int>(e.sprite->width), static_cast<int>(e.sprite->height)};
            if (const std::int32_t picture = item != items.end() ? item->image : e.image; picture >= 0) {
                if (const ShadowInfo& sh = shadowInfo(f, picture); sh.width > 0) {
                    body = sh.body;
                }
            }
            const float x0 = e.x + e.sprite->offsetX + static_cast<float>(body.x);
            const float y0 = e.y + e.sprite->offsetY + static_cast<float>(body.y);
            pickFlat(e.lightX, e.lightY, x0, y0, x0 + static_cast<float>(body.w), y0 + static_cast<float>(body.h));
            continue;
        }
        if (unseen(e)) {
            continue; // (Frame::sight: the 2D view hides it)
        }
        const std::uint8_t alpha = alphaOf(e);
        const bool onUs = f.client && std::hypot(e.lightX - mapX_, e.lightY - mapY_) < 12;
        if (onUs && !outside_) {
            continue; // ourselves (and what's drawn on us): we're the eye
        }
        if (std::ranges::any_of(solidSpots_, [&](const SDL_FPoint& p) {
                return std::abs(p.x - e.lightX) < 3 && std::abs(p.y - e.lightY) < 3;
            })) {
            continue; // the server's copy of a solid drawn as a box
        }
        if (e.sightArt && addLiveSpell(f, e)) {
            if ((e.sightArt->classes & oc::Monster) && !onUs) {
                const float middle = e.sightZ + e.sightArt->z;
                pickBounds(e.lightX, e.lightY, 0, 16, std::max(middle - 16, 0.0f), middle + 16);
            }
            continue;
        }
        if (e.sightArt && (e.sightArt->classes & oc::Light) && addFreeFire(*e.sightArt, e.lightX, e.lightY, e.sightZ, LightSource::liveOwner(static_cast<std::uint16_t>(e.sightKey)), e.sightKey & 0xFFFF)) {
            continue;
        }
        const float sy = e.y + e.sprite->offsetY;
        float base = e.lightY;
        std::int32_t itemImage = -1;
        // A live item (its drawable within 2 units) stands on its image's lowest solid row.
        if (const auto item = std::ranges::find_if(items, [&](const LiveItem& i) {
                return std::abs(i.x - e.lightX) < 2 && std::abs(i.y - e.lightY) < 2;
            });
            item != items.end()) {
            base = standingBase(f, item->image, sy, e.sprite->height);
            itemImage = item->image;
        }
        const std::size_t before = boards_.size();
        // (Its baked shadow cast by us instead: an item's, a creature's, a thing's; not a light's
        // or a see-through one's.)
        const std::int32_t picture = itemImage >= 0 ? itemImage : e.image;
        const Over on = overThing(e.lightX, e.lightY);
        const Glowing glowing(batches_, e.bloom);
        const std::int32_t shadow =
            picture >= 0 && !e.bloom && alpha == 255
                ? castShadow(f, *e.sprite, picture, e.x + e.sprite->offsetX + on.x, sy + on.y, base + on.y, on.up)
                : -1;
        addBoard(*e.sprite, e.x + e.sprite->offsetX + on.x, sy + on.y, e.lightX + on.x, base + on.y,
                 e.light ? *e.light : lightAt(e.lightX, e.lightY), alpha, 0, shadow, on.up);
        if (picture >= 0 && !e.bloom && alpha == 255 && !(e.sightArt && (e.sightArt->classes & oc::Light))) {
            castCard(*e.sprite, picture, e.x + e.sprite->offsetX + on.x, base + on.y, sy + on.y, on.up, e.lightX + on.x, false);
        }
        if (boards_.size() > before && (!e.bloom || itemImage >= 0) && !onUs) {
            // (Not missiles and other lights; but glowing items: a potion, a staff.)
            pickBoard(before, e.lightX, e.lightY, e.x + e.sprite->offsetX, sy, base, itemImage,
                      e.sightArt && interactiveType(*e.sightArt), itemImage >= 0);
        }
    }
}

void View3D::drawHeld(const Frame& f)
{
    // What we hold, in the corners of the view (Minecraft style): the weapon on the right, a
    // shield on the left, as their pictures on the ground; bobbing as we walk, the weapon
    // swinging while Action is held.
    if (!f.client || !f.art || !f.modifiers) {
        return;
    }
    const nox::client::InventoryItem* weapon = nullptr;
    const nox::client::InventoryItem* shield = nullptr;
    const TypeArt* weaponArt = nullptr;
    const TypeArt* shieldArt = nullptr;
    // The first equipped weapon, and a shield, from our inventory.
    for (const auto& [netCode, item] : f.client->world().self().inventory) {
        if (!item.equipped) {
            continue;
        }
        const TypeArt* a = f.art->get(item.typeId);
        if (!a || !a->still) {
            continue;
        }
        if (a->itemColours == ItemColours::Weapon && !weapon) {
            weapon = &item;
            weaponArt = a;
        } else if (a->itemColours == ItemColours::Armor && a->nameShield) {
            shield = &item;
            shieldArt = a;
        }
    }
    // The swing: half a sine over kSwing seconds, begun as Action's binding goes down (Action goes
    // once a press, held or not: HeadlessClient::holdAction).
    const double now = static_cast<double>(SDL_GetTicksNS()) / 1e9;
    constexpr double kSwing = 0.42;
    const bool pressed = f.attacking && !attackWasHeld_;
    attackWasHeld_ = f.attacking;
    if (pressed && (swingStart_ < 0 || now - swingStart_ > kSwing)) {
        swingStart_ = now;
    } else if (swingStart_ >= 0 && now - swingStart_ > kSwing) {
        swingStart_ = -1;
    }
    const float swing = swingStart_ >= 0 ? static_cast<float>(std::sin((now - swingStart_) / kSwing * std::numbers::pi)) : 0.0f;
    const float w = static_cast<float>(viewW_);
    const float h = static_cast<float>(viewH_);
    // The walk bob: side to side and up, by the distance walked (walkPhase_).
    const float bobX = std::cos(walkPhase_) * w * 0.008f;
    const float bobY = std::abs(std::sin(walkPhase_)) * h * 0.018f;
    // Lit as the ground at the eye, never under 70 a channel.
    Rgb light = f.light ? f.light->sample(eyeX_, eyeY_) : Rgb{255, 255, 255};
    for (auto& c : light) {
        c = std::max<std::uint8_t>(c, 70);
    }

    // Each is drawn into a square of its own (its colours through SpriteCache::render, the
    // material shader's), then onto the screen turned: the ground pictures lie at an angle.
    constexpr int kHeld = 256;
    if (!heldTarget_) {
        heldTarget_ = SDL_CreateTexture(f.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, kHeld, kHeld);
        if (!heldTarget_) {
            return;
        }
        SDL_SetTextureBlendMode(heldTarget_, SDL_BLENDMODE_BLEND);
    }
    const auto draw = [&](const nox::client::InventoryItem& item, const TypeArt& a, float cxFrac, float cyFrac, float size,
                          float dx, float dy, double angle) {
        const auto materials = itemMaterials(a, &item.modifiers, *f.modifiers);
        const Sprite* s = materials ? f.sprites.tinted(*a.still, *materials) : f.sprites.get(*a.still);
        if (!s || s->width <= 0 || s->height <= 0) {
            return;
        }
        // Fitted and centred in the square (its colours through SpriteCache::render). The original
        // art by a whole number, its pixels kept square (then only the square's own scaling onto
        // the screen smooths it: sharp, not blurred); the pack's filtered.
        float fit = static_cast<float>(kHeld) / std::max(s->width, s->height);
        if (!s->hd) {
            fit = std::max(1.0f, std::floor(fit));
        }
        SDL_Texture* const previous = SDL_GetRenderTarget(f.renderer);
        SDL_SetRenderTarget(f.renderer, heldTarget_);
        SDL_SetRenderDrawColor(f.renderer, 0, 0, 0, 0);
        SDL_RenderClear(f.renderer);
        const SDL_ScaleMode was = s->scale; // (the 2D view's, put back)
        s->scale = s->hd ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST;
        const SDL_FRect inside{std::round((kHeld - s->width * fit) / 2), std::round((kHeld - s->height * fit) / 2), s->width * fit,
                               s->height * fit};
        const SDL_FRect src{0, 0, s->imageWidth(), s->rect.h};
        f.sprites.render(*s, &src, inside);
        s->scale = was;
        SDL_SetRenderTarget(f.renderer, previous);

        // On the screen: a square `size` of the view's height, centred at the given fractions of the view.
        const float side = h * size;
        const SDL_FRect dst{w * cxFrac - side / 2 + dx, h * cyFrac - side / 2 + dy, side, side};
        SDL_SetTextureColorMod(heldTarget_, light[0], light[1], light[2]);
        SDL_SetTextureScaleMode(heldTarget_, SDL_SCALEMODE_LINEAR);
        SDL_RenderTextureRotated(f.renderer, heldTarget_, nullptr, &dst, angle, nullptr, SDL_FLIP_NONE);
    };
    // The pack's model when it has one (its grip low in the corner), else the picture.
    if (shield && !drawHeldModel(f, *shieldArt, true, w * 0.17f - bobX, h * 0.97f + bobY, 0, light)) {
        draw(*shield, *shieldArt, 0.14f, 0.88f, 0.30f, -bobX, bobY, 0);
    }
    if (weapon && !drawHeldModel(f, *weaponArt, false, w * 0.80f + bobX - swing * w * 0.16f, h * 1.0f + bobY - swing * h * 0.06f,
                                 swing, light)) {
        // Turned upright (the ground picture lies blade down-right); a swing sweeps it across.
        draw(*weapon, *weaponArt, 0.80f, 0.80f, 0.55f, bobX - swing * w * 0.16f, bobY - swing * h * 0.06f,
             kHeldAngle - swing * 70.0);
    }
}

bool View3D::drawHeldModel(const Frame& f, const TypeArt& a, bool shield, float gripX, float gripY, float swing, const Rgb& light)
{
    ModelPack* const pack = assets_ && modelsOn_ ? assets_->first() : nullptr; // (a version 1 pack's)
    if (!pack) {
        return false;
    }
    auto it = heldOf_.find(&a);
    if (it == heldOf_.end()) {
        it = heldOf_.emplace(&a, pack->find("Held:" + a.name)).first;
    }
    if (!it->second) {
        return false;
    }
    const ModelPack::Mesh& mesh = *it->second->mesh;
    // The view's space: x right, y up, z ahead. The grip kDepth ahead, under (gripX, gripY).
    constexpr float kDepth = 40;
    const float cx = static_cast<float>(viewW_) / 2;
    const float cy = static_cast<float>(viewH_) / 2;
    const float gx = (gripX - cx) * kDepth / ownFocal();
    const float gy = -(gripY - cy) * kDepth / ownFocal();
    // Its turn from its grip frame (Equipment's: +Y the tip, +Z the blade's broad face; a shield +Z
    // outward; a bow +X its shot, a crossbow +Y its shot and +Z up), row-major, v' = M v.
    using M = std::array<float, 9>;
    const auto mul = [](const M& p, const M& q) {
        M r{};
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                r[i * 3 + j] = p[i * 3] * q[j] + p[i * 3 + 1] * q[3 + j] + p[i * 3 + 2] * q[6 + j];
            }
        }
        return r;
    };
    const auto rad = [](float d) { return d * kPi / 180; };
    const auto rx = [&](float d) { const float c = std::cos(rad(d)), s = std::sin(rad(d)); return M{1, 0, 0, 0, c, -s, 0, s, c}; };
    const auto ry = [&](float d) { const float c = std::cos(rad(d)), s = std::sin(rad(d)); return M{c, 0, s, 0, 1, 0, -s, 0, c}; };
    const auto rz = [&](float d) { const float c = std::cos(rad(d)), s = std::sin(rad(d)); return M{c, -s, 0, s, c, 0, 0, 0, 1}; };
    M r;
    if (shield) {
        r = mul(rz(-8), ry(150)); // (its face turned to us and the middle, as its picture shows it)
    } else if (a.name == "Bow") {
        r = mul(rz(12), ry(-90));
    } else if (a.name == "CrossBow") {
        r = mul(ry(180 - 8), rx(-90));
    } else {
        // The tip up, leaning ahead and to the middle; a swing chops it down and across.
        r = mul(rz(20 + 35 * swing), mul(rx(35 + 60 * swing), ry(-25)));
    }
    const auto turn = [&](float x, float y, float z) {
        return std::array<float, 3>{r[0] * x + r[1] * y + r[2] * z, r[3] * x + r[4] * y + r[5] * z, r[6] * x + r[7] * y + r[8] * z};
    };
    // Shaded by its faces' turn to a light from above, behind and the left (both sides alike).
    constexpr float kLx = -0.35f, kLy = 0.6f, kLz = -0.72f;
    heldVerts_.clear();
    heldTris_.clear();
    for (std::size_t p = 0; p < mesh.parts.size(); ++p) {
        const ModelPack::Part& part = mesh.parts[p];
        const int first = static_cast<int>(heldVerts_.size());
        for (const ModelPack::Vertex& v : part.vertices) {
            const auto [x, y, z] = turn(v.x, v.y, v.z);
            const float vz = std::max(z + kDepth, 1.0f);
            const auto [nx, ny, nz] = turn(v.nx, v.ny, v.nz);
            const float shade = (0.55f + 0.45f * std::abs(nx * kLx + ny * kLy + nz * kLz)) / 255;
            heldVerts_.push_back({{cx + ownFocal() * (x + gx) / vz, cy - ownFocal() * (y + gy) / vz},
                                  {light[0] * shade, light[1] * shade, light[2] * shade, 1},
                                  {v.u, v.v}});
        }
        for (std::size_t t = 0; t + 2 < part.indices.size(); t += 3) {
            HeldTri tri{0, static_cast<int>(p), {}};
            for (int k = 0; k < 3; ++k) {
                const ModelPack::Vertex& v = part.vertices[part.indices[t + static_cast<std::size_t>(k)]];
                tri.index[k] = first + static_cast<int>(part.indices[t + static_cast<std::size_t>(k)]);
                tri.depth += turn(v.x, v.y, v.z)[2];
            }
            heldTris_.push_back(tri);
        }
    }
    // Far to near (no depth buffer here: it's drawn over the scene), each run of one part's
    // triangles in one call with its texture.
    std::ranges::sort(heldTris_, [](const HeldTri& p, const HeldTri& q) { return p.depth > q.depth; });
    for (std::size_t i = 0; i < heldTris_.size();) {
        const int part = heldTris_[i].part;
        heldIndices_.clear();
        for (; i < heldTris_.size() && heldTris_[i].part == part; ++i) {
            heldIndices_.insert(heldIndices_.end(), std::begin(heldTris_[i].index), std::end(heldTris_[i].index));
        }
        const ModelPack::Part& p = mesh.parts[static_cast<std::size_t>(part)];
        if (SDL_Texture* texture = pack->texture(f.renderer, p.texture)) {
            SDL_SetTextureScaleMode(texture, p.linear ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
            SDL_RenderGeometry(f.renderer, texture, heldVerts_.data(), static_cast<int>(heldVerts_.size()), heldIndices_.data(),
                               static_cast<int>(heldIndices_.size()));
        }
    }
    return true;
}

namespace {

// A floor type by its name: +1 outdoor ground, -1 indoor floor (rooms, caves, dungeons), 0 either.
std::int8_t floorKind(std::string_view name)
{
    std::string lower(name);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto has = [&](std::string_view w) { return lower.find(w) != std::string::npos; };
    if (has("manamine")) {
        return -1;
    }
    for (const std::string_view w : {"grass", "dirt", "weed", "water", "mud", "swamp", "cobble", "ruin", "sand"}) {
        if (has(w)) {
            return 1;
        }
    }
    for (const std::string_view w : {"wood", "rug", "brick", "tile", "checker", "crypt", "dungeon", "cave", "lotd", "marble",
                                     "bones", "crystal", "rock", "busy", "black"}) {
        if (has(w)) {
            return -1;
        }
    }
    return 0;
}

} // namespace

float View3D::outdoorShare(const Frame& f)
{
    constexpr int kCells = 128; // (46-unit cells: the map's 5888 units)
    constexpr float kCellSize = 46;
    if (skyMap_ != f.view.serial()) {
        // Once a map: each cell's floor tiles' kinds, each floor type's worked out once.
        skyMap_ = f.view.serial();
        outdoorCells_.assign(static_cast<std::size_t>(kCells) * kCells, 0);
        std::vector<std::int8_t> kinds(f.view.things_.floors.size(), 0);
        for (std::size_t i = 0; i < kinds.size(); ++i) {
            kinds[i] = floorKind(f.view.things_.floors[i].name);
        }
        for (const auto& tile : f.view.tiles_) {
            if (tile.floor >= kinds.size() || kinds[tile.floor] == 0) {
                continue;
            }
            const int cx = std::clamp(static_cast<int>((tile.x + kCellSize / 2) / kCellSize), 0, kCells - 1);
            const int cy = std::clamp(static_cast<int>((tile.y + kCellSize / 2) / kCellSize), 0, kCells - 1);
            auto& cell = outdoorCells_[static_cast<std::size_t>(cy) * kCells + cx];
            cell = static_cast<std::int8_t>(std::clamp(cell + kinds[tile.floor], -4, 4));
        }
    }
    // The cells within four of the eye's.
    const int ex = static_cast<int>(eyeX_ / kCellSize);
    const int ey = static_cast<int>(eyeY_ / kCellSize);
    int outdoor = 0;
    int indoor = 0;
    for (int y = std::max(0, ey - 4); y <= std::min(kCells - 1, ey + 4); ++y) {
        for (int x = std::max(0, ex - 4); x <= std::min(kCells - 1, ex + 4); ++x) {
            const std::int8_t cell = outdoorCells_[static_cast<std::size_t>(y) * kCells + x];
            outdoor += cell > 0 ? 1 : 0;
            indoor += cell < 0 ? 1 : 0;
        }
    }
    return outdoor + indoor > 0 ? static_cast<float>(outdoor) / static_cast<float>(outdoor + indoor) : -1.0f;
}

bool View3D::drawDepth(const Frame& f)
{
    // Camera space to clip space: across by the focal length; up sheared by the horizon (the
    // look up and down); depth into 0-1 between the near plane and far.
    const float kFar = std::max(4000.0f, top_ + (above_ >= 1 ? 2000.0f : 3200.0f));
    const float nearest = std::max(kNear, top_ - 2000);
    const float xs = focal_ / (static_cast<float>(viewW_) / 2);
    const float ya = 1 - 2 * horizon_ / static_cast<float>(viewH_);
    const float yb = 2 * focal_ / static_cast<float>(viewH_);
    const float za = kFar / (kFar - nearest);
    const float zb = -nearest * kFar / (kFar - nearest);
    gpuVerts_.resize(tris_.size());
    // Each vertex: clip x and y, depth mapped into 0-1, w the camera depth (for the perspective
    // divide), then its texture coordinates and colour.
    for (std::size_t i = 0; i < tris_.size(); ++i) {
        const ClipVertex& v = tris_[i];
        // (The fog colour's share: what the distance took from the colour, the eye's way.)
        gpuVerts_[i] = {v.p.x * xs, v.p.depth * ya + v.p.up * yb, v.p.depth * za + zb, v.p.depth, v.u, v.v,
                        1 - fog(flatDistance(v.p.x, v.p.depth - top_)), v.c.r, v.c.g, v.c.b, v.c.a};
    }
    gpuDraws_.clear();
    for (const auto& item : items_) {
        if (item.board) {
            continue; // (not made with the depth pass up)
        }
        const Batch& b = batches_[static_cast<std::size_t>(item.index)];
        if (b.count == 0 || (!b.texture && b.kind == DepthPass::Kind::Scene)) {
            continue;
        }
        if (b.sprite && !b.sprite->ready()) {
            continue; // (an atlas page's new images uploaded before our pass; a failed BC7 batch's left out)
        }
        gpuDraws_.push_back({b.texture, b.sprite, b.first, b.count, b.alpha < 255 || b.soft, b.linear, item.depth, b.kind});
        gpuDraws_.back().glows = b.glows;
        gpuDraws_.back().place = b.place;
        gpuDraws_.back().foot = b.foot;
        if (b.shadowImage >= 0) {
            if (const ShadowInfo& sh = shadowInfo(f, b.shadowImage); sh.any) {
                gpuDraws_.back().mask = depth_->mask(b.shadowImage, sh.width, sh.height, sh.mask);
            }
        }
    }
    if (flat() && darkOn_) {
        // Over all of the view, as far as the floor's end.
        const auto first = static_cast<int>(gpuVerts_.size());
        for (const auto& [x, y] : {SDL_FPoint{-1, 1}, {3, 1}, {-1, -3}}) {
            gpuVerts_.push_back({x, y, 0, 1, (x + 1) / 2, (1 - y) / 2, 0, 1, 1, 1, above()});
        }
        gpuDraws_.push_back({dark_, nullptr, first, 3, false, true, 0, DepthPass::Kind::Dark});
        gpuDraws_.back().place = DepthPass::Place::Floor;
    }
    depth_->setOrdered(flat());
    depth_->setThrough(seeThrough(za, zb));
    laps().lap("vertices");
    SDL_Texture* scene = depth_->render(f.renderer, viewW_, viewH_, gpuVerts_, gpuDraws_, modelsUp() ? store_.get() : nullptr);
    if (!scene) {
        // (The frame drawn back to front instead; the pass is tried again next frame.)
        if (!depthFallbackLogged_) {
            depthFallbackLogged_ = true;
            SDL_Log("view3d: the depth pass failed at %dx%d (%s): drawing back to front while it does", viewW_, viewH_, SDL_GetError());
        }
        return false;
    }
    const SDL_FRect all{0, 0, static_cast<float>(viewW_), static_cast<float>(viewH_)};
    SDL_RenderTexture(f.renderer, scene, nullptr, &all);
    if (flat()) {
        drawOver(f);
    }
    addHalo(f);
    return true;
}

void View3D::drawSorted(const Frame& f)
{
    // Back to front (painter's: no depth buffer); runs of geometry with one texture in one call.
    std::ranges::stable_sort(items_, [](const Item& a, const Item& b) { return a.depth > b.depth; });
    SDL_Texture* runTexture = nullptr;
    std::optional<std::uint64_t> runUploaded; // (the BC7 batches up in this run: Sprite::uploadedBy)
    const auto flushRun = [&] {
        if (!runVerts_.empty()) {
            SDL_RenderGeometry(f.renderer, runTexture, runVerts_.data(), static_cast<int>(runVerts_.size()), nullptr, 0);
        }
        runVerts_.clear();
    };
    for (const auto& item : items_) {
        if (item.board) {
            flushRun();
            runTexture = nullptr;
            const Board& b = boards_[static_cast<std::size_t>(item.index)];
            const Sprite& s = *b.sprite;
            s.scale = s.hd ? SDL_SCALEMODE_LINEAR : (b.scale >= 1 ? SDL_SCALEMODE_PIXELART : SDL_SCALEMODE_LINEAR);
            SDL_SetTextureColorMod(s.texture, b.light[0], b.light[1], b.light[2]);
            SDL_SetTextureAlphaMod(s.texture, b.alpha);
            const SDL_FRect src{0, 0, s.imageWidth(), s.rect.h};
            f.sprites.render(s, &src, b.dst);
            SDL_SetTextureColorMod(s.texture, 255, 255, 255);
            SDL_SetTextureAlphaMod(s.texture, 255);
            continue;
        }
        const Batch& b = batches_[static_cast<std::size_t>(item.index)];
        if (b.count == 0 || b.kind != DepthPass::Kind::Scene) {
            continue; // (particles: the depth pass's only)
        }
        if (b.texture != runTexture) {
            flushRun();
            runTexture = b.texture;
            runUploaded.reset();
            if (b.sprite) {
                b.sprite->ready(); // (an atlas page's new images uploaded)
            }
            SDL_SetTextureScaleMode(runTexture, SDL_SCALEMODE_PIXELART);
        }
        if (b.sprite && b.sprite->gpu) {
            // (The BC7 uploads sent once a run; then each sprite's batch against them: one whose
            // batch failed to go up is drawn once it has.)
            if (!runUploaded) {
                runUploaded = b.sprite->owner ? b.sprite->owner->gpuUploaded() : 0;
            }
            if (!b.sprite->uploadedBy(*runUploaded)) {
                continue;
            }
        }
        // Each triangle clipped to the near plane, then projected; a clipped one (4 corners) as a fan.
        for (int i = 0; i < b.count; i += 3) {
            ClipVertex out[4];
            const int m = clipTriangle(&tris_[static_cast<std::size_t>(b.first + i)], out);
            for (int k = 1; k + 1 < m; ++k) {
                for (const int j : {0, k, k + 1}) {
                    runVerts_.push_back({project(out[j].p), out[j].c, {out[j].u, out[j].v}});
                }
            }
        }
    }
    flushRun();
}

bool View3D::offView(float x, float y) const
{
    constexpr float kSide = 16;   // a picture's half width past the sides
    constexpr float kBelow = 64;  // a picture rising from below the bottom edge
    return x < seenLeft_ - kSide || x > seenRight_ + kSide || y < seenTop_ || y > seenBottom_ + kBelow;
}

std::uint8_t View3D::alphaOf(const MapView::SceneSprite& e)
{
    // Near by, where it matters in a fight, all of it is there at once; and a missile always.
    constexpr float kAtOnce = 180, kSlowest = 380; // units
    constexpr float kComes = 0.4f; // seconds
    constexpr double kGone = 0.25;
    if (above_ >= 1 || e.fadeSelf || e.sightKey == 0 || (e.sightArt && (e.sightArt->classes & nox::things::ObjectClass::Missile))) {
        return e.alpha;
    }
    const double now = arrivalClock_;
    if (arrivals_.size() > 1024) {
        std::erase_if(arrivals_, [&](const auto& a) { return now - a.second.last > kGone; });
    }
    Arrival& a = arrivals_[e.sightKey];
    if (now - a.last > kGone) {
        a.first = now;
    }
    a.last = now;
    const float comes = kComes * std::clamp((std::hypot(e.lightX - eyeX_, e.lightY - eyeY_) - kAtOnce) / (kSlowest - kAtOnce), 0.0f, 1.0f);
    const float there = comes > 0 ? std::clamp((static_cast<float>(now - a.first) + 0.016f) / comes, 0.0f, 1.0f) : 1.0f;
    return static_cast<std::uint8_t>(std::lround(static_cast<float>(e.alpha) * there));
}

bool View3D::unseen(float x, float y) const
{
    return sight_ && (offView(x, y) || !sight_->visible(x, y));
}

bool View3D::unseen(const MapView::SceneSprite& e) const
{
    if (!sight_ || e.fadeSelf) {
        return false; // (our own unit's: always in sight)
    }
    if (offView(e.lightX, e.lightY)) {
        return true;
    }
    if (e.sightArt) {
        return !sight_->drawableSeen(*e.sightArt, e.sightKey, e.lightX, e.lightY, e.sightZ, e.sightDoorAngle,
                                     e.drawnImage ? *e.drawnImage : nox::client::DrawnImage{});
    }
    return !sight_->visible(e.lightX, e.lightY);
}

void View3D::makeJumpCurve(const Frame& f, const TypeArt& art)
{
    constexpr std::size_t kIdle = 0;
    constexpr std::size_t kJump = 3;
    jumpCurve_ = {};
    jumpCurve_.art = &art;
    const auto& states = art.draw.playerStates;
    if (states.size() <= kJump || !states[kJump] || !states[kIdle] || !states[kJump]->naked || !states[kIdle]->naked) {
        return;
    }
    const auto& jump = *states[kJump];
    const auto& idle = *states[kIdle];
    jumpCurve_.step = static_cast<float>(jump.frameDelay) + 1;
    // Each frame's top (its picture's offsetY: the shared canvas's rows) against the IDLE's first
    // frame's, facing east and facing west, averaged.
    std::vector<float> sum(jump.frames, 0.0f);
    int facings = 0;
    for (const auto facing : {nox::things::GridDirection::E, nox::things::GridDirection::W}) {
        const auto slot = static_cast<std::size_t>(facing);
        const auto& frames = (*jump.naked)[slot];
        const auto& still = (*idle.naked)[slot];
        const Sprite* stand = still.empty() ? nullptr : f.sprites.get(still[0]);
        if (!stand || frames.size() < sum.size()) {
            continue;
        }
        std::vector<float> rise(sum.size());
        bool all = true;
        for (std::size_t i = 0; i < rise.size() && all; ++i) {
            const Sprite* s = f.sprites.get(frames[i]);
            all = s != nullptr;
            rise[i] = s ? stand->offsetY - s->offsetY : 0;
        }
        if (all) {
            for (std::size_t i = 0; i < sum.size(); ++i) {
                sum[i] += rise[i];
            }
            ++facings;
        }
    }
    if (facings > 0) {
        for (float& r : sum) {
            r /= static_cast<float>(facings);
        }
        jumpCurve_.rise = std::move(sum);
    }
    if (debugLog()) {
        std::string list;
        for (const float r : jumpCurve_.rise) {
            list += std::to_string(r).substr(0, 5) + " ";
        }
        SDL_Log("view3d: %s's jump, %d game frames a frame, the head's rise by frame: %s", art.name.c_str(),
                static_cast<int>(jumpCurve_.step), list.c_str());
    }
}

float View3D::jumpLift(const Frame& f)
{
    // Only our own player, only in JUMP (3) or RUNNING_JUMP (7) (the server's jump: no height,
    // a push along our facing while the animation plays; the lift seen in 2D is drawn in its
    // frames), and its landing.
    constexpr std::uint8_t kJump = 3;
    constexpr std::uint8_t kRunningJump = 7;
    constexpr double kLandingHold = 3; // (live_scene's: the last frame held this long at most)
    if (!f.self || !f.art) {
        return 0;
    }
    const bool jumping = f.self->animState == kJump || f.self->animState == kRunningJump;
    if (jumping) {
        jumpStart_ = f.self->animStart;
    }
    if (jumpStart_ < 0) {
        return 0;
    }
    const TypeArt* art = f.art->get(f.self->typeId);
    if (!art) {
        return 0;
    }
    if (jumpCurve_.art != art) {
        makeJumpCurve(f, *art);
    }
    const auto& rise = jumpCurve_.rise;
    const double step = jumpCurve_.step;
    const double frames = static_cast<double>(rise.size()) * step;
    const double end = frames + kLandingHold;
    const double t = f.time - jumpStart_;
    // Done (or cut short before its last frame by another state): level again.
    if (rise.empty() || t < 0 || t >= end || (!jumping && t < frames - step)) {
        if (!jumping) {
            jumpStart_ = -1;
        }
        return 0;
    }
    // Between the frames' middles by the game's time: from level at the start, back to level by
    // the end of the landing.
    const auto at = [&](std::size_t i) { return static_cast<double>(i) * step + step / 2; };
    if (t < at(0)) {
        return static_cast<float>(rise[0] * t / at(0));
    }
    for (std::size_t i = 0; i + 1 < rise.size(); ++i) {
        if (t < at(i + 1)) {
            const double u = (t - at(i)) / step;
            return static_cast<float>(rise[i] + (rise[i + 1] - rise[i]) * u);
        }
    }
    const double last = at(rise.size() - 1);
    return static_cast<float>(rise.back() * (end - t) / (end - last));
}

float View3D::seenYaw() const
{
    return above_ >= 1 ? -kPi / 2 : yaw_ + std::remainder(-kPi / 2 - yaw_, 2 * kPi) * above_;
}

// Between first person and the view from above, or at once where there's nothing to go on from: the view
// just come up, another map, or no view from above.
void View3D::moveView(const Frame& f, float dt)
{
    const bool up = !enabled_;
    if (!fromAbove_ || dt <= 0 || viewCut_ || wayMap_ != f.view.serial()) {
        way_ = up ? 1.0f : 0.0f;
    } else {
        way_ = swoop::move(way_, up, dt);
    }
    wayMap_ = f.view.serial();
    above_ = swoop::eased(way_);
    top_ = swoop::back(above_, kFromAbove);
}

void View3D::draw(const Frame& f)
{
    viewW_ = f.camera.viewWidth;
    viewH_ = f.camera.viewHeight;
    // A game's sight (Frame::sight): what the 2D view shows, its rectangle and its sight test.
    sight_ = f.client ? f.sight : nullptr;
    const Camera& seen = f.seen ? *f.seen : f.camera;
    seenLeft_ = seen.left();
    seenTop_ = seen.top();
    seenRight_ = seen.right();
    seenBottom_ = seen.bottom();
    // The frame's time (capped at 0.1 s), for the viewer's flight.
    const std::uint64_t nowNs = SDL_GetTicksNS();
    const float dt = lastNs_ ? std::min(static_cast<float>(nowNs - lastNs_) / 1e9f, 0.1f) : 0.0f;
    viewCut_ = nowNs - lastNs_ > 1'000'000'000; // (not drawn for a while)
    lastNs_ = nowNs;
    frameDt_ = dt;
    arrivalClock_ += std::min(dt, 1 / 30.0f);
    laps().lap("the rest of the frame");
    if (!f.client && enabled_) {
        // The map viewer: the arrows fly the eye about.
        const auto [forward, side] = walkKeys();
        f.camera.x += (std::cos(yaw_) * forward - std::sin(yaw_) * side) * kWalkSpeed * dt;
        f.camera.y += (std::sin(yaw_) * forward + std::cos(yaw_) * side) * kWalkSpeed * dt;
    }
    // Our place, steadier than the server's whole units have it (view3d_eye.hpp).
    const SteadyPlace::Place place = steady_.step({f.camera.x, f.camera.y, f.self ? f.self->z : 0.0f}, f.cell, f.glides, dt);
    // The held weapon bobs by how far we moved (a jump of 50 or more is a teleport, not a walk).
    const float moved = std::hypot(place[0] - mapX_, place[1] - mapY_);
    if (moved < 50) {
        walkPhase_ += moved * 0.07f;
    }
    const float lastX = eyeX_;
    const float lastY = eyeY_;
    const float lastZ = eyeZ_;
    eyeX_ = mapX_ = place[0];
    eyeY_ = mapY_ = place[1];
    // Our eye at our height (an elevator, a pit) plus a jump's (the head's rise as its animation
    // draws it).
    const float selfZ = place[2];
    eyeZ_ = std::max(kMinEye, kEyeHeight + selfZ + jumpLift(f));
    // From above, the 2D view's own place: its camera's.
    moveView(f, dt);
    outside_ = top_ > kOwnHead;
    outsideTurn_ = 0;
    // On a building's stairs or a bridge, higher by a little at a time (the mean of a step about us).
    if ((!stairs_.empty() || !bridges_.empty()) && above_ < 1) {
        constexpr float kAbout = 11;
        for (const auto& [dx, dy] : {SDL_FPoint{0, 0}, {kAbout, 0}, {-kAbout, 0}, {0, kAbout}, {0, -kAbout}}) {
            const Over o = over(mapX_ + dx, mapY_ + dy);
            eyeX_ += o.x / 5 * (1 - above_);
            eyeY_ += o.y / 5 * (1 - above_);
            eyeZ_ += o.up / 5;
        }
    }
#ifndef NOX_NO_TEST_COMMANDS
    // (Tests: NOXSDL_VIEW3D_TOP=DISTANCE: the 2D view's projection, from that far off. With it _OUTSIDE=0,0,DEGREES.)
    if (const char* const from = SDL_getenv("NOXSDL_VIEW3D_TOP"); from && f.client) {
        top_ = static_cast<float>(SDL_atof(from));
        above_ = 1;
        outside_ = true;
    }
    // (Tests: NOXSDL_VIEW3D_OUTSIDE=DISTANCE,HEIGHT[,DEGREES we're turned by]: ourselves seen from there, as another player sees us.)
    static float turn = 0;
    static const std::optional<SDL_FPoint> outside = [] {
        SDL_FPoint p{100, 60};
        const char* const given = SDL_getenv("NOXSDL_VIEW3D_OUTSIDE");
        return given && std::sscanf(given, "%f,%f,%f", &p.x, &p.y, &turn) > 0 ? std::optional(p) : std::nullopt;
    }();
    if (f.client && outside) {
        outside_ = true;
        outsideTurn_ = turn;
        eyeX_ -= std::cos(yaw_) * outside->x;
        eyeY_ -= std::sin(yaw_) * outside->x;
        eyeZ_ += outside->y - kEyeHeight;
    }
#endif
    moveBoom(f, dt);
    outside_ = outside_ || boom_ > kOwnHead;
    eyeZ_ = top_ + eyeZ_ * (1 - above_);
    playerX_ = mapX_;
    playerY_ = mapY_;
    if (f.client) {
        if (const auto at = f.client->position()) {
            playerX_ = static_cast<float>(at->first);
            playerY_ = static_cast<float>(at->second);
        }
    }
    // A ride: a teleport with us well above the floor or below it the frame before (Ride).
    // Our height and our place are told apart, and the height's jump (from above one floor to below the next) can be shown
    // first: the ride is by the height before it.
    constexpr float kHeightJump = 30;
    constexpr double kApart = 10; // (game frames)
    if (f.self && moved < 50 && std::fabs(selfZ - lastSelfZ_) >= kHeightJump) {
        early_ = {lastSelfZ_, lastZ, f.time};
    }
    const bool early = f.time >= early_.at && f.time - early_.at < kApart;
    const float leftZ = early ? early_.height : lastSelfZ_;
    if (f.self && moved >= 50 && std::fabs(leftZ) >= kRideHeight && top_ == 0) {
        startRide(f, lastX, lastY, early ? early_.eye : lastZ, leftZ > 0);
        early_.at = -kApart;
    }
    lastSelfZ_ = selfZ;
    if (ride_ && (top_ > 0 || f.time < ride_->start || f.time - ride_->start >= kRideFrames)) {
        endRide();
    }
    // The depth pass made once, on the first frame (NOXSDL_VIEW3D_NO_DEPTH keeps the fallback).
    if (!depthTried_) {
        depthTried_ = true;
        if (!SDL_getenv("NOXSDL_VIEW3D_NO_DEPTH")) {
            depth_ = DepthPass::create(f.renderer);
        }
    }
    // The model pack once, with the depth pass (models drawn only with it).
    openAssets();

    // The old place during a ride, then ours, then the old laid over ours by the band.
    if (ride_) {
        drawRide(f);
    }
    drawEye(f);
    if (ride_) {
        compositeRide(f);
    }

    // The mouse's target: a thing the pick is on (its foot).
    // Else the ground straight ahead where the crosshair meets it (looking down), else straight
    // ahead, flat, at a run's distance. A ground point is laid along our facing from where the
    // server has us, at its distance from the eye, so the cursor's way from us is exactly the
    // crosshair's (the game turns us to the cursor as the 2D view's mouse does).
    if (top_ > 0) {
        pick_.reset(); // (the view's middle isn't our own look yet)
    }
    targetThing_ = pick_ && pickThing_;
    if (pickFrom_ > 0) {
        aimFromBehind();
    } else if (!targetThing_) {
        float t = 300;
        if (pick_) {
            t = std::hypot(pick_->x - mapX_, pick_->y - mapY_);
        } else if (const float tanPitch = std::tan(pitch_); tanPitch < -1e-3f) {
            t = stairsAhead().value_or(std::min((eyeZ_ - top_) / -tanPitch, kDrawDistance));
        }
        pick_ = SDL_FPoint{playerX_ + std::cos(yaw_) * t, playerY_ + std::sin(yaw_) * t};
    }
    target_ = pick_;
    nameTarget(f);
    if (debugLog()) {
        static std::uint64_t lastLog = 0;
        if (SDL_GetTicks() - lastLog > 1000) {
            lastLog = SDL_GetTicks();
            SDL_Log("view3d: pick %s at %.0f,%.0f", targetThing_ ? "thing" : "ground", pick_->x, pick_->y);
            if (drawFrames_ > 0) {
                SDL_Log("view3d: draw %.2f ms a frame (%d frames), %zu figures", drawMs_ / drawFrames_, drawFrames_, figures_ ? figures_->people().size() : 0);
                logAssets(drawFrames_);
                logShadows();
                SDL_Log("view3d: of a frame, ms (the longest): %s", laps().text(drawFrames_).c_str());
            }
            drawMs_ = 0;
            drawFrames_ = 0;
        }
    }

    if (!ownDrawn_ && top_ == 0 && !outside_) {
        drawHeld(f);
    }
    laps().lap("held");
    if (debugLog()) {
        const double ms = static_cast<double>(SDL_GetTicksNS() - nowNs) / 1e6;
        (ride_ ? rideDrawMs_ : drawMs_) += ms;
        ++(ride_ ? rideDrawFrames_ : drawFrames_);
    }
}

void View3D::drawEye(const Frame& f)
{
    // This frame's view: its rotation, the focal length for the field of view, and the horizon moved
    // by the pitch.
    const float yaw = seenYaw();
    cos_ = std::cos(yaw);
    sin_ = std::sin(yaw);
    camX_ = camX();
    camY_ = camY();
    focal_ = swoop::focal(above_, top_, static_cast<float>(viewW_) / 2 / std::tan(static_cast<float>(fieldOfView_) * kPi / 360),
                          static_cast<float>(viewW_) / (seenRight_ - seenLeft_));
    centreX_ = static_cast<float>(viewW_) / 2;
    horizon_ = static_cast<float>(viewH_) / 2 + swoop::look(top_, std::tan(pitch_)) * focal_;

    f.view.setTime(f.time);
    f.view.setCollectBloom(false);
    // This frame's geometry, built afresh.
    tris_.clear();
    batches_.clear();
    boards_.clear();
    items_.clear();
    solidSpots_.clear();
    casters_.clear();

    // The pick: the nearest wall, door or billboard on the crosshair. Not the floor: everything
    // standing on it is drawn over it, and a wall's hit is in front of the floor's by its height.
    pickDepth_ = kDrawDistance;
    pick_.reset();
    pickThing_ = false;

    beginShadows(f);
    beginPeople();
    if (flat()) {
        sortAbove(f);
    }
    beginAssets(f); // (which things are models: before the floor's texture, which those lying in it are left out of)
    laps().lap("models");
    beginSpells(f);
    drawFloorTexture(f);
    laps().lap("floor");
    if (flat()) {
        if (depth_) {
            depth_->setFogColour({0, 0, 0, 1}); // (past the map's end, as in the 2D view)
            depth_->setSky(nullptr);
            depth_->setMist(nullptr);
            depth_->setFog(nullptr);
            depth_->setFalls(nullptr);
        }
    } else if (depth_) {
        updateSky(f, sideEye_ ? 0.0f : frameDt_);
        addMist(f);
        addFog(f);
        addWeather(f);
    }
    addFloor(f);
    addBehind(f);
    laps().lap("sky and ground");
    addWalls(f);
    laps().lap("walls");
    if (flat()) {
        addAbove(f);
    } else {
        addFacades(f); // (stood up along the walls' lines)
        laps().lap("facades");
        addThings(f);
    }
    laps().lap("things");
    castShadows(f);
    laps().lap("shadow casters");
    if (flat() && !shadowsOn_) {
        paintShadows(f);
    }
    drawShadows(f); // (into the floor texture, before the pass draws it)
    openFloor(f);   // (and so are the holes the pits and stairs go down through)
    addedQuads_.clear();
    blendedQuads_.clear();
    if (depth_ && !flat()) { // (from above: drawOver)
        if (f.effects) {
            addEffects(f);
        }
        for (const auto& ring : rings_) {
            if (ring && ring->radius > 0) {
                addRing(*ring); // (with them: drawn over the world's floor, behind what stands in front of it)
            }
        }
        // Two batches: the blended far to near, the added in any order (the depth pass draws
        // them after the world).
        std::ranges::sort(blendedQuads_, [](const ParticleQuad& a, const ParticleQuad& b) { return a.depth > b.depth; });
        for (const auto& [quads, kind] : {std::pair{&blendedQuads_, DepthPass::Kind::ParticlesBlended},
                                         std::pair{&addedQuads_, DepthPass::Kind::ParticlesAdded}}) {
            Batch batch{nullptr, nullptr, static_cast<int>(tris_.size()), 0, 255, false, kind};
            for (const auto& q : *quads) {
                emit(batch, q.v, 4);
            }
            if (batch.count > 0) {
                items_.push_back({0, false, static_cast<int>(batches_.size())});
                batches_.push_back(batch);
            }
        }
    }

    laps().lap("shadows, effects");
    // The depth pass, else (no GPU pass, or it failed) the painter's fallback.
    if (!depth_ || !drawDepth(f)) {
        drawSorted(f);
    }
    laps().lap("the pass");
}

void View3D::startRide(const Frame& f, float x, float y, float z, bool up)
{
    ride_ = Ride{x, y, z, up, f.time};
    rideDrawMs_ = 0;
    rideDrawFrames_ = 0;
    if (debugLog()) {
        SDL_Log("view3d: a ride %s from %.0f,%.0f (eye %.0f high) to %.0f,%.0f, %llu ms in", up ? "up" : "down", x, y, z, eyeX_,
                eyeY_, static_cast<unsigned long long>(SDL_GetTicks()));
    }
}

void View3D::drawRide(const Frame& f)
{
    // Its target, made at the ride's start (or the view's new size).
    if (rideTarget_ && (rideTarget_->w != viewW_ || rideTarget_->h != viewH_)) {
        SDL_DestroyTexture(rideTarget_);
        rideTarget_ = nullptr;
    }
    if (!rideTarget_) {
        rideTarget_ = SDL_CreateTexture(f.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, viewW_, viewH_);
        if (!rideTarget_) {
            SDL_Log("view3d: a ride's target %dx%d: %s", viewW_, viewH_, SDL_GetError());
            endRide();
            return;
        }
        SDL_SetTextureBlendMode(rideTarget_, SDL_BLENDMODE_NONE);
    }
    // The old place's light, as noxsdl's light map takes it there (Frame::lightAt), on the light
    // grid (per-pixel light would want a target the floor texture's size). The frame's light is
    // about the new place.
    Frame old = f;
    old.sight = nullptr; // (the 2D view's sight is the new place's)
    old.light = nullptr;
    if (f.light && f.lightAt) {
        if (!rideLight_) {
            rideLight_ = std::make_unique<LightMap>();
        }
        Camera lit = worldCamera(f.camera);
        lit.x = ride_->x;
        lit.y = ride_->y;
        f.lightAt(*rideLight_, lit);
        old.light = rideLight_.get();
    }
    // The old eye (the look is ours), into the target; then ours put back. No ring there.
    const float x = eyeX_, y = eyeY_, z = eyeZ_;
    const SightMap* sight = sight_;
    const auto rings = std::exchange(rings_, {});
    const float mapX = std::exchange(mapX_, ride_->x);
    const float mapY = std::exchange(mapY_, ride_->y);
    eyeX_ = ride_->x;
    eyeY_ = ride_->y;
    eyeZ_ = ride_->z;
    sight_ = nullptr;
    SDL_Texture* const previous = SDL_GetRenderTarget(f.renderer);
    SDL_SetRenderTarget(f.renderer, rideTarget_);
    SDL_SetRenderDrawColor(f.renderer, 0, 0, 0, SDL_ALPHA_OPAQUE);
    SDL_RenderClear(f.renderer);
    sideEye_ = true; // (its sky worked out afresh, not eased: ours is)
    drawEye(old);
    sideEye_ = false;
    SDL_SetRenderTarget(f.renderer, previous);
    mapX_ = mapX;
    mapY_ = mapY;
    eyeX_ = x;
    eyeY_ = y;
    eyeZ_ = z;
    sight_ = sight;
    rings_ = rings;
}

void View3D::compositeRide(const Frame& f)
{
    if (!rideTarget_) {
        return;
    }
    // The band's place: eased from off one edge to off the other.
    const float w = static_cast<float>(viewW_);
    const float h = static_cast<float>(viewH_);
    const float band = std::round(h * kRideBand);
    const float s = static_cast<float>(std::clamp((f.time - ride_->start) / kRideFrames, 0.0, 1.0));
    const float eased = s * s * (3 - 2 * s);
    const float top = std::round(ride_->up ? -band + eased * (h + band) : h - eased * (h + band));
    // The old place on the near side: below the band going up, above it going down.
    const SDL_FRect old = ride_->up ? SDL_FRect{0, top + band, w, h - top - band} : SDL_FRect{0, 0, w, top};
    if (old.h > 0) {
        SDL_RenderTexture(f.renderer, rideTarget_, &old, &old);
    }
    // The band: a slab of the floor's thickness, the floor's stone darkened, lit along its top
    // edge and darkest at its bottom, with a soft shadow on each side.
    struct Row {
        float at;    ///< down the band (0-1)
        float light; ///< the floor's colour times this
    };
    static constexpr Row kRows[] = {{0, 0.85f}, {0.06f, 0.6f}, {0.5f, 0.34f}, {0.94f, 0.16f}, {1, 0.06f}};
    std::vector<SDL_Vertex> verts;
    std::vector<int> indices;
    const auto quadRows = [&](float y0, float y1, SDL_FColor c0, SDL_FColor c1, float v0, float v1, float u0, float u1) {
        const int at = static_cast<int>(verts.size());
        verts.push_back({{0, y0}, c0, {u0, v0}});
        verts.push_back({{w, y0}, c0, {u1, v0}});
        verts.push_back({{w, y1}, c1, {u1, v1}});
        verts.push_back({{0, y1}, c1, {u0, v1}});
        indices.insert(indices.end(), {at, at + 1, at + 2, at, at + 2, at + 3});
    };
    // A strip of the floor a little way from the eye (not what we stand on: the elevator's own ring).
    const float perUnit = floorTextureSize_ > 0 ? floorTexelsPerUnit_ / static_cast<float>(floorTextureSize_) : 0.0f;
    const float stripHeight = 2 * kRideStripHalf * band / w * perUnit;
    const float u0 = (std::round(eyeX_) - kRideStripHalf - floorLeft_) * perUnit;
    const float u1 = u0 + 2 * kRideStripHalf * perUnit;
    const float vTop = (std::round(eyeY_) + kRideStripSouth - floorTop_) * perUnit;
    for (std::size_t i = 0; i + 1 < std::size(kRows); ++i) {
        const Row& a = kRows[i];
        const Row& b = kRows[i + 1];
        const auto tone = [&](float l) {
            return floorTexture_ ? SDL_FColor{l, l, l, 1} : SDL_FColor{0.45f * l, 0.40f * l, 0.34f * l, 1};
        };
        quadRows(top + a.at * band, top + b.at * band, tone(a.light), tone(b.light), vTop + a.at * stripHeight,
                 vTop + b.at * stripHeight, u0, u1);
    }
    SDL_RenderGeometry(f.renderer, floorTexture_, verts.data(), static_cast<int>(verts.size()), indices.data(),
                       static_cast<int>(indices.size()));
    verts.clear();
    indices.clear();
    const float shadow = band * 0.3f;
    const SDL_FColor dark{0, 0, 0, 0.5f};
    const SDL_FColor clear{0, 0, 0, 0};
    quadRows(top - shadow, top, clear, dark, 0, 0, 0, 0);
    quadRows(top + band, top + band + shadow, dark, clear, 0, 0, 0, 0);
    SDL_BlendMode blend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(f.renderer, &blend);
    SDL_SetRenderDrawBlendMode(f.renderer, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(f.renderer, nullptr, verts.data(), static_cast<int>(verts.size()), indices.data(),
                       static_cast<int>(indices.size()));
    SDL_SetRenderDrawBlendMode(f.renderer, blend);
}

void View3D::endRide()
{
    if (ride_ && debugLog() && rideDrawFrames_ > 0) {
        SDL_Log("view3d: the ride's frames drew in %.2f ms a frame (%d frames), its target %dx%d (%.1f MB)",
                rideDrawMs_ / rideDrawFrames_, rideDrawFrames_, viewW_, viewH_, viewW_ * viewH_ * 4 / 1048576.0);
    }
    ride_.reset();
    if (rideTarget_) {
        SDL_DestroyTexture(rideTarget_);
        rideTarget_ = nullptr;
    }
    rideLight_.reset();
}

} // namespace noxsdl
