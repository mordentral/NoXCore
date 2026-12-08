// (noxcpp) Watching a replay: replay_view.hpp.
#include "replay_view.hpp"

#include "app.hpp"
#include "replay_list.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/strings/l10n.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <system_error>

namespace noxsdl {

namespace fs = std::filesystem;
namespace replay = nox::client::replay;

namespace {

constexpr std::uint32_t kStepMs = 5'000;
constexpr std::uint32_t kLongStepMs = 30'000;
constexpr std::uint64_t kNoteMs = 2'000;
constexpr std::uint64_t kHelpMs = 8'000; ///< the keys' line shown this long at the start (and while paused)

/// "x0.25", "x2".
std::string speedText(double speed)
{
    char out[16];
    std::snprintf(out, sizeof(out), speed < 1 ? "x%.2g" : "x%.0f", speed);
    return out;
}

} // namespace

ReplayView::ReplayView(std::shared_ptr<replay::Playback> playback_, fs::path file_)
    : playback(std::move(playback_))
    , file(std::move(file_))
{
    clock->lengthMs = playback->lengthMs();
}

ReplayView::~ReplayView()
{
    if (!tempDir_.empty()) {
        std::error_code ec;
        fs::remove_all(tempDir_, ec);
    }
}

std::optional<fs::path> ReplayView::mapFile(std::string_view stem)
{
    if (const auto it = written_.find(std::string(stem)); it != written_.end()) {
        return it->second;
    }
    const replay::EmbeddedFile* f = nullptr;
    for (const auto& e : playback->loaded().files) {
        if (e.kind == replay::EmbeddedKind::Map && e.name == stem) {
            f = &e;
            break;
        }
    }
    if (!f) {
        return std::nullopt;
    }
    try {
        if (tempDir_.empty()) {
            tempDir_ = fs::temp_directory_path() / ("noxcore-replay-" + std::to_string(SDL_GetTicksNS()));
        }
        const fs::path path = tempDir_ / f->name / (f->name + ".map");
        fs::create_directories(path.parent_path());
        nox::writeFileBytes(path, f->bytes);
        written_[std::string(stem)] = path;
        return path;
    } catch (const std::exception& ex) {
        SDL_Log("replay: the embedded map %s couldn't be written: %s", f->name.c_str(), ex.what());
        return std::nullopt;
    }
}

std::optional<std::vector<std::uint8_t>> ReplayView::gameData(std::uint8_t kind, std::uint32_t crc) const
{
    if (const auto* f = playback->loaded().find(replay::EmbeddedKind::GameData, "", crc, kind)) {
        return f->bytes;
    }
    return std::nullopt;
}

void ReplayView::note(std::string text)
{
    note_ = std::move(text);
    noteUntil_ = SDL_GetTicks() + kNoteMs;
}

void ReplayView::camera(App& app)
{
    if (!app.live) {
        return;
    }
    if (freeCamera) {
        app.camera.x = camX;
        app.camera.y = camY;
        return;
    }
    if (follow) {
        const auto& ds = app.live->client().world().drawables();
        if (const auto it = ds.find(*follow); it != ds.end()) {
            const auto p = app.interpolator.position(it->first, it->second);
            app.camera.x = std::round(p.x * app.camera.zoom) / app.camera.zoom;
            app.camera.y = std::round(p.y * app.camera.zoom) / app.camera.zoom;
        }
    }
    camX = app.camera.x;
    camY = app.camera.y;
}

void ReplayView::seekBy(App& app, std::int64_t deltaMs)
{
    seekReplay(app, clock->clampTo(static_cast<std::int64_t>(clock->now()) + deltaMs));
}

bool ReplayView::handleEvent(App& app, const SDL_Event& e)
{
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN: {
        const bool shift = (e.key.mod & SDL_KMOD_SHIFT) != 0;
        const float pan = 64 / app.camera.zoom;
        switch (e.key.key) {
        case SDLK_ESCAPE:
            if (!e.key.repeat && app.live) {
                app.live->quit(); // (the session done: back to the Replays screen)
            }
            return true;
        case SDLK_SPACE:
            if (!e.key.repeat) {
                const bool atEnd = clock->paused && clock->now() >= clock->lengthMs;
                clock->togglePause();
                if (atEnd) {
                    seekReplay(app, 0);
                    clock->paused = false;
                }
            }
            return true;
        case SDLK_LEFT:
            seekBy(app, -static_cast<std::int64_t>(shift ? kLongStepMs : kStepMs));
            return true;
        case SDLK_RIGHT:
            seekBy(app, shift ? kLongStepMs : kStepMs);
            return true;
        case SDLK_HOME:
            seekReplay(app, 0);
            return true;
        case SDLK_END:
            seekReplay(app, clock->lengthMs);
            return true;
        case SDLK_LEFTBRACKET:
        case SDLK_MINUS:
        case SDLK_KP_MINUS:
            clock->slower();
            note(nox::l10n::format(NOX_TR("replay.speed", "Speed {speed}"), {{"speed", speedText(clock->speed())}}));
            return true;
        case SDLK_RIGHTBRACKET:
        case SDLK_EQUALS:
        case SDLK_KP_PLUS:
            clock->faster();
            note(nox::l10n::format(NOX_TR("replay.speed", "Speed {speed}"), {{"speed", speedText(clock->speed())}}));
            return true;
        case SDLK_C:
            if (!e.key.repeat) {
                chatHidden = !chatHidden;
                note(chatHidden ? NOX_TR("replay.chat_hidden", "Chat hidden") : NOX_TR("replay.chat_shown", "Chat shown"));
            }
            return true;
        case SDLK_H:
            if (!e.key.repeat) {
                app.renderGui = !app.renderGui;
            }
            return true;
        case SDLK_B:
            if (!e.key.repeat) {
                barShown = !barShown;
            }
            return true;
        case SDLK_F:
            if (!e.key.repeat) {
                freeCamera = !freeCamera;
                note(freeCamera ? NOX_TR("replay.free_camera", "Free camera: W A S D or the right button to move")
                                : NOX_TR("replay.follow_camera", "Camera on the player"));
            }
            return true;
        case SDLK_TAB: {
            if (e.key.repeat || !app.live) {
                return true;
            }
            // The next player in net code order whose drawable we have; after the last, ours.
            const auto& client = app.live->client();
            const auto& players = client.world().players();
            std::optional<std::uint16_t> next;
            for (const auto& [nc, p] : players) {
                if (nc == client.netCode() || !client.world().drawables().contains(nc)) {
                    continue;
                }
                if (!follow || nc > *follow) {
                    next = nc;
                    break;
                }
            }
            follow = next;
            freeCamera = false;
            const auto* p = follow ? client.world().player(*follow) : nullptr;
            note(p ? nox::l10n::format(NOX_TR("replay.following", "Following {name}"), {{"name", p->name}})
                   : NOX_TR("replay.follow_camera", "Camera on the player"));
            return true;
        }
        case SDLK_W:
        case SDLK_A:
        case SDLK_S:
        case SDLK_D:
            if (freeCamera) {
                camX += e.key.key == SDLK_A ? -pan : e.key.key == SDLK_D ? pan : 0;
                camY += e.key.key == SDLK_W ? -pan : e.key.key == SDLK_S ? pan : 0;
            }
            return true;
        default:
            return true; // (the game's keys do nothing here)
        }
    }
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_MOUSE_WHEEL:
        return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (e.button.button == SDL_BUTTON_LEFT && barShown && e.button.x >= track_.x - 4 && e.button.x <= track_.x + track_.w + 4 &&
            e.button.y >= track_.y - 6 && e.button.y <= track_.y + track_.h + 6 && track_.w > 0) {
            const float f = std::clamp((e.button.x - track_.x) / track_.w, 0.0f, 1.0f);
            seekReplay(app, clock->clampTo(static_cast<std::int64_t>(f * static_cast<float>(clock->lengthMs))));
        } else if (e.button.button == SDL_BUTTON_RIGHT) {
            dragging_ = true;
            dragX_ = e.button.x;
            dragY_ = e.button.y;
            if (!freeCamera) {
                freeCamera = true;
                note(NOX_TR("replay.free_camera", "Free camera: W A S D or the right button to move"));
            }
        }
        return true;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e.button.button == SDL_BUTTON_RIGHT) {
            dragging_ = false;
        }
        return true;
    case SDL_EVENT_MOUSE_MOTION:
        if (dragging_ && freeCamera) {
            camX -= (e.motion.x - dragX_) / app.camera.zoom;
            camY -= (e.motion.y - dragY_) / app.camera.zoom;
            dragX_ = e.motion.x;
            dragY_ = e.motion.y;
        }
        return false; // (the pointer still moves)
    default:
        return false;
    }
}

void ReplayView::handlePad(App& app, const pad::PadEdge& edge)
{
    if (edge.down && padLeaves(edge.button) && app.live) {
        app.live->quit(); // (as Escape: back to the Replays screen)
    }
}

void ReplayView::draw(App& app)
{
    if (!app.font) {
        return;
    }
    int w = 0, h = 0;
    SDL_GetCurrentRenderOutputSize(app.renderer, &w, &h);
    const float s = Hud::scale(w, h);
    const int size = static_cast<int>(std::lround(12 * s));
    const float line = app.font->lineHeight(size);
    const std::uint64_t now = SDL_GetTicks();
    if (!note_.empty() && now < noteUntil_) {
        // A line in the middle, a third of the way down.
        const float tw = app.font->measure(note_, size);
        const float x = (static_cast<float>(w) - tw) / 2;
        const float y = static_cast<float>(h) / 3;
        SDL_SetRenderDrawBlendMode(app.renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(app.renderer, 0, 0, 0, 150);
        const SDL_FRect r{x - 8 * s, y - 3 * s, tw + 16 * s, line + 6 * s};
        SDL_RenderFillRect(app.renderer, &r);
        app.font->draw(note_, x, y, size, {255, 220, 110, 255});
    }
    if (!barShown) {
        track_ = {};
        return;
    }
    // Across the top: the track, then the time, speed and what's switched; the keys under it at the
    // start and while paused.
    const bool help = clock->paused || clock->now() < kHelpMs;
    const float pad = 6 * s;
    const float barH = pad + 5 * s + pad + line + (help ? line : 0) + pad;
    SDL_SetRenderDrawBlendMode(app.renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(app.renderer, 0, 0, 0, 165);
    const SDL_FRect bar{0, 0, static_cast<float>(w), barH};
    barHeight_ = barH;
    SDL_RenderFillRect(app.renderer, &bar);
    track_ = {12 * s, pad, static_cast<float>(w) - 24 * s, 5 * s};
    SDL_SetRenderDrawColor(app.renderer, 70, 60, 45, 255);
    SDL_RenderFillRect(app.renderer, &track_);
    const float f = clock->lengthMs ? static_cast<float>(clock->ms / clock->lengthMs) : 0.0f;
    SDL_SetRenderDrawColor(app.renderer, 240, 180, 42, 255);
    const SDL_FRect done{track_.x, track_.y, track_.w * std::clamp(f, 0.0f, 1.0f), track_.h};
    SDL_RenderFillRect(app.renderer, &done);
    const SDL_FRect knob{track_.x + done.w - 2 * s, track_.y - 2 * s, 4 * s, track_.h + 4 * s};
    SDL_SetRenderDrawColor(app.renderer, 255, 230, 150, 255);
    SDL_RenderFillRect(app.renderer, &knob);

    const float ty = track_.y + track_.h + pad;
    std::string left = clock->paused ? NOX_TR("replay.paused", "Paused") : NOX_TR("replay.playing", "Playing");
    left += "  " + replay_list::lengthText(clock->now()) + " / " + replay_list::lengthText(clock->lengthMs);
    left += "  " + speedText(clock->speed());
    if (clock->muted() && !clock->paused) {
        left += " " + NOX_TR("replay.muted", "(no sound)");
    }
    if (chatHidden) {
        left += "  -  " + NOX_TR("replay.chat_hidden", "Chat hidden");
    }
    if (freeCamera) {
        left += "  -  " + NOX_TR("replay.free_camera_short", "Free camera");
    } else if (follow && app.live) {
        if (const auto* p = app.live->client().world().player(*follow)) {
            left += "  -  " + nox::l10n::format(NOX_TR("replay.following", "Following {name}"), {{"name", p->name}});
        }
    }
    app.font->draw(left, track_.x, ty, size, {240, 180, 42, 255});
    const std::string right = nox::l10n::format(NOX_TR("replay.title", "Replay: {player} on {map}"),
                                                {{"player", header().player}, {"map", app.live ? app.live->client().mapName() : header().map}});
    const float rw = app.font->measure(right, size);
    if (track_.x + app.font->measure(left, size) + 20 * s < track_.x + track_.w - rw) {
        app.font->draw(right, track_.x + track_.w - rw, ty, size, {200, 190, 170, 255});
    }
    if (help) {
        // (with a pad in use, how it leaves too: Start's name as the pad prints it)
        const std::string padLeave = app.pads.connected() && app.pads.padInUse()
                                         ? pad::labelWords(app.pads.label(pad::PadButton::Start, app.padConfig.settings.prompts))
                                         : std::string();
        app.font->draw(keysLine(padLeave), track_.x, ty + line, size, {170, 160, 140, 255});
    }
}

} // namespace noxsdl
