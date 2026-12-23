// The browsable view of video.bag (noxcore/video/catalog.hpp), by videotools' names.
#pragma once

#include "noxcore/util/text.hpp"
#include "noxcore/video/catalog.hpp"

namespace videotools {

using nox::catalog::buildCatalog;
using nox::catalog::Catalog;
using nox::catalog::Category;
using nox::catalog::Entry;
using nox::catalog::Sequence;
using nox::catalog::Track;
using nox::catalog::TrackKind;
using nox::catalog::trackKindName;

/// Lower-case copy (ASCII).
using nox::util::lowered;

} // namespace videotools
