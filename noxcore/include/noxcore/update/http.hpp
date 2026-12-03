// (noxcpp) A plain HTTP(S) GET for the updater (update/update.hpp): WinHTTP on Windows; elsewhere
// libcurl, loaded when it's first needed (none on the system: every get fails, said in its error).
// User-Agent "NoXCore"; nothing sent but the request itself.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <span>
#include <string>

namespace nox::update::http {

struct Options {
    int connectTimeoutMs = 3000; ///< finding the host and connecting
    int stallTimeoutMs = 5000;   ///< no data for this long ends the get
    int totalTimeoutMs = 0;      ///< the whole get at most (0: no limit)
    std::uint64_t maxBytes = 0;  ///< a body longer than this ends the get (0: no limit)
    const std::atomic<bool>* cancel = nullptr; ///< set: the get ends as soon as it can
};

struct Result {
    bool ok = false;
    int status = 0;          ///< the HTTP status (0: no answer)
    std::uint64_t total = 0; ///< the body's announced length (0: not said)
    std::string error;       ///< why not ok
};

/// Each piece of the body, with the announced length (0: not said); false stops the get.
using Sink = std::function<bool(std::span<const std::uint8_t> data, std::uint64_t total)>;

/// GET `url` (update::urlAllowed's: https, or http to this computer); ok only for a 200 whose
/// whole body reached `sink`.
Result get(const std::string& url, const Options& options, const Sink& sink);

/// Whether a get can be made at all here (libcurl found, off Windows; always on Windows).
bool available();

} // namespace nox::update::http
