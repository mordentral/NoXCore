// (noxcpp) An item's whole name from its words (item_name.hpp).
#include "noxcore/strings/item_name.hpp"

#include "noxcore/strings/csf_fallback.hpp"
#include "noxcore/strings/l10n.hpp"

namespace nox::strings {

namespace {

/// Whether `word`'s text is the fallback's own for its label (its first text).
bool ownWord(const CsfFallback& f, const ItemWord& word)
{
    const auto it = f.entries.find(word.label);
    return it != f.entries.end() && !it->second.variants.empty() && it->second.variants.front().text == word.text;
}

} // namespace

std::u16string agreedAdjective(const StringTable* table, const ItemWord& adjective, const ItemWord& noun)
{
    const CsfFallback* f = table ? table->fallback() : nullptr;
    if (!f || f->genders.empty() || adjective.text.empty() || adjective.label.empty() || noun.label.empty()) {
        return adjective.text;
    }
    const auto g = f->genders.find(noun.label);
    if (g == f->genders.end() || g->second == Gender::Masculine) {
        return adjective.text;
    }
    const auto forms = f->forms.find(adjective.label);
    if (forms == f->forms.end() || !ownWord(*f, adjective) || !ownWord(*f, noun)) {
        return adjective.text;
    }
    return forms->second[static_cast<std::size_t>(g->second) - 1];
}

std::string itemName(const StringTable* table, const ItemNameWords& w)
{
    // English's order (Gui_Tooltip_GetDrawableText's default case): modifier slots 0 and 1 before
    // the item's own name, 2 after it, then 3 in its secondary wording, a space between each. The
    // order and the joins are the language's (l10n::formatParts), English's as the game's.
    return l10n::formatParts(NOX_TR("item.name.order", "[{quality} ][{material} ]{item}[ {enchant}][ {enchant2}]"),
                             {{"quality", toUtf8(agreedAdjective(table, w.quality, w.item))},
                              {"material", toUtf8(agreedAdjective(table, w.material, w.item))},
                              {"item", toUtf8(w.item.text)},
                              {"enchant", toUtf8(w.enchant.text)},
                              {"enchant2", toUtf8(w.enchant2.text)}});
}

} // namespace nox::strings
