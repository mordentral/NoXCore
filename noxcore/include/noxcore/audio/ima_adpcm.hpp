// IMA ADPCM's two tables and its step, shared by the sound decoder (pcm.cpp) and the VQA movies' sound (vqa.cpp).
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace nox::audio {

/// The step index's change by the 4-bit code (the sign bit aside: both halves alike).
inline constexpr std::array<int, 16> kImaIndexStep{-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

/// The 89 step sizes.
inline constexpr std::array<std::int32_t, 89> kImaSteps{
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
    130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
    544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
    2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
    9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};

/// One 4-bit code: `sample` and `index` moved on by it (step / 8, and step / 4, / 2 and the step
/// for bits 0 to 2, bit 3 its sign; kept to 16 bits, the index to 0-88), and the sample.
template <class Index>
std::int16_t imaStep(unsigned nibble, std::int32_t& sample, Index& index)
{
    const std::int32_t step = kImaSteps[std::min<std::size_t>(static_cast<std::size_t>(index), 88)];
    std::int32_t delta = step >> 3;
    delta += (nibble & 1) ? step >> 2 : 0;
    delta += (nibble & 2) ? step >> 1 : 0;
    delta += (nibble & 4) ? step : 0;
    sample = std::clamp((nibble & 8) ? sample - delta : sample + delta, -0x8000, 0x7FFF);
    index = static_cast<Index>(std::clamp(static_cast<int>(index) + kImaIndexStep[nibble & 7], 0, 88));
    return static_cast<std::int16_t>(sample);
}

} // namespace nox::audio
