// The stone bridges over lava. The map is flat there: who crosses one walks straight on, and only the picture has its road go
// up and over. From above that looks right as it is. In first person they're put on the model's road, up at the place
// where the 2D view shows them on it: as far down the map as it's high there.
#pragma once

#include <optional>
#include <string_view>

namespace noxsdl::bridges {

/// A piece's part of the road, along its model's X.
enum class Slope : unsigned char { Up, Top, Down };
/// By a thing's name: the pieces the road is a part of; none for the rest.
std::optional<Slope> slopeOf(std::string_view name);

/// Such a piece where its model stands: X along (cos, sin) on the map, the road to its left.
struct Deck {
    float x = 0, y = 0;
    float cos = 1, sin = 0;
    Slope slope = Slope::Top;

    /// How high the road is that the 2D view shows at a place on the map (0: this piece's isn't there).
    float under(float px, float py) const;
};

} // namespace noxsdl::bridges
