// The crypt-file CRC (see crc.hpp).
#include "noxcore/crypto/crc.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstring>

namespace nox::crypto {

namespace {

// Standard reflected CRC-32 table, built at compile time.
constexpr std::array<std::uint32_t, 256> makeTable()
{
    std::array<std::uint32_t, 256> t{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t c = i;
        for (int j = 0; j < 8; ++j) {
            c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
        }
        t[i] = c;
    }
    return t;
}

constexpr auto kTable = makeTable();

// For 16 bytes at once: [k][b] is what byte b comes to with k more bytes after it.
constexpr std::array<std::array<std::uint32_t, 256>, 16> makeFollowed()
{
    std::array<std::array<std::uint32_t, 256>, 16> t{};
    t[0] = kTable;
    for (std::size_t k = 1; k < t.size(); ++k) {
        for (std::size_t b = 0; b < 256; ++b) {
            t[k][b] = kTable[t[k - 1][b] & 0xFF] ^ (t[k - 1][b] >> 8);
        }
    }
    return t;
}

constexpr auto kFollowed = makeFollowed();

inline std::uint32_t loadLE(const std::uint8_t* p) noexcept
{
    if constexpr (std::endian::native == std::endian::little) {
        std::uint32_t v = 0;
        std::memcpy(&v, p, sizeof(v));
        return v;
    } else {
        return std::uint32_t{p[0]} | (std::uint32_t{p[1]} << 8) | (std::uint32_t{p[2]} << 16) | (std::uint32_t{p[3]} << 24);
    }
}

} // namespace

std::uint32_t updateCrc(std::uint32_t crc, std::span<const std::uint8_t> data) noexcept
{
    // (Whole packs go through here, not only a file's fields.)
    const std::uint8_t* p = data.data();
    std::size_t left = data.size();
    for (; left >= 16; p += 16, left -= 16) {
        const std::uint32_t a = loadLE(p) ^ crc;
        const std::uint32_t b = loadLE(p + 4);
        const std::uint32_t c = loadLE(p + 8);
        const std::uint32_t d = loadLE(p + 12);
        crc = kFollowed[15][a & 0xFF] ^ kFollowed[14][(a >> 8) & 0xFF] ^ kFollowed[13][(a >> 16) & 0xFF] ^ kFollowed[12][a >> 24] ^
              kFollowed[11][b & 0xFF] ^ kFollowed[10][(b >> 8) & 0xFF] ^ kFollowed[9][(b >> 16) & 0xFF] ^ kFollowed[8][b >> 24] ^
              kFollowed[7][c & 0xFF] ^ kFollowed[6][(c >> 8) & 0xFF] ^ kFollowed[5][(c >> 16) & 0xFF] ^ kFollowed[4][c >> 24] ^
              kFollowed[3][d & 0xFF] ^ kFollowed[2][(d >> 8) & 0xFF] ^ kFollowed[1][(d >> 16) & 0xFF] ^ kFollowed[0][d >> 24];
    }
    for (; left > 0; ++p, --left) {
        crc = kTable[(crc ^ *p) & 0xFF] ^ (crc >> 8);
    }
    // Inverted on every call, so each call boundary changes the result (see crc.hpp).
    return ~crc;
}

} // namespace nox::crypto
