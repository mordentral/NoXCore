// The first-person 3D view (see view3d.hpp for the design): building each frame's floor, walls,
// things and effects as camera-space triangles, the crosshair's pick, and the held weapon. The
// triangles go to the depth pass (view3d_gpu.cpp) when the GPU allows, else drawSorted.
#include "view3d.hpp"

#include "effects.hpp"
#include "effects_draw.hpp"
#include "pad/gamepad_manager.hpp"
#include "player_art.hpp"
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
constexpr float kFloorRadius = 800;   // the floor texture reaches this far each way from the eye
constexpr float kDrawDistance = 760;  // nothing further is drawn (the server sends about a screen's worth)
constexpr float kFogStart = 340;      // from here to kDrawDistance the world fades to black
constexpr float kNear = 2;            // the near plane, world units in front of the eye
constexpr float kEyeHeight = 44;      // a Nox character's eyes (ZSIZE ~ 50-60)
constexpr float kWallThickness = 6;
// A wall's later picture layers (wallLayers) pulled this share nearer the eye each, along their rays: at
// the draw distance a quarter unit, several times the depth buffer's step there, and the same pixels.
constexpr float kLayerNudge = 3e-4f;
constexpr float kHalfFov = 0.7853982f; // 90 degrees across
constexpr float kMouseTurn = 0.0035f;  // radians per mouse unit (noxsdl scales the raw counts to game pixels)
constexpr float kMaxPitch = 1.1f;
constexpr float kWalkSpeed = 320;      // the viewer's free flight, units a second
constexpr float kCell = 23;            // the wall grid
constexpr double kHeldAngle = 270;     // the held weapon's turn (clockwise degrees) from its ground picture
constexpr float kMinEye = 8;           // the eye never lower (down a pit)
constexpr float kRideHeight = 8;       // a teleport this far above or below the floor is a ride (View3D::Ride)
constexpr double kRideFrames = 20;     // a ride's band crosses the view in this many game frames
constexpr float kRideBand = 0.14f;     // the band's height, of the view's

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
    endRide(); // (its target and light map's textures)
    depth_.reset(); // (its pipelines, shaders, buffers and textures, on the renderer's GPU device)
    if (models_) {
        models_->releaseTextures(); // (made again on the next renderer)
    }
    if (floorTexture_) {
        SDL_DestroyTexture(floorTexture_);
        floorTexture_ = nullptr;
    }
    if (heldTarget_) {
        SDL_DestroyTexture(heldTarget_);
        heldTarget_ = nullptr;
    }
    floorTextureSize_ = 0;
    floorSprite_.texture = nullptr;
}

void View3D::setLook(float yawDegrees, float pitchDegrees)
{
    yaw_ = yawDegrees * kPi / 180;
    pitch_ = std::clamp(pitchDegrees * kPi / 180, -kMaxPitch, kMaxPitch);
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
        // FPS keys: 1-5 the spell bar's slots, E / R the previous / next spell set (the game's
        // controls, run as its own bindings would run them).
        const char* fpsControl = nullptr;
        switch (code) {
        case SDL_SCANCODE_1: fpsControl = "InvokeSlot1"; break;
        case SDL_SCANCODE_2: fpsControl = "InvokeSlot2"; break;
        case SDL_SCANCODE_3: fpsControl = "InvokeSlot3"; break;
        case SDL_SCANCODE_4: fpsControl = "InvokeSlot4"; break;
        case SDL_SCANCODE_5: fpsControl = "InvokeSlot5"; break;
        case SDL_SCANCODE_E: fpsControl = "PreviousSpellSet"; break;
        case SDL_SCANCODE_R: fpsControl = "NextSpellSet"; break;
        default: break;
        }
        if (fpsControl) {
            if (!active() || windowWantsMouse_) {
                return false; // (typing, or the 2D view's own keys)
            }
            if (down && !event.key.repeat) {
                control = fpsControl;
                if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_5) {
                    aimUntilMs_ = SDL_GetTicks() + kAimMs; // (facing the crosshair while it's cast)
                }
            }
            return true;
        }
        // W A S D (and the arrows) walk.
        bool* key = code == SDL_SCANCODE_UP || code == SDL_SCANCODE_W       ? &keyUp_
                    : code == SDL_SCANCODE_DOWN || code == SDL_SCANCODE_S   ? &keyDown_
                    : code == SDL_SCANCODE_LEFT || code == SDL_SCANCODE_A   ? &keyLeft_
                    : code == SDL_SCANCODE_RIGHT || code == SDL_SCANCODE_D  ? &keyRight_
                                                                            : nullptr;
        if (!key) {
            return false;
        }
        if (!down) {
            *key = false;
            return active();
        }
        if (!active() || windowWantsMouse_) {
            return false; // (typing, or the 2D view's own arrows)
        }
        *key = true;
        return true;
    }
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        keyUp_ = keyDown_ = keyLeft_ = keyRight_ = altHeld_ = false;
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
        if (looking() && event.button.which != pad::GamepadManager::kPadMouse) { // (the pad's clicks are on a window it has)
            event.button.x = -10000; // on no window: the crosshair is on the world
            event.button.y = -10000;
        }
        return false;
    case SDL_EVENT_MOUSE_WHEEL:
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
    if (!looking() || !target_) {
        return std::nullopt;
    }
    SDL_FPoint p = *target_;
    if (running && !targetThing_) {
        constexpr float kRunReach = 160;
        if (padWalks() && !aiming()) {
            // The pad's stick: out by its lean (a walk's distance, or a run's), along the same line.
            p = SDL_FPoint{playerX_ + cos_ * padReach_, playerY_ + sin_ * padReach_};
        } else if (std::hypot(p.x - playerX_, p.y - playerY_) < kRunReach) {
            p = SDL_FPoint{playerX_ + cos_ * kRunReach, playerY_ + sin_ * kRunReach};
        }
    }
    return SDL_FPoint{(p.x - camera.left()) * camera.zoom, (p.y - camera.top()) * camera.zoom};
}

std::optional<std::uint8_t> View3D::facing() const
{
    if (!active()) {
        return std::nullopt;
    }
    return toFacing(yaw_);
}

bool View3D::aiming() const
{
    return SDL_GetTicks() < aimUntilMs_;
}

bool View3D::walking(bool attacking) const
{
    if (!active() || windowWantsMouse_) {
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
        return toFacing(yaw_);
    }
    const auto [forward, side] = walkInput();
    return toFacing(yaw_ + std::atan2(side, forward));
}

std::pair<float, float> View3D::walkInput() const
{
    const float forward = static_cast<float>((keyUp_ ? 1 : 0) - (keyDown_ ? 1 : 0));
    const float side = static_cast<float>((keyRight_ ? 1 : 0) - (keyLeft_ ? 1 : 0));
    if (forward != 0 || side != 0 || !padWalks()) {
        return {forward, side};
    }
    return {padForward_, padRight_};
}

bool View3D::padWalks() const
{
    return !keyUp_ && !keyDown_ && !keyLeft_ && !keyRight_ && (padForward_ != 0 || padRight_ != 0);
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
    if (!active() || direction == 4 || direction > 8) {
        return direction;
    }
    // The AnimDir grid's column and row, each -1 to 1.
    const int dx = direction % 3 - 1;
    const int dy = direction / 3 - 1;
    // Turned so our line of sight to it is the 2D view's (north): its facing less that turn.
    const float facingAngle = std::atan2(static_cast<float>(dy), static_cast<float>(dx));
    const float sight = std::atan2(y - eyeY_, x - eyeX_);
    const float seen = facingAngle - (sight + kPi / 2);
    // Snapped to the nearest of the 8 directions.
    const float step = std::round(seen / (kPi / 4)) * (kPi / 4);
    const int ndx = static_cast<int>(std::lround(std::cos(step)));
    const int ndy = static_cast<int>(std::lround(std::sin(step)));
    return static_cast<std::uint8_t>((ndy + 1) * 3 + (ndx + 1));
}

Camera View3D::worldCamera(const Camera& camera) const
{
    if (!active()) {
        return camera;
    }
    Camera c = camera;
    c.zoom = 1;
    c.viewWidth = static_cast<int>(2 * kFloorRadius);
    c.viewHeight = static_cast<int>(2 * kFloorRadius);
    return c;
}

void View3D::drawCrosshair(SDL_Renderer* renderer, Reticle reticle) const
{
    int w = 0, h = 0;
    SDL_GetCurrentRenderOutputSize(renderer, &w, &h);
    SDL_Color c{235, 235, 235, 230};
    switch (reticle) {
    case Reticle::Plain:
        break;
    case Reticle::Enemy:
        c = {255, 60, 40, 255};
        break;
    case Reticle::Friend:
        c = {60, 170, 255, 255};
        break;
    case Reticle::Pickup:
        c = {255, 210, 60, 255};
        break;
    case Reticle::Use:
        c = {80, 255, 110, 255};
        break;
    case Reticle::Talk:
        c = {90, 240, 240, 255};
        break;
    case Reticle::Caution:
        c = {255, 140, 30, 255};
        break;
    case Reticle::Target:
        c = {230, 90, 255, 255};
        break;
    }
    if (debugLog()) {
        static std::uint64_t lastLog = 0;
        if (SDL_GetTicks() - lastLog > 1000) {
            lastLog = SDL_GetTicks();
            SDL_Log("view3d: crosshair %d at %dx%d, target %s", static_cast<int>(reticle), w, h, targetThing_ ? "thing" : "ground");
        }
    }
    // Sized to the output (1 at 600 high): four arms `len` long, `gap` from the centre, `t` thick,
    // each over a dark outline.
    const float s = std::max(1.0f, static_cast<float>(h) / 600.0f);
    const float cx = std::floor(static_cast<float>(w) / 2);
    const float cy = std::floor(static_cast<float>(h) / 2);
    const float gap = std::round(4 * s);
    const float len = std::round(7 * s);
    const float t = std::max(2.0f, std::round(2 * s));
    const SDL_FRect arms[4] = {{cx - gap - len, cy - t / 2, len, t},
                               {cx + gap, cy - t / 2, len, t},
                               {cx - t / 2, cy - gap - len, t, len},
                               {cx - t / 2, cy + gap, t, len}};
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 150);
    for (const auto& a : arms) {
        const SDL_FRect o{a.x - 1, a.y - 1, a.w + 2, a.h + 2};
        SDL_RenderFillRect(renderer, &o);
    }
    SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
    SDL_RenderFillRects(renderer, arms, 4);
    if (reticle != Reticle::Plain) {
        // Something to do there: a dot in the middle too.
        const SDL_FRect dot{cx - t / 2, cy - t / 2, t, t};
        SDL_RenderFillRect(renderer, &dot);
    }
}

// World to camera space: depth along the view's flat forward (cos_, sin_), x along its right
// (-sin_, cos_), up from the eye's height.
View3D::Cam View3D::toCam(float x, float y, float z) const
{
    const float dx = x - eyeX_;
    const float dy = y - eyeY_;
    return {-dx * sin_ + dy * cos_, dx * cos_ + dy * sin_, z - eyeZ_};
}

// Perspective: focal_ pixels per unit at depth 1; up counts from the horizon line, which the
// pitch moves (shear look), so verticals stay vertical.
SDL_FPoint View3D::project(const Cam& p) const
{
    const float k = focal_ / p.depth;
    return {centreX_ + p.x * k, horizon_ - p.up * k};
}

// 1 out to kFogStart, falling to 0 at kDrawDistance.
float View3D::fog(float distance) const
{
    return std::clamp((kDrawDistance - distance) / (kDrawDistance - kFogStart), 0.0f, 1.0f);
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
        if (nx * (eyeX_ - midX) + ny * (eyeY_ - midY) <= 0) {
            return;
        }
    }
    const Cam ca = toCam(ax, ay, 0);
    const Cam cb = toCam(bx, by, 0);
    // Wholly behind the eye, or too far off: nothing.
    if (ca.depth < kNear && cb.depth < kNear) {
        return;
    }
    const float distance = std::hypot(midX - eyeX_, midY - eyeY_);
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
    const float length = std::hypot(bx - ax, by - ay) * (tB - tA);
    const int columns = std::clamp(static_cast<int>(length * focal_ / near / 40) + 1, 1, 10);
    const int rows = std::clamp(static_cast<int>((z1 - z0) * focal_ / near / 60) + 1, 1, 8);

    Batch batch{s.texture, &s, static_cast<int>(tris_.size()), 0, 255, s.hd};  // opaque; filtered for HD art
    std::array<SDL_FColor, 11> colours{};
    // Each column edge's light and fog, shared by the quads either side of it.
    for (int i = 0; i <= columns; ++i) {
        const float t = tA + (tB - tA) * static_cast<float>(i) / static_cast<float>(columns);
        const float x = ax + (bx - ax) * t;
        const float y = ay + (by - ay) * t;
        colours[static_cast<std::size_t>(i)] =
            shade(light ? light->sample(x, y) : Rgb{255, 255, 255}, std::hypot(x - eyeX_, y - eyeY_));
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

// Redraws floorTexture_ (made or resized as needed): the floor within kFloorRadius of the eye, from
// above, with the things that lie on it. Sets floorLeft_, floorTop_ and floorTexelsPerUnit_, which
// addFloor and addFacades map the texture by.
void View3D::drawFloorTexture(const Frame& f)
{
    // The floor round the eye as the 2D view draws it, seen from straight above.
    // Twice the texels per world unit with the HD pack.
    const float texels = f.sprites.usingPack() ? 2.0f : 1.0f;
    const int size = static_cast<int>(2 * kFloorRadius * texels);
    if (!floorTexture_ || floorTextureSize_ != size) {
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
    // A camera centred on the eye (whole units) whose view is exactly the texture.
    Camera above;
    above.x = std::round(eyeX_);
    above.y = std::round(eyeY_);
    above.zoom = texels;
    above.viewWidth = size;
    above.viewHeight = size;
    floorLeft_ = above.left();
    floorTop_ = above.top();
    floorTexelsPerUnit_ = texels;

    // Drawn into the texture, then the previous render target put back.
    SDL_Texture* const previous = SDL_GetRenderTarget(f.renderer);
    SDL_SetRenderTarget(f.renderer, floorTexture_);
    SDL_SetRenderDrawColor(f.renderer, 0, 0, 0, SDL_ALPHA_OPAQUE);
    SDL_RenderClear(f.renderer);
    f.view.drawFloor(f.renderer, above, f.sprites, f.light, nullptr);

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
            // extent is in liveCodes), or past the texture's reach.
            if (!o.art || !(floorType(*o.art) || o.plate) || (f.liveCodes && f.liveCodes->contains(o.extent)) ||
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
            }
        }
    }
    // The live drawables MapView sorts as lying on the floor (their sort y pushed back by kBelow).
    for (const auto& e : f.extra) {
        if (e.sprite && e.sortY < e.lightY - MapView::kBelow / 2 && !unseen(e)) {
            f.view.drawSprite(f.renderer, f.sprites, above, *e.sprite, e.x, e.y, e.light ? *e.light : lightAt(e.lightX, e.lightY),
                              -1e9f, 1e9f, e.alpha);
        }
    }
    SDL_SetRenderTarget(f.renderer, previous);
}

// Lays floorTexture_ on the ground (z 0) as fogged, textured quads, queued as the farthest batch
// so it's under everything.
void View3D::addFloor(const Frame& f)
{
    (void)f;
    if (!floorTexture_) {
        return;
    }
    Batch batch{floorTexture_, nullptr, static_cast<int>(tris_.size()), 0, 255, true};
    // The ground as squares of kGrid units within the draw distance, each culled against the view.
    constexpr float kGrid = 32;
    const float size = static_cast<float>(floorTextureSize_);
    const int i0 = static_cast<int>(std::floor((eyeX_ - kDrawDistance) / kGrid));
    const int i1 = static_cast<int>(std::floor((eyeX_ + kDrawDistance) / kGrid));
    const int j0 = static_cast<int>(std::floor((eyeY_ - kDrawDistance) / kGrid));
    const int j1 = static_cast<int>(std::floor((eyeY_ + kDrawDistance) / kGrid));
    const SDL_FColor white{1, 1, 1, 1};
    for (int j = j0; j <= j1; ++j) {
        for (int i = i0; i <= i1; ++i) {
            const float x0 = static_cast<float>(i) * kGrid;
            const float y0 = static_cast<float>(j) * kGrid;
            const float d = std::hypot(x0 + kGrid / 2 - eyeX_, y0 + kGrid / 2 - eyeY_);
            if (d > kDrawDistance + kGrid) {
                continue;
            }
            const Cam corners[4] = {toCam(x0, y0, 0), toCam(x0 + kGrid, y0, 0), toCam(x0 + kGrid, y0 + kGrid, 0),
                                    toCam(x0, y0 + kGrid, 0)};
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
                    const float x = project(c).x;
                    left = left && x < 0;
                    right = right && x > static_cast<float>(viewW_);
                }
                if (left || right) {
                    continue;
                }
            }
            // Split finer near the eye, so the affine texture mapping of each piece doesn't show.
            const int split = d < 90 ? 4 : d < 260 ? 2 : 1;
            const float g = kGrid / static_cast<float>(split);
            for (int b = 0; b < split; ++b) {
                for (int a = 0; a < split; ++a) {
                    const auto corner = [&](float x, float y) {
                        ClipVertex v;
                        v.p = toCam(x, y, 0);
                        v.u = std::clamp((x - floorLeft_) * floorTexelsPerUnit_ / size, 0.0f, 1.0f);
                        v.v = std::clamp((y - floorTop_) * floorTexelsPerUnit_ / size, 0.0f, 1.0f);
                        const float f2 = fog(std::hypot(x - eyeX_, y - eyeY_));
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
    }
    items_.push_back({1e9f, false, static_cast<int>(batches_.size())}); // under everything
    batches_.push_back(batch);
}

void View3D::addFacades(const Frame& f)
{
    if (!floorTexture_) {
        return;
    }
    const auto& floors = f.view.things_.floors;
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
            for (const auto& t : f.view.tiles_) {
                if (t.floor < floors.size() && floors[t.floor].name.find("Facade") != std::string::npos) {
                    auto& s = south[static_cast<int>(t.x) / 100];
                    s = std::max(s, t.y + kTile);
                }
            }
            for (const auto& [band, y] : south) {
                SDL_Log("view3d: facade x %d-%d: base y %.0f", band * 100, band * 100 + 99, y);
            }
        }
    }
    if (facadeFloorsOf_ != &floors || facadeFloors_.size() != floors.size()) {
        facadeFloorsOf_ = &floors;
        facadeFloors_.clear();
        for (const auto& floor : floors) {
            facadeFloors_.push_back(floor.name.find("Facade") != std::string::npos ? 1 : 0);
        }
    }
    // Mark the cells each facade tile's diamond covers.
    bool any = false;
    for (const auto& t : f.view.tiles_) {
        if (t.floor >= floors.size() || !facadeFloors_[t.floor]) {
            continue;
        }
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
    addFace(s, sx0, sy0, ax, ay, bx, by, mx0, my0, mx1, my1, 0, height * (1 + wallRaise_), light, false, 1 / (1 + wallRaise_), 0,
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

void View3D::wallLayers(const Frame& f, const nox::map::Wall& w,
                        const std::unordered_map<std::uint16_t, const nox::map::Wall*>& cells, std::vector<WallLayer>& out)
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
            const auto it = cells.find(MapView::wallKey(w.x + kCorner[k][1], w.y + kCorner[k][2]));
            if (it == cells.end()) {
                continue;
            }
            const nox::map::Wall& c = *it->second;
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
    // Which corners walls end at, to close the free ends only.
    std::map<std::pair<int, int>, int> ends;
    const auto inRange = [&](const nox::map::Wall& w) {
        return std::hypot(static_cast<float>(w.x) * kCell + 11.5f - eyeX_, static_cast<float>(w.y) * kCell + 11.5f - eyeY_) <=
               kDrawDistance + 40;
    };
    const auto key = [](float x, float y) { return std::pair{static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y))}; };
    // The ways arms leave each point (centres and corners), as a bit per compass octant: an arm
    // is run on past a point only where nothing carries straight on from it (an angle), else
    // the two would overlap in one plane.
    const auto octant = [](float dx, float dy) {
        const int a = static_cast<int>(std::lround(std::atan2(dy, dx) / (kPi / 4))) & 7;
        return static_cast<std::uint8_t>(1u << a);
    };
    std::map<std::pair<int, int>, std::uint8_t> ways;
    std::unordered_map<std::uint16_t, const nox::map::Wall*> cells; // (wallLayers' neighbours)
    std::vector<WallArm> arms;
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
        cells[MapView::wallKey(w.x, w.y)] = &w;
        arms.clear();
        wallArms(w, arms);
        for (const auto& a : arms) {
            ++ends[key(a.bx, a.by)];
            if (a.capA) {
                ++ends[key(a.ax, a.ay)];
            }
            ways[key(a.ax, a.ay)] |= octant(a.bx - a.ax, a.by - a.ay);
            ways[key(a.bx, a.by)] |= octant(a.ax - a.bx, a.ay - a.by);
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
        const ModelPack::Entry* model = wallModel(f, w);
        if (model) {
            wallLayers_.clear();
        } else {
            wallLayers(f, w, cells, wallLayers_);
            if (wallLayers_.empty()) {
                continue;
            }
        }
        const float pictured = wallHeight(f, w.material);
        const float height = model ? model->mesh->hi[1] : pictured * (1 + wallRaise_);
        if (model) {
            addModel(f, *model->mesh, static_cast<float>(w.x) * kCell + 11.5f, static_cast<float>(w.y) * kCell + 11.5f,
                     model->yaw, 0, f.light, false, false, 0);
        }
        // Its centre in front of (or just behind) the eye counts as seen.
        if (toCam(static_cast<float>(w.x) * kCell + 11.5f, static_cast<float>(w.y) * kCell + 11.5f, 0).depth > -30) {
            f.view.seenWalls_.drawn(MapView::wallKey(w.x, w.y)); // (the minimap's seen walls)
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
            const bool straightOnA = ways[key(arm.ax, arm.ay)] & octant(-dx, -dy);
            const bool straightOnB = ways[key(arm.bx, arm.by)] & octant(dx, dy);
            const bool sharedEnd = ends[key(arm.bx, arm.by)] > 1;
            const float backA = arm.capA || straightOnA ? 0.0f : h;
            const float onB = !sharedEnd || straightOnB ? 0.0f : h;
            const float ax = arm.ax - dx * backA;
            const float ay = arm.ay - dy * backA;
            const float bx = arm.bx + dx * onB;
            const float by = arm.by + dy * onB;
            const float nx = -dy * h; // a side's offset
            const float ny = dx * h;
            wallLines_.push_back({ax, ay, bx, by, height});
            // The two sides, textured from the centre line; the free ends closed. Each picture a
            // layer, later ones a hair nearer the eye (the 2D view's order wins the depth test).
            const bool capB = arm.capB && !sharedEnd; // (end caps only where no other arm meets the end)
            const bool capA = arm.capA && ends[key(arm.ax, arm.ay)] == 1;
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
                if (t > kNear && t < pickDepth_ && u >= 0 && u <= 1 && z >= 0 && z <= height) {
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
        const float d = std::hypot(o.x - (l.ax + ex * u), o.y - (l.ay + ey * u));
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
        if (t > kNear && t < pickDepth_ && u >= 0 && u <= 1) {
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

namespace {
// The shadows' fall per unit of height (the art's light: from the upper right, shadows down-left
// on the screen), and how dark they are.
constexpr float kShadowX = -0.55f;
constexpr float kShadowY = 0.55f;
constexpr float kShadowAlpha = 0.42f;
} // namespace

std::int32_t View3D::castShadow(const Frame& f, const Sprite& s, std::int32_t image, float sx, float sy, float base)
{
    if (image < 0) {
        return -1;
    }
    const ShadowInfo& sh = shadowInfo(f, image);
    if (!sh.any || sh.body.w <= 0 || sh.body.h <= 0) {
        return -1;
    }
    if (std::hypot(sx + static_cast<float>(sh.body.x + sh.body.w / 2) - eyeX_, base - eyeY_) < kFloorRadius) {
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
    if (casters_.empty() || !floorTexture_) {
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
    const int w = d->width;
    const int h = d->height;
    info.width = w;
    info.height = h;
    info.mask.assign(static_cast<std::size_t>(w) * h, 0);
    const auto px = [&](int x, int y) { return &d->rgba[(static_cast<std::size_t>(y) * w + x) * 4]; };
    const auto clear = [&](int x, int y) { return x < 0 || y < 0 || x >= w || y >= h || px(x, y)[3] <= 16; };
    // The art paints a thing's shadow on the ground as a patch of one flat dark grey (r = g = b, 48
    // or under, solid). Each such patch of one colour, 4-connected, counts as shadow when it's big
    // (40 pixels or more: dark grey details inside a body are small) and lies on the picture's edge
    // (a tenth of its pixels, at least 6, beside clear ones: a patch inside a body has none).
    const auto shadowGrey = [&](int x, int y) {
        const std::uint8_t* p = px(x, y);
        return p[3] == 255 && p[0] == p[1] && p[1] == p[2] && p[0] <= 48;
    };
    std::vector<std::uint8_t> seen(static_cast<std::size_t>(w) * h, 0);
    std::vector<int> patch;
    std::vector<int> stack;
    for (int y0 = 0; y0 < h; ++y0) {
        for (int x0 = 0; x0 < w; ++x0) {
            const std::size_t i0 = static_cast<std::size_t>(y0) * w + x0;
            if (seen[i0] || !shadowGrey(x0, y0)) {
                continue;
            }
            const std::uint8_t grey = px(x0, y0)[0];
            patch.clear();
            stack.assign(1, static_cast<int>(i0));
            seen[i0] = 1;
            int edge = 0;
            while (!stack.empty()) {
                const int i = stack.back();
                stack.pop_back();
                patch.push_back(i);
                const int x = i % w;
                const int y = i / w;
                bool onEdge = false;
                for (const auto [dx, dy] : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
                    const int nx = x + dx;
                    const int ny = y + dy;
                    if (clear(nx, ny)) {
                        onEdge = true;
                        continue;
                    }
                    const std::size_t n = static_cast<std::size_t>(ny) * w + nx;
                    if (!seen[n] && shadowGrey(nx, ny) && px(nx, ny)[0] == grey) {
                        seen[n] = 1;
                        stack.push_back(static_cast<int>(n));
                    }
                }
                edge += onEdge ? 1 : 0;
            }
            const int size = static_cast<int>(patch.size());
            if (size >= 40 && edge >= std::max(6, size / 10)) {
                for (const int i : patch) {
                    info.mask[static_cast<std::size_t>(i)] = 1;
                }
                info.any = true;
            }
        }
    }
    // The shadow's soft edge: the pixels beside it that are dark and grey, or see-through, taken
    // in too (twice: two pixels deep).
    if (info.any) {
        for (int pass = 0; pass < 2; ++pass) {
            std::vector<std::uint8_t> grown = info.mask;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const std::size_t i = static_cast<std::size_t>(y) * w + x;
                    if (info.mask[i] || clear(x, y)) {
                        continue;
                    }
                    bool beside = false;
                    for (const auto [dx, dy] : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
                        const int nx = x + dx;
                        const int ny = y + dy;
                        beside = beside || (nx >= 0 && ny >= 0 && nx < w && ny < h && info.mask[static_cast<std::size_t>(ny) * w + nx]);
                    }
                    if (!beside) {
                        continue;
                    }
                    const std::uint8_t* q = px(x, y);
                    const int hi = std::max({q[0], q[1], q[2]});
                    const int lo = std::min({q[0], q[1], q[2]});
                    if ((hi <= 72 && hi - lo <= 16) || q[3] < 255) {
                        grown[i] = 1;
                    }
                }
            }
            info.mask = std::move(grown);
        }
    }
    if (debugLog()) {
        // (Debug: NOXSDL_VIEW3D_SHADOWDUMP=<folder>: each picture looked at, its shadow in red.)
        if (const char* dir = SDL_getenv("NOXSDL_VIEW3D_SHADOWDUMP"); dir && *dir) {
            if (SDL_Surface* out = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32)) {
                for (int y = 0; y < h; ++y) {
                    auto* row = static_cast<std::uint8_t*>(out->pixels) + static_cast<std::size_t>(y) * out->pitch;
                    for (int x = 0; x < w; ++x) {
                        const std::uint8_t* q = px(x, y);
                        const bool m = info.mask[static_cast<std::size_t>(y) * w + x] != 0;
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
    // The body: the solid pixels but the shadow's.
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (!clear(x, y) && !info.mask[static_cast<std::size_t>(y) * w + x]) {
                x0 = std::min(x0, x);
                y0 = std::min(y0, y);
                x1 = std::max(x1, x);
                y1 = std::max(y1, y);
            }
        }
    }
    info.body = x1 >= x0 ? SDL_Rect{x0, y0, x1 - x0 + 1, y1 - y0 + 1} : SDL_Rect{0, 0, w, h};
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
    // plane on. Clipped by each side's half-plane (inside: away from its outward normal) and by
    // the heights.
    float tMin = kNear;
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
    // A box facing the eye: its footprint a square of `half` each way round the middle of what's
    // drawn, turned to the view (its sides along our right and our forward).
    const float rx = -sin_; // (our right: facing east, south)
    const float ry = cos_;
    const float mx = fx + rx * across;
    const float my = fy + ry * across;
    const SDL_FPoint square[4] = {{mx + (cos_ + rx) * half, my + (sin_ + ry) * half},
                                  {mx + (cos_ - rx) * half, my + (sin_ - ry) * half},
                                  {mx + (-cos_ - rx) * half, my + (-sin_ - ry) * half},
                                  {mx + (-cos_ + rx) * half, my + (-sin_ + ry) * half}};
    if (const auto t = rayPrism(square, 4, z0, z1); t && *t < pickDepth_) {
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
    const SDL_FPoint rect[4] = {{x0 - kPad, y0 - kPad}, {x1 + kPad, y0 - kPad}, {x1 + kPad, y1 + kPad}, {x0 - kPad, y1 + kPad}};
    if (const auto t = rayPrism(rect, 4, 0, kHeight); t && *t < pickDepth_) {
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
        if (nx * (eyeX_ - (p.x + q.x) / 2) + ny * (eyeY_ - (p.y + q.y) / 2) <= 0) {
            return; // (facing away)
        }
        // Seen in 2D (facing the bottom of the screen): the picture as drawn. Hidden: the other
        // way's picture (or its own) at the point turned half round the centre, which is on the
        // side parallel to this one that the picture shows.
        const bool shown = ny > 0;
        const Fit& fit = shown || !hidden.s ? front : hidden;
        Batch batch{fit.s->texture, fit.s, static_cast<int>(tris_.size()), 0, 255, fit.s->hd};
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
    batch.shadowImage = image;
    for (int i = 0; i < kSides; ++i) {
        const float a0 = angleOf(i);
        const float a1 = angleOf(i + 1);
        const float am = (a0 + a1) / 2;
        const float nx = std::cos(am);
        const float ny = std::sin(am);
        const float mr = fit.columnRadius[kColumnRings / 2] * scale;
        if (nx * (eyeX_ - (ox + nx * mr)) + ny * (eyeY_ - (oy + ny * mr)) <= 0) {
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

const ModelPack::Entry* View3D::modelFor(const TypeArt& art)
{
    if (!models_ || !modelsOn_) {
        return nullptr;
    }
    const auto it = modelOf_.find(&art);
    if (it != modelOf_.end()) {
        return it->second;
    }
    return modelOf_.emplace(&art, models_->find(art.name)).first->second;
}

const ModelPack::Entry* View3D::wallModel(const Frame& f, const nox::map::Wall& w)
{
    const auto& walls = f.view.things_.walls;
    if (!models_ || !modelsOn_ || w.material >= walls.size()) {
        return nullptr;
    }
    if (wallModelSets_ != &walls) {
        wallModelOf_.clear();
        wallModelSets_ = &walls;
    }
    // As wallImage picks the picture: the windowed piece (11, 12) for a window in 0 or 1.
    const unsigned dir = w.direction & 0x7F;
    const bool window = dir <= 1 && f.view.windows_.contains(MapView::wallKey(w.x, w.y));
    const std::uint32_t key = (std::uint32_t{w.material} << 16) | ((dir + (window ? 11 : 0)) << 8) | w.variant;
    if (const auto it = wallModelOf_.find(key); it != wallModelOf_.end()) {
        return it->second;
    }
    // Its own variant, else the set's first; the plain piece where there's no windowed one.
    const auto find = [&](unsigned d) -> const ModelPack::Entry* {
        char name[96];
        for (const unsigned variant : {static_cast<unsigned>(w.variant), 0u}) {
            std::snprintf(name, sizeof name, "Wall_%s_%02u_v%u", walls[w.material].name.c_str(), d, variant);
            if (const auto* model = models_->find(name)) {
                return model;
            }
        }
        return nullptr;
    };
    const ModelPack::Entry* model = window ? find(dir + 11) : nullptr;
    if (!model) {
        model = find(dir);
    }
    return wallModelOf_.emplace(key, model).first->second;
}

void View3D::addModel(const Frame& f, const ModelPack::Mesh& mesh, float ox, float oy, float yaw, float mountZ,
                      const LightMap* light, bool thing, bool lit, std::uint32_t seed)
{
    const float distance = std::hypot(ox - eyeX_, oy - eyeY_);
    const float reach = std::max({-mesh.lo[0], mesh.hi[0], -mesh.lo[2], mesh.hi[2], 0.0f});
    if (distance - reach > kDrawDistance) {
        return;
    }
    // Not when it's wholly outside the view across (behind us, or off to a side), with room for
    // its shadow on the floor at the edge.
    const Cam centre = toCam(ox, oy, 0);
    const float spread = static_cast<float>(viewW_) / 2 / focal_; // (the view's half width at depth 1)
    const float margin = (reach + 40) * std::sqrt(1 + spread * spread);
    if (centre.depth < -margin || std::abs(centre.x) - margin > std::max(centre.depth, 0.0f) * spread) {
        return;
    }
    const std::uint64_t startNs = debugLog() ? SDL_GetTicksNS() : 0;
    // The model's space (Y up, front +Z) to the world's: turned `yaw` clockwise on the map
    // (Nox's y is down, so clockwise is toward +y), X across, Z out, Y up from mountZ.
    const float a = yaw * kPi / 180;
    const float ca = std::cos(a);
    const float sa = std::sin(a);
    const auto worldX = [&](float x, float z) { return ox + x * ca - z * sa; };
    const auto worldY = [&](float x, float z) { return oy + x * sa + z * ca; };
    // A face's shade by its turn (the light from above and the upper left, as the art's): never
    // under kFloor, so its own texture's shading still shows.
    constexpr float kFloor = 0.62f;
    constexpr float kLx = -0.33f, kLy = -0.45f, kLz = 0.83f;
    // The light and fog at its footprint's corners (sampled once a model, not a vertex: a sample
    // can walk the lights near it), each vertex's between them.
    const float x0 = mesh.lo[0], x1 = mesh.hi[0], z0 = mesh.lo[2], z1 = mesh.hi[2];
    const auto cornerColour = [&](float x, float z) {
        const float wx = worldX(x, z);
        const float wy = worldY(x, z);
        return shade(light ? light->sample(wx, wy) : Rgb{255, 255, 255}, std::hypot(wx - eyeX_, wy - eyeY_));
    };
    const SDL_FColor c00 = cornerColour(x0, z0), c10 = cornerColour(x1, z0), c01 = cornerColour(x0, z1), c11 = cornerColour(x1, z1);
    const float invX = x1 > x0 ? 1 / (x1 - x0) : 0.0f;
    const float invZ = z1 > z0 ? 1 / (z1 - z0) : 0.0f;
    for (const ModelPack::Part& part : mesh.parts) {
        SDL_Texture* texture = models_->texture(f.renderer, part.texture);
        if (!texture) {
            continue;
        }
        modelVerts_.resize(part.vertices.size());
        for (std::size_t i = 0; i < part.vertices.size(); ++i) {
            const ModelPack::Vertex& v = part.vertices[i];
            const float x = worldX(v.x, v.z);
            const float y = worldY(v.x, v.z);
            const float nx = v.nx * ca - v.nz * sa;
            const float ny = v.nx * sa + v.nz * ca;
            const float turn = kFloor + (1 - kFloor) * std::max(0.0f, nx * kLx + ny * kLy + v.ny * kLz);
            const float tx = std::clamp((v.x - x0) * invX, 0.0f, 1.0f);
            const float tz = std::clamp((v.z - z0) * invZ, 0.0f, 1.0f);
            const auto mix = [&](float a, float b, float c, float d) {
                const float near = a + (b - a) * tx;
                return (near + (c + (d - c) * tx - near) * tz) * turn;
            };
            const SDL_FColor c{mix(c00.r, c10.r, c01.r, c11.r), mix(c00.g, c10.g, c01.g, c11.g), mix(c00.b, c10.b, c01.b, c11.b), 1};
            ClipVertex& cv = modelVerts_[i];
            cv.p = toCam(x, y, mountZ + v.y);
            cv.u = v.u;
            cv.v = v.v;
            cv.c = c;
        }
        Batch batch{texture, nullptr, static_cast<int>(tris_.size()), 0, 255, part.linear};
        for (std::size_t t = 0; t + 2 < part.indices.size(); t += 3) {
            const ClipVertex tri[3] = {modelVerts_[part.indices[t]], modelVerts_[part.indices[t + 1]], modelVerts_[part.indices[t + 2]]};
            emit(batch, tri, 3);
        }
        if (batch.count > 0) {
            items_.push_back({distance, false, static_cast<int>(batches_.size())});
            batches_.push_back(batch);
        }
    }
    if (startNs) {
        modelMs_ += static_cast<double>(SDL_GetTicksNS() - startNs) / 1e6;
        ++modelsDrawn_;
    }
    // A lit fire: the game's own flame standing in it (a billboard, animated), sized to it.
    if (lit && f.art) {
        static constexpr const char* kFlames[4] = {"SmallFlame", "MediumFlame", "Flame", "LargeFlame"};
        for (const ModelPack::Fire& fire : mesh.fires) {
            const std::size_t size = fire.width < 12 ? 0 : fire.width < 20 ? 1 : fire.width < 28 ? 2 : 3;
            const TypeArt* flame = f.art->get(flameArt_[size], kFlames[size]);
            if (!flame) {
                continue;
            }
            Pose pose;
            pose.time = f.time;
            pose.netCode = static_cast<std::uint16_t>(seed);
            pose.variant = seed;
            const auto image = pickImage(*flame, pose);
            const Sprite* s = image ? f.sprites.get(*image) : nullptr;
            if (!s) {
                continue;
            }
            const float fx = worldX(fire.x, fire.z);
            const float fy = worldY(fire.x, fire.z);
            // As the 2D view stands it at (fx, fy), lifted to the fire's floor.
            const float sx = fx - flame->halfWidth + s->offsetX;
            const float sy = fy - flame->halfHeight - flame->z + s->offsetY - (mountZ + fire.y);
            addBoard(*s, sx, sy, fx, fy, Rgb{255, 255, 255}, 255, 0);
        }
    }
    if (!thing) {
        return;
    }
    // Its footprint (its bounds turned): the crosshair's prism (its foot), and on the floor its
    // shadow (not a hanging's).
    const SDL_FPoint c[4] = {{worldX(mesh.lo[0], mesh.lo[2]), worldY(mesh.lo[0], mesh.lo[2])},
                             {worldX(mesh.hi[0], mesh.lo[2]), worldY(mesh.hi[0], mesh.lo[2])},
                             {worldX(mesh.hi[0], mesh.hi[2]), worldY(mesh.hi[0], mesh.hi[2])},
                             {worldX(mesh.lo[0], mesh.hi[2]), worldY(mesh.lo[0], mesh.hi[2])}};
    if (mountZ <= 0 && distance < kFloorRadius) {
        Caster caster;
        std::copy(std::begin(c), std::end(c), caster.corners);
        caster.height = mesh.hi[1];
        casters_.push_back(caster);
    }
    if (const auto t = rayPrism(c, 4, mountZ + mesh.lo[1], mountZ + mesh.hi[1]); t && *t < pickDepth_) {
        pickDepth_ = *t;
        pick_ = SDL_FPoint{ox, oy};
        pickThing_ = true;
    }
}

void View3D::addPlacements(const Frame& f)
{
    if (!models_ || !modelsOn_ || models_->placements().empty()) {
        return;
    }
    if (placedMap_ != f.view.serial()) {
        // Once a map: the placements all of whose pieces it has, where the pack has them.
        placedMap_ = f.view.serial();
        placed_.clear();
        for (const auto& p : models_->placements()) {
            const bool all = std::ranges::all_of(p.pieces, [&](const ModelPack::Placement::Piece& piece) {
                return std::ranges::any_of(f.view.objects_, [&](const MapView::Object& o) {
                    return o.art && std::abs(o.x - piece.x) < 1 && std::abs(o.y - piece.y) < 1 && o.art->name == piece.name;
                });
            });
            if (all) {
                placed_.push_back(&p);
            }
        }
    }
    for (const auto* p : placed_) {
        addModel(f, *p->mesh, p->x, p->y, p->yaw, 0, f.light, false, false, 0);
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
    float outX = eyeX_ - ox;
    float outY = eyeY_ - oy;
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
        height = kEyeHeight + 10; // obelisks: a little over our eyes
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
        if (t > kNear && t < pickDepth_ && u >= 0 && u <= 1 && z >= 0 && z <= tall) {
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
                      std::int32_t shadowImage)
{
    const Cam c = toCam(bx, by, 0);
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
    const SDL_FRect dst{centreX_ + (c.x + (sx - bx)) * k, horizon_ + (sy - by + eyeZ_) * k, s.width * k, s.height * k};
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
            const float u0 = s.rect.x / tw;
            const float u1 = (s.rect.x + s.imageWidth()) / tw;
            const float v0 = s.rect.y / th;
            const float v1 = (s.rect.y + s.rect.h) / th;
            const float left = c.x + (sx - bx);
            const float top = by - sy - eyeZ_;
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
                    cv.p = {x, c.depth - bias * 0.01f - rows, 0.05f - eyeZ_};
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
    const Cam c = toCam(x, y, z);
    if (c.depth < kNear) {
        return;
    }
    const float distance = std::hypot(x - eyeX_, y - eyeY_);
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
    const Cam a = toCam(ax, ay, az);
    const Cam b = toCam(bx, by, bz);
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

void View3D::addRing()
{
    if (!ring_ || ring_->radius <= 0) {
        return;
    }
    const Ring& r = *ring_;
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
        cv.p = toCam(r.x + std::cos(angle) * radius, r.y + std::sin(angle) * radius, kLift);
        cv.u = 12 + u; // (mode 3, the ribbon: v across it)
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
    // Beams, 20 up between their ends: lightning (blue, green) and energy bolts, a jagged path
    // drawn afresh each game frame, a wide glow under a bright core.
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
        default:
            continue; // (drain, heal, charm: their orbs; the harpoon's rope: not yet)
        }
        const auto a = fx.endPoint(r.from);
        const auto b = fx.endPoint(r.to);
        if (!a || !b) {
            continue;
        }
        constexpr float kRayHeight = 20;
        const float len = std::hypot(b->x - a->x, b->y - a->y);
        // A piece every 14 units or so (2-24), the inner points jittered up to 6 each way; seeded from
        // the ray, so the path is the same until its seed changes.
        const int pieces = std::clamp(static_cast<int>(len / 14), 2, 24);
        std::minstd_rand rng(r.seed ? r.seed : 1);
        nox::util::uniform_real_distribution<float> jitter(-6, 6);
        float px = a->x, py = a->y, pz = kRayHeight;
        for (int i = 1; i <= pieces; ++i) {
            const float s = static_cast<float>(i) / static_cast<float>(pieces);
            float qx = a->x + (b->x - a->x) * s;
            float qy = a->y + (b->y - a->y) * s;
            float qz = kRayHeight;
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
        const float depth = item ? focal_ / b.scale : toCam(bx, by, 0).depth;
        if (depth >= pickDepth_) {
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
    addPlacements(f);
    // (The map's objects within the draw distance from the object grid, in their order.)
    f.view.objectGrid_.find(eyeX_ - kDrawDistance - 1, eyeY_ - kDrawDistance - 1, eyeX_ + kDrawDistance + 1, eyeY_ + kDrawDistance + 1,
                            objectsNear_);
    for (const std::uint32_t index : objectsNear_) {
        const auto& o = f.view.objects_[index];
        if (!o.art || floorType(*o.art) || o.plate) {
            continue; // (in the floor)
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
        if (std::hypot(o.x - eyeX_, o.y - eyeY_) > kDrawDistance) {
            continue;
        }
        // What the model pack has a model for: that, from the map's copy (its live copy not
        // drawn); lit (a fireplace), its fire's flames.
        if (const ModelPack::Entry* model = still ? modelFor(*o.art) : nullptr) {
            const bool lit = (o.art->classes & oc::Light) && o.enabled;
            addModel(f, *model->mesh, o.x, o.y, model->yaw, model->mountZ, f.light, true, lit, o.extent);
            solidSpots_.push_back({o.x, o.y});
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
        const Rgb light = selfLit ? Rgb{255, 255, 255} : lightAt(o.x, o.y);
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
                const float height = kDoorPictured * (1 + wallRaise_);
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
                    if (t > kNear && t < pickDepth_ && u >= 0 && u <= 1 && z >= 0 && z <= height) {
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
        const std::int32_t shadow = o.art->hanging ? -1 : castShadow(f, *s, f.sprites.indexOf(*image), sx, sy, base);
        addBoard(*s, sx, sy, o.x, base, light, 255, o.art->hanging ? 8.0f : 0.0f, shadow);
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
            const ModelPack::Entry* model = modelFor(*a);
            if (!model && !solidType(*a)) {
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
            if (model) {
                addModel(f, *model->mesh, x, y, model->yaw, model->mountZ, f.light, true, (a->classes & oc::Light) != 0, netCode);
                solidSpots_.push_back({x, y}); // (its scene sprite not drawn too)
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
    for (const auto& e : f.extra) {
        if (!e.sprite) {
            continue; // (drawn otherwise)
        }
        if (e.sortY < e.lightY - MapView::kBelow / 2) {
            // Lying in the floor (drawn into its texture: a staff, a sword on the ground): hit on
            // a flat box over what's drawn of it, padded as an item's, if it's an item or usable.
            if (unseen(e) || (f.client && std::hypot(e.lightX - eyeX_, e.lightY - eyeY_) < 12)) {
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
        if (f.client && std::hypot(e.lightX - eyeX_, e.lightY - eyeY_) < 12) {
            continue; // ourselves (and what's drawn on us): we're the eye
        }
        if (std::ranges::any_of(solidSpots_, [&](const SDL_FPoint& p) {
                return std::abs(p.x - e.lightX) < 3 && std::abs(p.y - e.lightY) < 3;
            })) {
            continue; // the server's copy of a solid drawn as a box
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
        const std::int32_t shadow =
            picture >= 0 && !e.bloom && e.alpha == 255 ? castShadow(f, *e.sprite, picture, e.x + e.sprite->offsetX, sy, base) : -1;
        addBoard(*e.sprite, e.x + e.sprite->offsetX, sy, e.lightX, base, e.light ? *e.light : lightAt(e.lightX, e.lightY),
                 e.alpha, 0, shadow);
        if (boards_.size() > before && (!e.bloom || itemImage >= 0)) {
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
    if (!models_ || !modelsOn_) {
        return false;
    }
    auto it = heldOf_.find(&a);
    if (it == heldOf_.end()) {
        it = heldOf_.emplace(&a, models_->find("Held:" + a.name)).first;
    }
    if (!it->second) {
        return false;
    }
    const ModelPack::Mesh& mesh = *it->second->mesh;
    // The view's space: x right, y up, z ahead. The grip kDepth ahead, under (gripX, gripY).
    constexpr float kDepth = 40;
    const float cx = static_cast<float>(viewW_) / 2;
    const float cy = static_cast<float>(viewH_) / 2;
    const float gx = (gripX - cx) * kDepth / focal_;
    const float gy = -(gripY - cy) * kDepth / focal_;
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
            heldVerts_.push_back({{cx + focal_ * (x + gx) / vz, cy - focal_ * (y + gy) / vz},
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
        if (SDL_Texture* texture = models_->texture(f.renderer, p.texture)) {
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

SDL_FColor mix(SDL_FColor a, SDL_FColor b, float t)
{
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1};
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

void View3D::updateSky(const Frame& f, float dt)
{
    // Outdoors or in, eased (about a second across); the ride's old eye (sideEye_) its own, not kept.
    const float share = outdoorShare(f);
    const float target = share < 0 ? (skyOutdoor_ < 0 ? 1.0f : skyOutdoor_) : std::clamp((share - 0.3f) / 0.4f, 0.0f, 1.0f);
    const float kept = skyOutdoor_;
    if (skyOutdoor_ < 0 || dt <= 0) {
        skyOutdoor_ = target;
    } else {
        skyOutdoor_ += std::clamp(target - skyOutdoor_, -dt, dt);
    }
    const float outdoor = skyOutdoor_;
    if (sideEye_) {
        skyOutdoor_ = kept;
    }
    // The ambient's brightness takes the sky from night to day; its hue tints it (by half).
    const Rgb ambient = f.light ? f.light->ambient() : Rgb{255, 255, 255};
    const float bright = static_cast<float>(std::max({ambient[0], ambient[1], ambient[2]})) / 255.0f;
    const float day = std::clamp((bright - 0.1f) / 0.7f, 0.0f, 1.0f);
    float tint[3] = {1, 1, 1};
    if (bright > 0.01f) {
        for (int i = 0; i < 3; ++i) {
            tint[i] = 0.5f + 0.5f * static_cast<float>(ambient[static_cast<std::size_t>(i)]) / 255.0f / bright;
        }
    }
    const auto tinted = [&](SDL_FColor c, float by) {
        return SDL_FColor{c.r * (1 - by + by * tint[0]), c.g * (1 - by + by * tint[1]), c.b * (1 - by + by * tint[2]), 1};
    };
    const SDL_FColor outTop = tinted(mix({0.02f, 0.03f, 0.07f, 1}, {0.24f, 0.43f, 0.80f, 1}, day), 1);
    const SDL_FColor outHorizon = tinted(mix({0.07f, 0.09f, 0.14f, 1}, {0.64f, 0.73f, 0.85f, 1}, day), 1);
    const SDL_FColor rockTop = tinted({0.025f, 0.022f, 0.020f, 1}, 0.4f);
    const SDL_FColor rockHorizon = tinted({0.15f, 0.13f, 0.11f, 1}, 0.4f);
    skyTop_ = mix(rockTop, outTop, outdoor);
    skyHorizon_ = mix(rockHorizon, outHorizon, outdoor);
    if (depth_) {
        depth_->setFogColour(skyHorizon_);
    }
}

void View3D::addSky()
{
    // Bands across the whole view at a far depth, by their height there: the horizon's colour
    // below it (where the floor ends), easing to the top colour by 68 degrees up.
    constexpr float kSkyDepth = 3000;
    constexpr float kTopAngle = 68;
    const float halfWidth = kSkyDepth * (static_cast<float>(viewW_) / 2) / focal_ * 1.1f;
    const float bottom = std::min(-1.0f, -kSkyDepth * (static_cast<float>(viewH_) - horizon_) / focal_ - 10);
    std::array<std::pair<float, SDL_FColor>, 10> rows{};
    std::size_t n = 0;
    rows[n++] = {bottom, skyHorizon_};
    rows[n++] = {0.0f, skyHorizon_};
    for (const float degrees : {5.0f, 12.0f, 22.0f, 35.0f, 50.0f, 68.0f, 85.0f}) {
        const float t = std::clamp(degrees / kTopAngle, 0.0f, 1.0f);
        rows[n++] = {kSkyDepth * std::tan(degrees * std::numbers::pi_v<float> / 180), mix(skyHorizon_, skyTop_, t * t * (3 - 2 * t))};
    }
    Batch batch{nullptr, nullptr, static_cast<int>(tris_.size()), 0, 255, false, DepthPass::Kind::Sky};
    const auto corner = [&](float x, const std::pair<float, SDL_FColor>& row) {
        ClipVertex v;
        v.p = {x, kSkyDepth, row.first};
        v.u = 16.5f; // (view3d_particle's flat colour)
        v.v = 0.5f;
        v.c = row.second;
        return v;
    };
    for (std::size_t i = 0; i + 1 < n; ++i) {
        const ClipVertex quad[4] = {corner(-halfWidth, rows[i]), corner(halfWidth, rows[i]), corner(halfWidth, rows[i + 1]),
                                    corner(-halfWidth, rows[i + 1])};
        emit(batch, quad, 4);
    }
    items_.push_back({1e9f, false, static_cast<int>(batches_.size())});
    batches_.push_back(batch);
}

bool View3D::drawDepth(const Frame& f)
{
    // Camera space to clip space: across by the focal length; up sheared by the horizon (the
    // look up and down); depth into 0-1 between the near plane and far.
    constexpr float kFar = 4000;
    const float xs = focal_ / (static_cast<float>(viewW_) / 2);
    const float ya = 1 - 2 * horizon_ / static_cast<float>(viewH_);
    const float yb = 2 * focal_ / static_cast<float>(viewH_);
    const float za = kFar / (kFar - kNear);
    const float zb = -kNear * kFar / (kFar - kNear);
    gpuVerts_.resize(tris_.size());
    // Each vertex: clip x and y, depth mapped into 0-1, w the camera depth (for the perspective
    // divide), then its texture coordinates and colour.
    for (std::size_t i = 0; i < tris_.size(); ++i) {
        const ClipVertex& v = tris_[i];
        // (The fog colour's share: what the distance took from the colour, the eye's way.)
        gpuVerts_[i] = {v.p.x * xs, v.p.depth * ya + v.p.up * yb, v.p.depth * za + zb, v.p.depth, v.u, v.v,
                        1 - fog(std::hypot(v.p.x, v.p.depth)), v.c.r, v.c.g, v.c.b, v.c.a};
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
        gpuDraws_.push_back({b.texture, b.sprite, b.first, b.count, b.alpha < 255, b.linear, item.depth, b.kind});
        if (b.shadowImage >= 0) {
            if (const ShadowInfo& sh = shadowInfo(f, b.shadowImage); sh.any) {
                gpuDraws_.back().mask = depth_->mask(b.shadowImage, sh.width, sh.height, sh.mask);
            }
        }
    }
    SDL_Texture* scene = depth_->render(f.renderer, viewW_, viewH_, gpuVerts_, gpuDraws_);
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

void View3D::draw(const Frame& f)
{
    viewW_ = f.camera.viewWidth;
    viewH_ = f.camera.viewHeight;
    // A game's sight (Frame::sight): what the 2D view shows, its rectangle and its sight test.
    sight_ = f.client ? f.sight : nullptr;
    seenLeft_ = f.camera.left();
    seenTop_ = f.camera.top();
    seenRight_ = f.camera.right();
    seenBottom_ = f.camera.bottom();
    // The frame's time (capped at 0.1 s), for the viewer's flight.
    const std::uint64_t nowNs = SDL_GetTicksNS();
    const float dt = lastNs_ ? std::min(static_cast<float>(nowNs - lastNs_) / 1e9f, 0.1f) : 0.0f;
    lastNs_ = nowNs;
    frameDt_ = dt;
    if (!f.client) {
        // The map viewer: the arrows fly the eye about.
        const float forward = static_cast<float>((keyUp_ ? 1 : 0) - (keyDown_ ? 1 : 0));
        const float side = static_cast<float>((keyRight_ ? 1 : 0) - (keyLeft_ ? 1 : 0));
        f.camera.x += (std::cos(yaw_) * forward - std::sin(yaw_) * side) * kWalkSpeed * dt;
        f.camera.y += (std::sin(yaw_) * forward + std::cos(yaw_) * side) * kWalkSpeed * dt;
    }
    // The held weapon bobs by how far we moved (a jump of 50 or more is a teleport, not a walk).
    const float moved = std::hypot(f.camera.x - eyeX_, f.camera.y - eyeY_);
    if (moved < 50) {
        walkPhase_ += moved * 0.07f;
    }
    const float lastX = eyeX_;
    const float lastY = eyeY_;
    const float lastZ = eyeZ_;
    eyeX_ = f.camera.x;
    eyeY_ = f.camera.y;
    // Our eye at our height (an elevator, a pit) plus a jump's (the head's rise as its animation
    // draws it).
    const float selfZ = f.self ? f.self->z : 0.0f;
    eyeZ_ = std::max(kMinEye, kEyeHeight + selfZ + jumpLift(f));
    playerX_ = eyeX_;
    playerY_ = eyeY_;
    if (f.client) {
        if (const auto at = f.client->position()) {
            playerX_ = static_cast<float>(at->first);
            playerY_ = static_cast<float>(at->second);
        }
    }
    // A ride: a teleport with us well above the floor or below it the frame before (Ride).
    if (f.self && moved >= 50 && std::fabs(lastSelfZ_) >= kRideHeight) {
        startRide(f, lastX, lastY, lastZ, lastSelfZ_ > 0);
    }
    lastSelfZ_ = selfZ;
    if (ride_ && (f.time < ride_->start || f.time - ride_->start >= kRideFrames)) {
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
    if (depth_ && !modelsTried_ && !modelPath_.empty()) {
        modelsTried_ = true;
        models_ = ModelPack::open(modelPath_);
    }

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
    targetThing_ = pick_ && pickThing_;
    if (!targetThing_) {
        float t = 300;
        if (pick_) {
            t = std::hypot(pick_->x - eyeX_, pick_->y - eyeY_);
        } else if (const float tanPitch = std::tan(pitch_); tanPitch < -1e-3f) {
            t = std::min(eyeZ_ / -tanPitch, kDrawDistance);
        }
        pick_ = SDL_FPoint{playerX_ + cos_ * t, playerY_ + sin_ * t};
    }
    target_ = pick_;
    if (debugLog()) {
        static std::uint64_t lastLog = 0;
        if (SDL_GetTicks() - lastLog > 1000) {
            lastLog = SDL_GetTicks();
            SDL_Log("view3d: pick %s at %.0f,%.0f", targetThing_ ? "thing" : "ground", pick_->x, pick_->y);
            if (drawFrames_ > 0) {
                SDL_Log("view3d: draw %.2f ms a frame (%d frames); models %.3f ms a frame (%.1f a frame)", drawMs_ / drawFrames_,
                        drawFrames_, modelMs_ / drawFrames_, static_cast<double>(modelsDrawn_) / drawFrames_);
            }
            modelMs_ = 0;
            modelsDrawn_ = 0;
            drawMs_ = 0;
            drawFrames_ = 0;
        }
    }

    drawHeld(f);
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
    cos_ = std::cos(yaw_);
    sin_ = std::sin(yaw_);
    focal_ = static_cast<float>(viewW_) / 2 / std::tan(kHalfFov);
    centreX_ = static_cast<float>(viewW_) / 2;
    horizon_ = static_cast<float>(viewH_) / 2 + std::tan(pitch_) * focal_;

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

    drawFloorTexture(f);
    if (depth_) {
        updateSky(f, sideEye_ ? 0.0f : frameDt_);
        addSky();
    }
    addFloor(f);
    addWalls(f);
    addFacades(f); // (stood up along the walls' lines)
    addThings(f);
    drawShadows(f); // (into the floor texture, before the pass draws it)
    addedQuads_.clear();
    blendedQuads_.clear();
    if (depth_) {
        if (f.effects) {
            addEffects(f);
        }
        addRing(); // (with them: drawn over the world's floor, behind what stands in front of it)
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

    // The depth pass, else (no GPU pass, or it failed) the painter's fallback.
    if (!depth_ || !drawDepth(f)) {
        drawSorted(f);
    }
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
    const std::optional<Ring> ring = std::exchange(ring_, std::nullopt);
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
    eyeX_ = x;
    eyeY_ = y;
    eyeZ_ = z;
    sight_ = sight;
    ring_ = ring;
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
    // A strip of the floor texture a little way from the eye (not what we stand on: the
    // elevator's own ring), as wide as about a third of it.
    constexpr float kStripWidth = 0.3f;
    const float stripHeight = kStripWidth * band / w;
    const float u0 = 0.5f - kStripWidth / 2;
    const float u1 = 0.5f + kStripWidth / 2;
    const float vTop = 0.62f;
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
