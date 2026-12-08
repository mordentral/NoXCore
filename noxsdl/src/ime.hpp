// (noxcpp) An input method's text being composed (Chinese pinyin, Japanese kana, Korean jamo
// typed through the system's IME): SDL's SDL_EVENT_TEXT_EDITING, which whoever has the typing (an
// entry field, the console) draws at its caret, underlined, until SDL_EVENT_TEXT_INPUT brings the
// finished text; and the IME's candidate window placed at that caret (SDL_SetTextInputArea),
// told again only when the caret moves. While something is being composed the IME has the keys
// it uses (Enter, Backspace, Escape): the field ignores them.
#pragma once

#include <SDL3/SDL.h>

#include <string>
#include <string_view>

namespace noxsdl {

class ImeComposition {
public:
    /// SDL_EVENT_TEXT_EDITING: the text being composed (empty: none now); SDL_EVENT_TEXT_INPUT:
    /// done. Returns whether the event was a TEXT_EDITING one.
    bool handle(const SDL_Event& event);
    void clear();
    bool composing() const { return !text_.empty(); }
    /// The text being composed (UTF-8) and the IME's cursor in it (its first `cursor` code points
    /// before it).
    const std::string& text() const { return text_; }
    std::string_view beforeCursor() const;

    /// Tells the IME where the caret is: `caret` in the renderer's output pixels (the window's
    /// coordinates worked out from them). Only when it changed.
    void place(SDL_Renderer* renderer, const SDL_FRect& caret);

private:
    std::string text_;
    int cursor_ = 0;
    SDL_Rect placed_{-1, -1, 0, 0};
};

} // namespace noxsdl
