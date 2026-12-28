// A std::map by image number that remembers where it has the images asked for last. A frame asks for the
// same few hundred again and again, and each way down the tree is a dozen jumps through memory.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>

namespace noxsdl {

template <class T>
class ImageMap : private std::map<std::int32_t, T> {
    using Map = std::map<std::int32_t, T>;

public:
    using typename Map::iterator;
    using Map::at;
    using Map::begin;
    using Map::contains;
    using Map::end;
    using Map::find;
    using Map::size;
    using Map::try_emplace;

    ImageMap() = default;
    ImageMap(const ImageMap&) = delete; // (places_ points into this one)
    ImageMap& operator=(const ImageMap&) = delete;

    /// What it has for `index`, or null.
    T* look(std::int32_t index)
    {
        Place& p = placeOf(index);
        if (!p.at || p.index != index) {
            const auto it = Map::find(index);
            if (it == Map::end()) {
                return nullptr;
            }
            p = {index, &it->second};
        }
        return p.at;
    }

    // Nothing leaves it but by these, so what places_ points to is always there.
    iterator erase(iterator it)
    {
        forget(it->first);
        return Map::erase(it);
    }
    std::size_t erase(std::int32_t index)
    {
        forget(index);
        return Map::erase(index);
    }
    void clear()
    {
        places_ = {};
        Map::clear();
    }
    template <class Which>
    friend void erase_if(ImageMap& map, Which which)
    {
        for (auto it = map.begin(); it != map.end();) {
            it = which(*it) ? map.erase(it) : std::next(it);
        }
    }

private:
    struct Place {
        std::int32_t index = 0;
        T* at = nullptr;
    };
    Place& placeOf(std::int32_t index) { return places_[(static_cast<std::uint32_t>(index) * 2654435769u) >> 20]; }
    void forget(std::int32_t index)
    {
        if (Place& p = placeOf(index); p.index == index) {
            p = {};
        }
    }
    std::array<Place, 4096> places_{};
};

} // namespace noxsdl
