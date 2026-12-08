// (noxcpp) A weapon's or armour's whole name from its words, as the client's tooltip
// (noxsdl item_names.cpp) and the server's messages (server::Items::fullName) both word it: the
// quality's and the material's words, the item's own name, the enchantments' words, in the
// language's order (l10n item.name.order: English's "[{quality} ][{material} ]{item}[ {enchant}][
// {enchant2}]"), the two adjectives agreeing with the noun where the language's csf fallback says how
// (csf_fallback.hpp: csf_<code>.txt's genders and forms; Russian's "Прочная Кольчуга").
//
// Agreement only between NoX Core's own words: an adjective and a noun whose texts in use are the
// csf fallback's for their labels (always so under the Replace rule, an English install in
// Russian). A real Russian install's csf (the Fill rule) keeps its own words exactly as they are:
// they may be worded otherwise, and no forms are known for them. A noun the file gives no gender
// (a mod's item) is masculine: the words as the csf has them.
#pragma once

#include "noxcore/strings/string_table.hpp"

#include <string>
#include <string_view>

namespace nox::strings {

/// One word of a name: its csf label ("modifier.db:ArmorQuality2Desc"; "" none) and the text in use
/// for it, as the caller's own lookup gives it ("" adds nothing).
struct ItemWord {
    std::string_view label;
    std::u16string text;
};

struct ItemNameWords {
    ItemWord quality;  ///< modifier slot 0 (effectiveness), an adjective
    ItemWord material; ///< modifier slot 1, an adjective
    ItemWord item;     ///< the EquipDef's DESC, the noun
    ItemWord enchant;  ///< slot 2's word
    ItemWord enchant2; ///< slot 3's SECONDARYDESC word
};

/// `adjective`'s text agreeing with `noun` under `table`'s fallback forms (above); its text as it
/// is when there's nothing to agree (no table, fallback or forms, a masculine noun, or a word
/// that isn't NoX Core's own).
std::u16string agreedAdjective(const StringTable* table, const ItemWord& adjective, const ItemWord& noun);

/// The whole name (UTF-8): the adjectives agreed, the words in the language's order.
std::string itemName(const StringTable* table, const ItemNameWords& words);

} // namespace nox::strings
