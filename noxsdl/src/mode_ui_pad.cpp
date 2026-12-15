// (noxcpp) The game controller on a script mode UI's windows (mode_ui_pad.hpp).
#include "mode_ui_pad.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace noxsdl::modeui {

namespace ms = nox::modes::script;
using pad::NavBox;
using pad::PadButton;

PadPress padPressOf(PadButton b)
{
    switch (b) {
    case PadButton::South: return PadPress::Accept;
    case PadButton::West: return PadPress::Right;
    case PadButton::North: return PadPress::Move;
    case PadButton::East: return PadPress::Back;
    case PadButton::LeftShoulder: return PadPress::PreviousWindow;
    case PadButton::RightShoulder: return PadPress::NextWindow;
    default: return PadPress::None;
    }
}

const ms::UiWindow* PadWindows::windowOf(const ms::ScriptUiClient& ui, std::uint32_t opened)
{
    if (opened == 0) {
        return nullptr;
    }
    for (const ms::UiWindow& w : ui.windows()) {
        if (w.opened == opened) {
            return &w;
        }
    }
    return nullptr;
}

bool PadWindows::hasSpots(std::uint32_t window) const
{
    return std::ranges::any_of(spots_, [window](const PadSpotAt& s) { return s.window == window; });
}

void PadWindows::gather(const ms::ScriptUiClient& ui, bool padInUse)
{
    if (ui.runs() != runs_) {
        reset(); // (another run of the UI: its windows' numbers start again)
        runs_ = ui.runs();
    }
    lost_ = false; // (a close the last frame() didn't see: the pad had gone from the windows)
    const auto& windows = ui.windows();
    std::uint32_t newest = seen_;
    for (const ms::UiWindow& w : windows) {
        if (w.opened > seen_) {
            if (padInUse && !w.atStart && !w.hud && !w.clickThrough) {
                wants_.push_back(w.opened);
            }
            newest = std::max(newest, w.opened);
        }
    }
    seen_ = newest;
    // The closed windows forgotten (the pad on one: to another with spots, else back to play).
    const auto closed = [&ui](std::uint32_t opened) { return windowOf(ui, opened) == nullptr; };
    std::erase_if(wants_, closed);
    std::erase_if(memory_, [&](const auto& m) { return closed(m.first); });
    if (drag_ && closed(drag_->window)) {
        drag_.reset(); // (its window gone: nothing to tell)
    }
    if (window_ != 0 && closed(window_)) {
        window_ = 0;
        at_.reset();
        pending_.reset();
        lost_ = true;
    }
    spots_.clear();
    pendingDrawn_ = pending_.has_value(); // (drawn since ui.padStep moved them: the UI's frame ran)
    if (!padInUse) {
        return;
    }
    for (const ms::UiWindow& w : windows) {
        if (w.padSpots.empty() || w.clickThrough || (w.hud && !ui.hudShown())) {
            continue;
        }
        const float wx = static_cast<float>(w.x);
        const float wy = static_cast<float>(w.y);
        for (const ms::UiPadSpot& s : w.padSpots) {
            spots_.push_back({w.opened, NavBox{wx + s.box.x, wy + s.box.y, s.box.w, s.box.h}, NavBox{s.box.x, s.box.y, s.box.w, s.box.h}, s.start});
        }
    }
}

void PadWindows::enter(std::uint32_t window)
{
    at_.reset();
    const auto nearest = [&](float x, float y) {
        const PadSpotAt* best = nullptr;
        float bestD = std::numeric_limits<float>::max();
        for (const PadSpotAt& s : spots_) {
            if (s.window != window) {
                continue;
            }
            const float dx = s.local.cx() - x;
            const float dy = s.local.cy() - y;
            const float d = dx * dx + dy * dy;
            if (d < bestD) {
                best = &s;
                bestD = d;
            }
        }
        return best;
    };
    for (const auto& [w, box] : memory_) {
        if (w == window) {
            if (const PadSpotAt* s = nearest(box.cx(), box.cy())) {
                at_ = *s;
                return;
            }
        }
    }
    for (const PadSpotAt& s : spots_) {
        if (s.window == window && s.start) {
            at_ = s;
            return;
        }
    }
    if (const PadSpotAt* s = nearest(0, 0)) {
        at_ = *s;
    }
}

void PadWindows::settle()
{
    if (!at_ || at_->window != window_) {
        enter(window_);
        return;
    }
    const PadSpotAt* best = nullptr;
    float bestD = std::numeric_limits<float>::max();
    for (const PadSpotAt& s : spots_) {
        if (s.window != window_) {
            continue;
        }
        if (s.local == at_->local) {
            at_ = s; // (its box in the 640 x 480 this frame: the window may have moved)
            return;
        }
        const float dx = s.local.cx() - at_->local.cx();
        const float dy = s.local.cy() - at_->local.cy();
        const float d = dx * dx + dy * dy;
        if (d < bestD) {
            best = &s;
            bestD = d;
        }
    }
    if (best) {
        at_ = *best; // (gone: a page turned, a list scrolled; the nearest)
    }
    // (none this frame: kept, the window may draw them again)
}

void PadWindows::remember()
{
    if (window_ == 0 || !at_) {
        return;
    }
    // (last the one left most recently: the order a closed window's pad goes back by)
    std::erase_if(memory_, [this](const auto& m) { return m.first == window_; });
    memory_.emplace_back(window_, at_->local);
}

std::uint32_t PadWindows::fallback(const ms::ScriptUiClient& ui) const
{
    for (auto it = memory_.rbegin(); it != memory_.rend(); ++it) {
        if (it->first != window_ && hasSpots(it->first)) {
            return it->first; // (the one left most recently)
        }
    }
    for (const bool framedOnly : {true, false}) {
        std::uint32_t pick = 0;
        for (const PadSpotAt& s : spots_) {
            if (s.window > pick) {
                const ms::UiWindow* w = windowOf(ui, s.window);
                if (w && (!framedOnly || !w->hud)) {
                    pick = s.window;
                }
            }
        }
        if (pick != 0) {
            return pick;
        }
    }
    return 0;
}

bool PadWindows::frame(ms::ScriptUiClient& ui, bool free)
{
    const bool lost = std::exchange(lost_, false);
    if (!free) {
        return false;
    }
    // The newest window waiting that has spots now takes the pad.
    for (auto it = wants_.rbegin(); it != wants_.rend(); ++it) {
        if (hasSpots(*it)) {
            const std::uint32_t w = *it;
            if (window_ != 0 && window_ != w) {
                leave(ui);
            }
            wants_.clear();
            remember();
            window_ = w;
            enter(w);
            break;
        }
    }
    // The window it was on closed: to the one it last left, else the newest with spots.
    if (window_ == 0 && lost) {
        if (const std::uint32_t w = fallback(ui)) {
            window_ = w;
            enter(w);
        }
    }
    if (window_ == 0) {
        return false;
    }
    if (pending_) {
        if (!pendingDrawn_) {
            return true; // (the spots not drawn since the move: the selection kept where it went)
        }
        const pad::NavDir dir = *pending_;
        pending_.reset();
        if (at_ && at_->window == window_) {
            if (const ms::UiWindow* w = windowOf(ui, window_)) {
                // (the box where the spot went, maybe out of view now: the step from there)
                at_->box.x = static_cast<float>(w->x) + at_->local.x;
                at_->box.y = static_cast<float>(w->y) + at_->local.y;
            }
            if (pick(ui, dir)) {
                return true;
            }
        }
    }
    settle();
    return true;
}

std::optional<NavBox> PadWindows::selected() const
{
    if (window_ == 0 || !at_) {
        return std::nullopt;
    }
    return at_->box;
}

std::optional<PadWindows::Target> PadWindows::target(ms::ScriptUiClient& ui) const
{
    const ms::UiWindow* w = windowOf(ui, window_);
    if (!w) {
        return std::nullopt;
    }
    Target t{w->id, static_cast<float>(w->w) / 2, static_cast<float>(w->h) / 2};
    if (at_ && at_->window == window_) {
        t.x = at_->local.cx();
        t.y = at_->local.cy();
    }
    ui.setMouse(std::pair{static_cast<float>(w->x) + t.x, static_cast<float>(w->y) + t.y});
    return t;
}

namespace {

const char* wayOf(pad::NavDir dir)
{
    switch (dir) {
    case pad::NavDir::Up: return "up";
    case pad::NavDir::Down: return "down";
    case pad::NavDir::Left: return "left";
    case pad::NavDir::Right: return "right";
    }
    return "up";
}

} // namespace

bool PadWindows::step(ms::ScriptUiClient& ui, pad::NavDir dir)
{
    if (window_ == 0 || !at_) {
        return false;
    }
    if (pending_) {
        return false; // (the last step waits for the spots after the move)
    }
    if (!drag_ && at_->window == window_) {
        // The UI asked first: it may move what the window shows (a drag's moves are its own).
        const ms::UiWindow* w = windowOf(ui, window_);
        if (const auto moved = w ? ui.padStep(w->id, wayOf(dir), at_->local.cx(), at_->local.cy()) : std::nullopt) {
            at_->local.x += moved->first;
            at_->local.y += moved->second;
            at_->box.x += moved->first;
            at_->box.y += moved->second;
            pending_ = dir;
            pendingDrawn_ = false;
            return true;
        }
    }
    return pick(ui, dir);
}

bool PadWindows::pick(ms::ScriptUiClient& ui, pad::NavDir dir)
{
    boxes_.clear();
    picks_.clear();
    for (std::size_t i = 0; i < spots_.size(); ++i) {
        if (spots_[i].window == window_) {
            boxes_.push_back(spots_[i].box);
            picks_.push_back(i);
        }
    }
    const auto k = pad::navPick(boxes_, at_->box, dir);
    if (!k) {
        return false;
    }
    at_ = spots_[picks_[*k]];
    if (drag_) {
        if (const auto t = target(ui)) {
            drag_->atX = t->x;
            drag_->atY = t->y;
            const std::string id = drag_->id;
            ui.drag(id, ms::UiDrag::Move, t->x, t->y, 1);
        }
    }
    return true;
}

bool PadWindows::press(ms::ScriptUiClient& ui, PadPress p)
{
    if (window_ == 0) {
        return false;
    }
    switch (p) {
    case PadPress::None: break;
    case PadPress::Accept:
    case PadPress::Right: {
        if (drag_) {
            if (p == PadPress::Accept) {
                endDrag(ui, true);
            }
            return true;
        }
        const auto t = target(ui);
        if (!t) {
            break;
        }
        const int button = p == PadPress::Accept ? 1 : 2;
        ui.click(t->id, t->x, t->y, button);
        if (ui.api() >= 3) {
            ui.mouseUp(t->id, t->x, t->y, button); // (its release, as the mouse's)
        }
        return true;
    }
    case PadPress::Move: {
        if (drag_) {
            endDrag(ui, true);
            return true;
        }
        const auto t = ui.api() >= 3 ? target(ui) : std::nullopt;
        if (t && ui.drag(t->id, ms::UiDrag::Start, t->x, t->y, 1)) {
            drag_ = Drag{window_, t->id, t->x, t->y, t->x, t->y};
        }
        return true;
    }
    case PadPress::Back: {
        if (drag_) {
            endDrag(ui, false); // (put back: its end where it started)
            return true;
        }
        const auto t = target(ui);
        if (t && ui.api() >= 2 && ui.key(t->id, "escape")) {
            return true; // (the UI's: its window closed or not, as it chose)
        }
        leave(ui);
        return false;
    }
    case PadPress::PreviousWindow:
    case PadPress::NextWindow: {
        if (drag_) {
            return true;
        }
        // The windows with spots, in their order.
        order_.clear();
        for (const PadSpotAt& s : spots_) {
            if (std::ranges::find(order_, s.window) == order_.end()) {
                order_.push_back(s.window);
            }
        }
        if (order_.empty()) {
            return true;
        }
        const auto here = std::ranges::find(order_, window_);
        std::size_t i = here == order_.end() ? 0 : static_cast<std::size_t>(here - order_.begin());
        const std::size_t n = order_.size();
        i = p == PadPress::NextWindow ? (i + 1) % n : (i + n - 1) % n;
        if (order_[i] != window_) {
            remember();
            pending_.reset();
            window_ = order_[i];
            enter(window_);
        }
        return true;
    }
    }
    return window_ != 0;
}

void PadWindows::endDrag(ms::ScriptUiClient& ui, bool here)
{
    if (!drag_) {
        return;
    }
    const Drag d = std::move(*drag_);
    drag_.reset();
    float x = d.fromX, y = d.fromY;
    if (here) {
        if (const auto t = target(ui)) {
            x = t->x;
            y = t->y;
        } else {
            x = d.atX;
            y = d.atY;
        }
    }
    ui.drag(d.id, ms::UiDrag::End, x, y, 1);
    if (here && ui.api() >= 3 && windowOf(ui, d.window)) {
        ui.mouseUp(d.id, x, y, 1);
    }
}

void PadWindows::wheel(ms::ScriptUiClient& ui, int steps)
{
    if (window_ == 0 || steps == 0 || ui.api() < 3) {
        return;
    }
    if (const auto t = target(ui)) {
        ui.wheel(t->id, t->x, t->y, steps);
    }
}

bool PadWindows::toggle(ms::ScriptUiClient& ui)
{
    if (window_ != 0) {
        leave(ui);
        return false;
    }
    lost_ = false;
    const std::uint32_t pick = fallback(ui);
    if (pick == 0) {
        return false;
    }
    wants_.clear();
    window_ = pick;
    enter(pick);
    return true;
}

void PadWindows::leave(ms::ScriptUiClient& ui)
{
    if (drag_) {
        const Drag d = std::move(*drag_);
        drag_.reset();
        ui.drag(d.id, ms::UiDrag::End, d.atX, d.atY, 1); // (where it last was; no mouseUp)
    }
    remember();
    window_ = 0;
    at_.reset();
    wants_.clear();
    pending_.reset();
    lost_ = false;
}

void PadWindows::reset()
{
    runs_ = 0;
    seen_ = 0;
    wants_.clear();
    spots_.clear();
    window_ = 0;
    at_.reset();
    memory_.clear();
    drag_.reset();
    lost_ = false;
    pending_.reset();
    pendingDrawn_ = false;
}

} // namespace noxsdl::modeui
