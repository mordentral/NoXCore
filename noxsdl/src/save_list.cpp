#include "save_list.hpp"

#include "campaign_text.hpp"
#include "console.hpp"
#include "text_fit.hpp"

#include "noxcore/client/text_fields.hpp"
#include "noxcore/strings/string_table.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

namespace noxsdl::savelist {

namespace saves = nox::client::solo_saves;

namespace {

/// "12/22/25 22:00" in the small font, whatever its digits.
constexpr int kDatesWidth = 80;

/// Text measured as `list` draws its lines, and the room it has there: the list less 7 is where a
/// line wraps, with a little spare for the drawing's rounding at other sizes.
struct Measure {
    Measure(gui::Gui& gui, const gui::Window& list)
        : painter(nullptr, gui.resources(), 2.0f, 0.0f, 0.0f), large(list.largeFont), room(list.rect.w - 7 - 6)
    {
        painter.setLargeScale(list.largeScale);
    }
    int operator()(const std::string& text) { return painter.textWidth(text, large); }

    gui::Painter painter;
    bool large;
    int room;
};

} // namespace

std::string fit(gui::Gui& gui, const std::string& text, const gui::Window& list)
{
    Measure width(gui, list);
    return fitText(text, width.room, [&](const std::string& t) { return width(t); }, true);
}

std::string fitLine(gui::Gui& gui, const std::string& who, const std::string& rest, const gui::Window& list)
{
    Measure width(gui, list);
    const std::string after = " - " + rest;
    // (At least half the row for the name: the end of a rest longer than that goes too.)
    const int room = std::max(width.room - width(after), width.room / 2);
    return fit(gui, fitText(who, room, [&](const std::string& t) { return width(t); }, true) + after, list);
}

void setColumns(const Lists& lists)
{
    const int right = lists.names->rect.x + lists.names->rect.w;
    lists.dates->rect.w = kDatesWidth;
    lists.names->rect.x = lists.dates->rect.x + kDatesWidth;
    lists.names->rect.w = right - lists.names->rect.x;
    lists.dates->largeFont = false;
    lists.dates->textDrop = (gui::fontLine(*lists.names) - gui::fontLine(*lists.dates)) / 2;
}

void fill(gui::Gui& gui, const Lists& lists, const std::vector<saves::Slot>& slots, const std::string& campaign)
{
    setColumns(lists);
    for (gui::Window* l : {lists.whole, lists.dates, lists.names}) {
        l->lines.clear();
        l->selectedLine = -1;
    }
    // The class is named only where it tells saves apart.
    const auto firstSaved = std::ranges::find(slots, true, &saves::Slot::exists);
    const bool classes = std::any_of(firstSaved, slots.end(), [&](const saves::Slot& s) {
        return s.exists && s.info.characterClass != firstSaved->info.characterClass;
    });
    const std::array<std::uint16_t, 8> now = saves::localTime();
    const nox::gui::Color dateColor = paletteWindowColor(14);
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const saves::Slot& slot = slots[i];
        const nox::gui::Color c = paletteWindowColor(saves::lineColor(slot));
        lists.whole->lines.push_back({" ", c});
        if (!slot.exists) {
            lists.dates->lines.push_back({" ", c});
            lists.names->lines.push_back({i == 0 ? " " : fit(gui, gui.text("EmptySlot", "GUISave.c"), *lists.names), c});
            continue;
        }
        const int cls = static_cast<int>(slot.info.characterClass);
        const std::string name = nox::strings::toUtf8(slot.info.name);
        const std::string rest = slot.name == "AUTOSAVE" ? gui.text("AutoSaveLabel", "GUISave.c")
                                                         : campaignSavePlace(gui.text(std::string(saves::stageLabel(slot.info.questStage, cls))),
                                                                             slot.info.mapName, campaign);
        std::string line = fitLine(gui, name, rest, *lists.names);
        if (classes) {
            const std::string whole = nox::client::fields::fill(gui.text("the", "GUISave.c"),
                                                                {name, gui.text("nox.str:" + std::string(saves::className(cls)))},
                                                                nox::client::fields::kStringsKept) +
                                      " - " + rest;
            if (fit(gui, whole, *lists.names) == whole) { // (no room for it: the name alone)
                line = whole;
            }
        }
        // (The dates all in a saved game's colour: small, the auto save's can't be read on the selection.)
        lists.dates->lines.push_back({fit(gui, saves::whenText(slot.info.time, now), *lists.dates), dateColor});
        lists.names->lines.push_back({std::move(line), c});
    }
    lists.whole->selectedLine = lists.dates->selectedLine = lists.names->selectedLine = saves::latest(slots);
}

} // namespace noxsdl::savelist
