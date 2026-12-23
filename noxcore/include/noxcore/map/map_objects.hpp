#pragma once

#include "noxcore/map/map_file.hpp"
#include "noxcore/map/objects.hpp"
#include "noxcore/map/sections.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace nox::map {

/// A map's objects as its two sections hold them, read together.
struct MapObjects {
    std::map<std::uint16_t, std::string> names; ///< each record's tocId's thing name
    std::vector<ObjectRecord> records;
    std::vector<ObjectXfer> xfers; ///< the records' data, one each
    std::vector<ObjectTree> tops;  ///< those lying on the map, with what they carry
};

/// Throws FormatError for a map whose objects can't be read.
inline MapObjects decodeObjects(const MapFile& map)
{
    MapObjects out;
    for (auto& e : decodeSection<ObjectTOC>(map).entries) {
        out.names[e.id] = std::move(e.name);
    }
    out.records = std::move(decodeSection<ObjectData>(map).records);
    out.xfers.reserve(out.records.size());
    for (const auto& r : out.records) {
        out.xfers.push_back(ObjectXfer::parse(r.data));
    }
    out.tops = buildObjectTree(out.xfers);
    return out;
}

} // namespace nox::map
