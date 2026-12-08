// (noxcpp) The input method's composition (ime.hpp).
#include "ime.hpp"

#include "text_wrap.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

bool ImeComposition::handle(const SDL_Event& event)
{
    if (event.type == SDL_EVENT_TEXT_INPUT) {
        clear();
        return false;
    }
    if (event.type != SDL_EVENT_TEXT_EDITING) {
        return false;
    }
    text_ = event.edit.text ? event.edit.text : "";
    cursor_ = event.edit.start < 0 ? 0 : event.edit.start;
    return true;
}

void ImeComposition::clear()
{
    text_.clear();
    cursor_ = 0;
}

std::string_view ImeComposition::beforeCursor() const
{
    std::size_t pos = 0;
    for (int i = 0; i < cursor_ && pos < text_.size(); ++i) {
        nextCodepoint(text_, pos);
    }
    return std::string_view(text_).substr(0, pos);
}

void ImeComposition::place(SDL_Renderer* renderer, const SDL_FRect& caret)
{
    SDL_Window* window = renderer ? SDL_GetRenderWindow(renderer) : nullptr;
    if (!window || !SDL_TextInputActive(window)) {
        return;
    }
    // Output pixels to the window's coordinates (they differ on a high-DPI display).
    int ww = 0, wh = 0, ow = 0, oh = 0;
    SDL_GetWindowSize(window, &ww, &wh);
    if (!SDL_GetCurrentRenderOutputSize(renderer, &ow, &oh) || ow <= 0 || oh <= 0) {
        return;
    }
    const float sx = static_cast<float>(ww) / static_cast<float>(ow);
    const float sy = static_cast<float>(wh) / static_cast<float>(oh);
    const SDL_Rect r{static_cast<int>(std::lround(caret.x * sx)), static_cast<int>(std::lround(caret.y * sy)),
                     std::max(1, static_cast<int>(std::lround(caret.w * sx))), std::max(1, static_cast<int>(std::lround(caret.h * sy)))};
    if (r.x == placed_.x && r.y == placed_.y && r.w == placed_.w && r.h == placed_.h) {
        return;
    }
    placed_ = r;
    SDL_SetTextInputArea(window, &r, 0);
}

} // namespace noxsdl
