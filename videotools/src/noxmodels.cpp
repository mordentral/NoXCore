// noxmodels: the 3D model pack's (noxsdl/src/view3d_models.hpp) heavy work for build_model_pack.py, which reads
// the models and writes the pack: pictures to BC7 with their smaller levels, and anything to zstd. Jobs on the standard
// input, a line each, tab-separated, done in parallel; a line "ok <n>" or "bad <n> <why>" for each as it's done.
//
//   T  <picture>  <out>  <longest side>  <flags>  <rdo lambda>
//        flags: o the picture is opaque (its alpha ignored), c its smaller levels keep as much of it over the alpha
//        cut-off as the full one has (leaves don't thin out far away), - neither; and for a picture kept in two, which
//        part of it, for the 3D view to put together (a picture of its own each, not BC7):
//          y  how bright it is, (red + twice green + blue) / 4: BC4
//          k  its colour, half as large: red - blue and green - (red + blue) / 2, each halved about 128: BC5
//          b  its first two channels (a normal picture's across and up): BC5
//          a  its third, half as large (the soft shade): BC4
//        (BC5 here: a level's first channel's BC4 blocks and the second's by turns, as the GPU has them.)
//   Z  <file>  <out>
//
// A picture's <out>: u32 width, height (of level 0, a multiple of 64: padded, the edge pixels repeated), u32 picture
// width, height (what of it is the picture), u32 levels, u32 groups; then each group u32 levels, u32 raw bytes, u32
// stored bytes and those (zstd): the levels' blocks back to back. Level 0 and level 1 are groups of their own, the rest
// the third, so a pack can be read without its largest levels. A file's: u32 raw bytes and the zstd.
#include "common/bc7_encode.hpp"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#include <zstd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;

struct Picture {
    Bytes rgba;
    int w = 0, h = 0;
};

constexpr float kCut = 0.5f; // the alpha the 3D view draws from

// Half the size (both sides even), each pixel its four's average: the colour weighted by alpha where any of them shows.
Picture half(const Picture& p)
{
    Picture out{Bytes(static_cast<std::size_t>(p.w / 2) * (p.h / 2) * 4), p.w / 2, p.h / 2};
    for (int y = 0; y < out.h; ++y) {
        const std::uint8_t* a = &p.rgba[static_cast<std::size_t>(2 * y) * p.w * 4];
        const std::uint8_t* b = a + static_cast<std::size_t>(p.w) * 4;
        std::uint8_t* o = &out.rgba[static_cast<std::size_t>(y) * out.w * 4];
        for (int x = 0; x < out.w; ++x, a += 8, b += 8, o += 4) {
            const unsigned alpha[4] = {a[3], a[7], b[3], b[7]};
            const unsigned sum = alpha[0] + alpha[1] + alpha[2] + alpha[3];
            for (int c = 0; c < 3; ++c) {
                o[c] = static_cast<std::uint8_t>(sum ? (a[c] * alpha[0] + a[c + 4] * alpha[1] + b[c] * alpha[2] + b[c + 4] * alpha[3] + sum / 2) / sum
                                                     : (a[c] + a[c + 4] + b[c] + b[c + 4] + 2u) / 4u);
            }
            o[3] = static_cast<std::uint8_t>((sum + 2) / 4);
        }
    }
    return out;
}

// The clear pixels given the colour of what's near them, so filtering at an edge doesn't darken it: each takes its
// colour from the smallest halving with something in it.
void bleed(Picture& p)
{
    if (p.w < 2 || p.h < 2 || p.w % 2 || p.h % 2) {
        return;
    }
    bool clear = false, solid = false;
    for (std::size_t i = 3; i < p.rgba.size(); i += 4) {
        (p.rgba[i] ? solid : clear) = true;
    }
    if (!clear || !solid) {
        return;
    }
    Picture small = half(p);
    bleed(small);
    for (int y = 0; y < p.h; ++y) {
        for (int x = 0; x < p.w; ++x) {
            std::uint8_t* o = &p.rgba[(static_cast<std::size_t>(y) * p.w + x) * 4];
            if (!o[3]) {
                std::memcpy(o, &small.rgba[(static_cast<std::size_t>(y / 2) * small.w + x / 2) * 4], 3);
            }
        }
    }
}

float coverage(const Picture& p, float scale)
{
    std::size_t n = 0;
    for (std::size_t i = 3; i < p.rgba.size(); i += 4) {
        n += static_cast<float>(p.rgba[i]) * scale >= kCut * 255 ? 1 : 0;
    }
    return static_cast<float>(n) / static_cast<float>(p.rgba.size() / 4);
}

// The level's alpha raised until as much of it is over the cut-off as `wanted`. Never lowered: a solid picture's
// would end right at the cut-off, and the encoding's noise make holes in it.
void keepCoverage(Picture& p, float wanted)
{
    if (coverage(p, 1) >= wanted) {
        return;
    }
    float lo = 1, hi = 8;
    for (int i = 0; i < 12; ++i) {
        const float mid = (lo + hi) / 2;
        (coverage(p, mid) < wanted ? lo : hi) = mid;
    }
    for (std::size_t i = 3; i < p.rgba.size(); i += 4) {
        p.rgba[i] = static_cast<std::uint8_t>(std::min(255.0f, static_cast<float>(p.rgba[i]) * hi));
    }
}

void put32(Bytes& out, std::uint32_t v)
{
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
}

Bytes zstd(const Bytes& raw)
{
    Bytes out(ZSTD_compressBound(raw.size()));
    const std::size_t n = ZSTD_compress(out.data(), out.size(), raw.data(), raw.size(), 19);
    if (ZSTD_isError(n)) {
        throw std::runtime_error(ZSTD_getErrorName(n));
    }
    out.resize(n);
    return out;
}

void save(const std::string& path, const Bytes& bytes)
{
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!f.flush()) {
        throw std::runtime_error("can't write " + path);
    }
}

// A level of a picture kept in two (the flags y, k, b and a above).
Bytes partLevel(const Picture& p, char part, float lambda)
{
    const std::size_t n = p.rgba.size() / 4;
    std::vector<std::uint8_t> one(n), two(n);
    for (std::size_t i = 0; i < n; ++i) {
        const int r = p.rgba[i * 4], g = p.rgba[i * 4 + 1], b = p.rgba[i * 4 + 2];
        const auto half8 = [](float v) { return static_cast<std::uint8_t>(std::clamp(v / 2 + 128.5f, 0.0f, 255.0f)); };
        one[i] = part == 'y' ? static_cast<std::uint8_t>((r + 2 * g + b + 2) / 4) : part == 'k' ? half8(static_cast<float>(r - b))
               : part == 'b' ? static_cast<std::uint8_t>(r) : static_cast<std::uint8_t>(b);
        two[i] = part == 'k' ? half8(static_cast<float>(g) - static_cast<float>(r + b) / 2) : static_cast<std::uint8_t>(g);
    }
    Bytes first = videotools::encodeBc4Level(one, p.w, p.h, lambda);
    if (part == 'y' || part == 'a') {
        return first;
    }
    const Bytes second = videotools::encodeBc4Level(two, p.w, p.h, lambda);
    Bytes out(first.size() * 2);
    for (std::size_t i = 0; i < first.size(); i += 8) {
        std::memcpy(&out[i * 2], &first[i], 8);
        std::memcpy(&out[i * 2 + 8], &second[i], 8);
    }
    return out;
}

void texture(const std::string& in, const std::string& path, int longest, const std::string& flags, float lambda)
{
    int w = 0, h = 0, channels = 0;
    stbi_uc* data = stbi_load(in.c_str(), &w, &h, &channels, 4);
    if (!data) {
        throw std::runtime_error("can't read " + in);
    }
    Picture p{Bytes(data, data + static_cast<std::size_t>(w) * h * 4), w, h};
    stbi_image_free(data);
    const bool opaque = flags.find('o') != std::string::npos;
    if (opaque) {
        for (std::size_t i = 3; i < p.rgba.size(); i += 4) {
            p.rgba[i] = 255;
        }
    }
    // Up to a multiple of 64, then halved until it's within the longest side.
    const int pw = (w + 63) / 64 * 64, ph = (h + 63) / 64 * 64;
    Picture full{Bytes(static_cast<std::size_t>(pw) * ph * 4), pw, ph};
    for (int y = 0; y < ph; ++y) {
        for (int x = 0; x < pw; ++x) {
            std::memcpy(&full.rgba[(static_cast<std::size_t>(y) * pw + x) * 4],
                        &p.rgba[(static_cast<std::size_t>(std::min(y, h - 1)) * w + std::min(x, w - 1)) * 4], 4);
        }
    }
    if (!opaque) {
        bleed(full);
    }
    const float wanted = flags.find('c') != std::string::npos ? coverage(full, 1) : -1;
    while (std::max(full.w, full.h) > longest) {
        full = half(full);
        w = (w + 1) / 2;
        h = (h + 1) / 2;
        if (wanted >= 0) {
            keepCoverage(full, wanted);
        }
    }
    const std::size_t which = flags.find_first_of("ykba");
    const char part = which == std::string::npos ? '\0' : flags[which];
    if (part == 'k' || part == 'a') {
        full = half(full);
    }
    const std::uint32_t width = static_cast<std::uint32_t>(full.w), height = static_cast<std::uint32_t>(full.h);
    std::vector<Bytes> levels;
    for (;;) {
        levels.push_back(part ? partLevel(full, part, lambda) : videotools::encodeBc7Level(full.rgba, full.w, full.h, lambda));
        // (Whole blocks at every level: what a GPU copies.)
        if (full.w / 2 < 4 || full.h / 2 < 4 || full.w / 2 % 4 || full.h / 2 % 4) {
            break;
        }
        full = half(full);
        if (wanted >= 0) {
            Picture kept = full;
            keepCoverage(kept, wanted);
            full = std::move(kept);
        }
    }
    Bytes out;
    put32(out, width);
    put32(out, height);
    put32(out, static_cast<std::uint32_t>(w));
    put32(out, static_cast<std::uint32_t>(h));
    put32(out, static_cast<std::uint32_t>(levels.size()));
    const std::size_t groups = std::min<std::size_t>(levels.size(), 3);
    put32(out, static_cast<std::uint32_t>(groups));
    for (std::size_t g = 0; g < groups; ++g) {
        const std::size_t end = g < 2 ? g + 1 : levels.size();
        Bytes raw;
        for (std::size_t l = g; l < end; ++l) {
            raw.insert(raw.end(), levels[l].begin(), levels[l].end());
        }
        const Bytes stored = zstd(raw);
        put32(out, static_cast<std::uint32_t>(end - g));
        put32(out, static_cast<std::uint32_t>(raw.size()));
        put32(out, static_cast<std::uint32_t>(stored.size()));
        out.insert(out.end(), stored.begin(), stored.end());
    }
    save(path, out);
}

void packed(const std::string& in, const std::string& path)
{
    std::ifstream f(in, std::ios::binary);
    if (!f) {
        throw std::runtime_error("can't read " + in);
    }
    const Bytes raw{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
    Bytes out;
    put32(out, static_cast<std::uint32_t>(raw.size()));
    const Bytes stored = zstd(raw);
    out.insert(out.end(), stored.begin(), stored.end());
    save(path, out);
}

} // namespace

int main(int argc, char** argv)
{
    std::vector<std::vector<std::string>> jobs;
    for (std::string line; std::getline(std::cin, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::vector<std::string> job(1);
        for (const char c : line) {
            if (c == '\t') {
                job.emplace_back();
            } else {
                job.back() += c;
            }
        }
        jobs.push_back(std::move(job));
    }
    const unsigned threads = argc > 1 ? static_cast<unsigned>(std::max(1, std::atoi(argv[1])))
                                      : std::max(1u, std::thread::hardware_concurrency() / 2);
    std::atomic<std::size_t> next{0};
    std::atomic<int> failed{0};
    std::mutex say;
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; ++t) {
        pool.emplace_back([&] {
            for (std::size_t i = next++; i < jobs.size(); i = next++) {
                std::string answer = "ok " + std::to_string(i);
                try {
                    const auto& j = jobs[i];
                    if (j[0] == "T" && j.size() == 6) {
                        texture(j[1], j[2], std::atoi(j[3].c_str()), j[4], std::strtof(j[5].c_str(), nullptr));
                    } else if (j[0] == "Z" && j.size() == 3) {
                        packed(j[1], j[2]);
                    } else {
                        throw std::runtime_error("not a job");
                    }
                } catch (const std::exception& e) {
                    answer = "bad " + std::to_string(i) + " " + e.what();
                    ++failed;
                }
                const std::lock_guard lock(say);
                std::puts(answer.c_str());
                std::fflush(stdout);
            }
        });
    }
    for (auto& t : pool) {
        t.join();
    }
    return failed ? 1 : 0;
}
