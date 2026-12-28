// The identify page's first line, how worn the item is: a solo game says its durability and its
// most in numbers, a network game in words. And its armour value.

#pragma once

namespace noxsdl {

struct IdentifyDurability {
    const char* id = nullptr; ///< the line's string
    bool numbers = false;     ///< whether it takes the two numbers
    int health = 0;
    int most = 0;
};

/// `health` of `most` (0: nothing wears it), `material` the material's DurabilityMultiplierEffect (1 without
/// one): a solo game's numbers are times it, chopped.
inline IdentifyDurability identifyDurability(int health, int most, bool solo, float material)
{
    if (most == 0) {
        return {"GuiInv.c:IdentifyDurabilityIndestructable"};
    }
    if (solo) {
        return {"GuiInv.c:IdentifyDurability", true, static_cast<int>(static_cast<float>(health) * material),
                static_cast<int>(static_cast<float>(most) * material)};
    }
    return {health == most         ? "GuiInv.c:IdentifyDurabilityNoDamage"
            : health >= most * 0.5 ? "GuiInv.c:IdentifyDurabilitySlight"
            : health < most * 0.25 ? "GuiInv.c:IdentifyDurabilitySevere"
                                   : "GuiInv.c:IdentifyDurabilityModerate"};
}

/// An armour value (the part of a blow it takes, 0-1) times its material's ArmorMultiplierEffect as it's shown: in
/// thousandths, half of one added and the rest cut off.
inline int armorPoints(float value, float material = 1.0f)
{
    return static_cast<int>(static_cast<double>(material) * static_cast<double>(value) * 1000.0 + 0.5);
}

} // namespace noxsdl
