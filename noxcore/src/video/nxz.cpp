// Based on OpenNox libs nxz (MIT licence, Copyright (c) 2022 NoX World), checked against GAME.EXE; see
// THIRD_PARTY_NOTICES.txt.
#include "noxcore/video/nxz.hpp"

#include "noxcore/io/byte_reader.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace nox::video {

namespace {

// Symbols: 0x00-0xFF literal bytes, 0x100-0x107 match lengths 4-11, 0x108-0x10F longer
// lengths (kLengths), then kRebuild and kEnd.
constexpr int kSymbols = 0x112;
constexpr std::uint16_t kRebuild = 0x110;
constexpr std::uint16_t kEnd = 0x111;
constexpr std::size_t kWindow = 0x10000;

struct BitsOffset {
    int bits;
    int offset;
};

// Initial code classes: 4-bit class -> index range.
constexpr BitsOffset kInitialClasses[16] = {
    {2, 0x00}, {3, 0x04}, {3, 0x0C}, {4, 0x14}, {4, 0x24}, {4, 0x34}, {4, 0x44}, {4, 0x54},
    {4, 0x64}, {4, 0x74}, {4, 0x84}, {4, 0x94}, {4, 0xA4}, {5, 0xB4}, {5, 0xD4}, {5, 0xF4},
};

// Long match lengths for symbols 0x108..0x10F.
constexpr BitsOffset kLengths[8] = {
    {1, 0x008}, {2, 0x00A}, {3, 0x00E}, {4, 0x016}, {5, 0x026}, {6, 0x046}, {7, 0x086}, {8, 0x106},
};

// Distance classes: 3-bit class, then bits + 9 more bits; offset in units of 512.
constexpr BitsOffset kDistances[8] = {
    {0, 0x00}, {0, 0x01}, {1, 0x02}, {2, 0x04}, {3, 0x08}, {4, 0x10}, {5, 0x20}, {6, 0x40},
};

/// A rebuild's model step, the decoder's and the encoder's alike: the symbols sorted by frequency
/// (descending count, then descending index) and the counts halved.
void resortSymbols(std::array<std::int16_t, kSymbols>& counts, std::array<std::uint16_t, kSymbols>& symbols)
{
    // By one byte of the counts at a time, the low one first, what's equal in it kept in order: so from
    // the last index down. (The counts are signed; the key's the smaller the higher the count.)
    const auto key = [&](std::uint16_t symbol) { return static_cast<std::uint16_t>(counts[symbol]) ^ 0x7FFFu; };
    std::array<std::uint16_t, kSymbols> order;
    for (int i = 0; i < kSymbols; ++i) {
        order[i] = static_cast<std::uint16_t>(kSymbols - 1 - i);
    }
    for (const int shift : {0, 8}) {
        std::array<std::uint16_t, 256> place{};
        for (const std::uint16_t symbol : order) {
            ++place[key(symbol) >> shift & 0xFF];
        }
        std::uint16_t before = 0;
        for (auto& p : place) {
            before = static_cast<std::uint16_t>(before + std::exchange(p, before));
        }
        for (const std::uint16_t symbol : order) {
            symbols[place[key(symbol) >> shift & 0xFF]++] = symbol;
        }
        order = symbols;
    }
    for (auto& count : counts) {
        count = static_cast<std::int16_t>(count >> 1);
    }
}

// Initial symbol order: the 16 short lengths, then 0, ' ', '0', 0xFF, then the rest.
constexpr std::array<std::uint16_t, kSymbols> makeInitialSymbols()
{
    std::array<std::uint16_t, kSymbols> s{};
    int pos = 0;
    for (int i = 0; i < 16; ++i) {
        s[pos++] = static_cast<std::uint16_t>(0x100 + i);
    }
    for (std::uint16_t v : {std::uint16_t{0x00}, std::uint16_t{0x20}, std::uint16_t{0x30}, std::uint16_t{0xFF}}) {
        s[pos++] = v;
    }
    for (int v = 1; v <= 0x111; ++v) {
        if (v == 0x20 || v == 0x30 || v == 0xFF || (v >= 0x100 && v < 0x110)) {
            continue;
        }
        s[pos++] = static_cast<std::uint16_t>(v);
    }
    return s;
}

/// The input's bits, MSB first, up to 63 of them ready at a time.
struct Bits {
    const std::uint8_t* next; // the first byte not in `ready` yet
    const std::uint8_t* end;
    std::uint64_t ready = 0; // from its top bit down (under `count` there may be the next byte's already)
    int count = 0;

    /// At least 56 ready, or all there are.
    void fill()
    {
        if (end - next >= 8) {
            ready |= load(next) >> count;
            next += (63 - count) >> 3;
            count |= 56;
            return;
        }
        for (; count < 56 && next != end; count += 8) {
            ready |= std::uint64_t{*next++} << (56 - count);
        }
    }

    /// The next n (0 to 32) of those ready.
    std::uint32_t take(int n)
    {
        if (n > count) {
            ended();
        }
        const std::uint64_t v = ready >> 1 >> (63 - n);
        ready <<= n;
        count -= n;
        return static_cast<std::uint32_t>(v);
    }

    [[noreturn]] static void ended() { throw FormatError("nxz: compressed data ended early"); }

    static std::uint64_t load(const std::uint8_t* p)
    {
        std::uint64_t v = 0;
        std::memcpy(&v, p, sizeof(v));
        if constexpr (std::endian::native == std::endian::little) {
#ifdef _MSC_VER
            v = _byteswap_uint64(v);
#else
            v = __builtin_bswap64(v);
#endif
        }
        return v;
    }
};

// The decoder: each symbol is a 4-bit class, then that class's bits give an index into
// symbols_, which is kept sorted by how often each symbol has been seen (rebuilt on kRebuild).
class Decoder {
public:
    Decoder(std::span<const std::uint8_t> in, std::size_t size)
        : in_{in.data(), in.data() + in.size()}
        , size_(size)
    {
        // (Room for what the input can plausibly hold, not for whatever size the caller
        // read from the data: a .nxz map's u32 or a bag index's says gigabytes in a few bytes.
        // More grows as it's decoded.)
        out_.resize(std::min<std::size_t>(size, in.size() * 16 + 65536) + kSpare);
        std::copy(std::begin(kInitialClasses), std::end(kInitialClasses), classes_.begin());
    }

    std::vector<std::uint8_t> run()
    {
        // (All in variables of its own: a byte written through `out` might be any member's.)
        Bits in = in_;
        std::uint8_t* out = out_.data();
        std::size_t room = out_.size() - kSpare;
        std::size_t at = 0;
        while (at < size_) {
            if (at >= room) {
                out_.resize(std::min(size_, room * 2) + kSpare);
                out = out_.data();
                room = out_.size() - kSpare;
            }
            // Decode one symbol: class, then its index within the class's range. What's ready is enough
            // for the longest: 4 + 24 bits, then a match's 8 + 3 + 15.
            in.fill();
            const BitsOffset cls = classes_[in.ready >> 60];
            const std::uint32_t index = (in.take(4 + cls.bits) & ((1u << cls.bits) - 1)) + cls.offset;
            if (index >= kSymbols) {
                throw FormatError("nxz: invalid symbol index");
            }
            const std::uint16_t sym = symbols_[index];
            counts_[sym] = static_cast<std::int16_t>(counts_[sym] + 1);

            if (sym < 0x100) {
                out[at++] = static_cast<std::uint8_t>(sym);
            } else if (sym == kRebuild) {
                in = rebuild(in);
            } else if (sym == kEnd) {
                // End of a chunk, not of the data: the decoder's caller (the .nxz reader and
                // the like) calls again while input remains, with the model and window kept and the
                // bit accumulator cleared, so the next chunk
                // starts at the next unconsumed byte.
                in.next -= in.count / 8;
                in.ready = 0;
                in.count = 0;
                if (in.next == in.end) {
                    break;
                }
            } else {
                // Lengths start at 4: 0x100-0x107 add 0-7; 0x108-0x10F add kLengths' offset plus extra bits.
                std::size_t length = 4;
                if (sym < 0x108) {
                    length += sym - 0x100;
                } else {
                    const BitsOffset l = kLengths[sym - 0x108];
                    length += l.offset + in.take(l.bits);
                }
                // Distance: a 3-bit class, then (class bits + 9) bits added to the class's offset * 512.
                const BitsOffset d = kDistances[in.take(3)];
                const std::size_t distance = in.take(d.bits + 9) + d.offset * std::size_t{0x200};
                if (at + length > size_) {
                    throw FormatError("nxz: match runs past the expected size");
                }
                copyMatch(out, at, distance, length);
                at += length;
            }
        }
        if (at != size_) {
            throw FormatError("nxz: data ended before the expected size");
        }
        out_.resize(size_);
        return std::move(out_);
    }

private:
    /// Re-sorts symbols by frequency (descending count, then index), halves the counts and
    /// reads new code classes as cumulative unary bit counts.
    Bits rebuild(Bits in)
    {
        resortSymbols(counts_, symbols_);
        int width = 0;
        std::uint32_t offset = 0;
        // Each class's width is the previous one's plus the number of 0 bits before the next 1.
        for (auto& cls : classes_) {
            for (;; ++width) {
                if (in.count == 0) {
                    in.fill();
                }
                if (in.take(1) != 0) {
                    break;
                }
            }
            if (width > 24) {
                cls = {0, kSymbols}; // (no data has one so wide: an invalid index)
                continue;
            }
            cls = {width, static_cast<int>(offset)};
            offset += 1u << width;
        }
        return in;
    }

    /// `length` bytes at `at` as they are `distance` back: over themselves too, so a short one repeats
    /// as in the game. What's further back than the start is the game's empty window: zeros; and
    /// distance 0 is its byte about to be written over, a whole window back.
    static void copyMatch(std::uint8_t* out, std::size_t at, std::size_t distance, std::size_t length)
    {
        if (distance == 0) {
            distance = kWindow;
        }
        const std::size_t end = at + length;
        while (at < distance && at < end) {
            out[at++] = 0;
        }
        if (distance >= 16) {
            for (; at < end; at += 16) { // (a little past the end: kSpare)
                std::memcpy(out + at, out + at - distance, 16);
            }
        } else {
            for (; at < end; ++at) {
                out[at] = out[at - distance];
            }
        }
    }

    // Room past the end for the longest match and what copyMatch writes over.
    static constexpr std::size_t kSpare = 544;

    Bits in_;
    std::size_t size_;
    std::vector<std::uint8_t> out_;

    std::array<std::uint16_t, kSymbols> symbols_ = makeInitialSymbols();
    std::array<std::int16_t, kSymbols> counts_{};
    std::array<BitsOffset, 16> classes_{};
};

} // namespace

// The encoder keeps the decoder's model (symbols_, counts_, classes_) and performs the same
// updates, so the two stay in step by construction. Its free choices are when to emit a rebuild
// (here: on a doubling schedule up to every 4096 symbols, so the code adapts early and the
// s16 counts stay far from overflow) and the 16 class widths a rebuild announces (here: the
// non-decreasing widths minimising the expected bits for the current counts, by a small DP).
// Matches come from a hash-chain search and are taken only when their exact bit cost under the
// current classes beats the literals they replace.
namespace {

constexpr std::size_t kMaxMatch = 4 + 0x106 + 0xFF; // 521: symbol 0x10F's farthest reach

class Encoder {
public:
    explicit Encoder(std::span<const std::uint8_t> in)
        : in_(in)
    {
        std::copy(std::begin(kInitialClasses), std::end(kInitialClasses), classes_.begin());
        refreshLookups();
        head_.assign(std::size_t{1} << kHashBits, -1);
        prev_.assign(in_.size(), -1);
    }

    // Greedy: at each position take the best match if it costs no more bits than its literals.
    std::vector<std::uint8_t> run()
    {
        std::size_t pos = 0;
        while (pos < in_.size()) {
            std::size_t len = 0;
            std::uint32_t dist = 0;
            findMatch(pos, len, dist);
            if (len >= 4 && matchCost(len, dist) <= literalsCost(pos, len)) {
                emitMatch(len, dist);
                // Matched positions go into the hash chains too (all but the last 3 bytes, which can't hash 4).
                for (std::size_t i = 0; i < len && pos + i + 4 <= in_.size(); ++i) {
                    insert(pos + i);
                }
                pos += len;
            } else {
                emitSymbol(in_[pos]);
                if (pos + 4 <= in_.size()) {
                    insert(pos);
                }
                ++pos;
            }
            if (sinceRebuild_ >= rebuildAt_) {
                rebuild();
            }
        }
        emitSymbol(kEnd);
        // Flush the last partial byte, padded with zero bits.
        if (pending_ > 0) {
            out_.push_back(static_cast<std::uint8_t>(acc_ << (8 - pending_)));
            pending_ = 0;
        }
        return std::move(out_);
    }

private:
    // --- bit writer (MSB-first, as the decoder reads) ---

    void putBits(std::uint32_t v, int n)
    {
        if (n == 0) {
            return;
        }
        acc_ = (acc_ << n) | (v & ((1u << n) - 1));
        pending_ += n;
        while (pending_ >= 8) {
            out_.push_back(static_cast<std::uint8_t>(acc_ >> (pending_ - 8)));
            pending_ -= 8;
        }
    }

    // --- model, in step with the decoder ---

    /// The symbol's class and index under the current table, then its count up one.
    void emitSymbol(std::uint16_t sym)
    {
        const std::uint16_t index = indexOf_[sym];
        const std::uint8_t c = classOfIndex_[index];
        putBits(c, 4);
        putBits(static_cast<std::uint32_t>(index) - static_cast<std::uint32_t>(classes_[c].offset), classes_[c].bits);
        counts_[sym] = static_cast<std::int16_t>(counts_[sym] + 1);
        ++sinceRebuild_;
    }

    int symbolCost(std::uint16_t sym) const { return 4 + classes_[classOfIndex_[indexOf_[sym]]].bits; }

    /// Mirrors Decoder::rebuild: kRebuild through the old classes, the same sort and halving,
    /// then the widths this encoder chose, as cumulative unary.
    void rebuild()
    {
        emitSymbol(kRebuild);
        resortSymbols(counts_, symbols_);
        const std::array<int, 16> widths = chooseWidths();
        int width = 0;
        int offset = 0;
        for (int c = 0; c < 16; ++c) {
            putBits(0, widths[c] - width);
            putBits(1, 1);
            width = widths[c];
            classes_[c] = {width, offset};
            offset += 1 << width;
        }
        refreshLookups();
        sinceRebuild_ = 0;
        rebuildAt_ = std::min(rebuildAt_ * 2, 4096);
    }

    /// Non-decreasing class widths covering every index, minimising sum(count x (4 + width))
    /// for the counts as just halved and ordered: f(c, covered, width) by exhaustion, widths
    /// at most kMaxWidth (one class of 2^9 already covers all 274 indexes).
    static constexpr int kMaxWidth = 9;
    std::array<int, 16> chooseWidths() const
    {
        std::array<std::int32_t, kSymbols + 1> prefix{};
        for (int i = 0; i < kSymbols; ++i) {
            prefix[i + 1] = prefix[i] + counts_[symbols_[i]];
        }
        const auto rangeCount = [&](int from, int to) {
            return prefix[std::clamp(to, 0, kSymbols)] - prefix[std::clamp(from, 0, kSymbols)];
        };
        // best[c][w]: classes c..15 all of width >= w, from coverage kSymbols (clamped); filled
        // for every starting offset by walking offsets backwards would be large, but coverage
        // only matters clamped to kSymbols, and each width choice fixes the offsets, so search
        // states are (class, clamped offset, width). Memoised over a dense cube.
        constexpr int kOffsets = kSymbols + 1; // clamped
        static constexpr std::int64_t kInf = std::numeric_limits<std::int64_t>::max() / 2;
        std::vector<std::int64_t> best(std::size_t{17} * kOffsets * (kMaxWidth + 1), -1);
        std::vector<std::int8_t> pick(best.size(), -1);
        const auto at = [&](int c, int off, int w) -> std::size_t {
            return (static_cast<std::size_t>(c) * kOffsets + static_cast<std::size_t>(off)) * (kMaxWidth + 1) +
                   static_cast<std::size_t>(w);
        };
        const auto solve = [&](auto&& self, int c, int off, int w) -> std::int64_t {
            if (c == 16) {
                return off >= kSymbols ? 0 : kInf;
            }
            std::int64_t& memo = best[at(c, off, w)];
            if (memo >= 0) {
                return memo;
            }
            memo = kInf;
            for (int pw = w; pw <= kMaxWidth; ++pw) {
                const int next = std::min(off + (1 << pw), kSymbols);
                const std::int64_t cost = static_cast<std::int64_t>(4 + pw) * rangeCount(off, next);
                const std::int64_t rest = self(self, c + 1, next, pw);
                if (rest < kInf && cost + rest < memo) {
                    memo = cost + rest;
                    pick[at(c, off, w)] = static_cast<std::int8_t>(pw);
                }
            }
            return memo;
        };
        solve(solve, 0, 0, 0);
        std::array<int, 16> widths{};
        int off = 0;
        int w = 0;
        for (int c = 0; c < 16; ++c) {
            w = pick[at(c, off, w)];
            widths[c] = w;
            off = std::min(off + (1 << w), kSymbols);
        }
        return widths;
    }

    /// indexOf_ and classOfIndex_ anew from symbols_ and classes_.
    void refreshLookups()
    {
        for (int i = 0; i < kSymbols; ++i) {
            indexOf_[symbols_[i]] = static_cast<std::uint16_t>(i);
        }
        for (int c = 0; c < 16; ++c) {
            const int from = classes_[c].offset;
            const int to = std::min(from + (1 << classes_[c].bits), kSymbols);
            for (int i = from; i < to; ++i) {
                classOfIndex_[i] = static_cast<std::uint8_t>(c);
            }
        }
    }

    // --- matches ---

    static constexpr int kHashBits = 15;
    static constexpr int kMaxChain = 64;

    std::uint32_t hashAt(std::size_t pos) const
    {
        std::uint32_t v;
        std::memcpy(&v, in_.data() + pos, 4);
        return (v * 0x9E3779B1u) >> (32 - kHashBits);
    }

    void insert(std::size_t pos)
    {
        const std::uint32_t h = hashAt(pos);
        prev_[pos] = head_[h];
        head_[h] = static_cast<std::int32_t>(pos);
    }

    // Longest earlier match for in_[pos..] within 64 KiB, looking at most kMaxChain candidates.
    void findMatch(std::size_t pos, std::size_t& bestLen, std::uint32_t& bestDist) const
    {
        bestLen = 0;
        if (pos + 4 > in_.size()) {
            return;
        }
        const std::size_t most = std::min(kMaxMatch, in_.size() - pos);
        std::int32_t cand = head_[hashAt(pos)];
        for (int depth = 0; depth < kMaxChain && cand >= 0; ++depth, cand = prev_[static_cast<std::size_t>(cand)]) {
            const std::size_t c = static_cast<std::size_t>(cand);
            if (pos - c > 0xFFFF) {
                break;
            }
            // A candidate can only beat bestLen if it also matches at bestLen; skip it cheaply otherwise.
            if (bestLen != 0 && in_[c + bestLen] != in_[pos + bestLen]) {
                continue;
            }
            std::size_t len = 0;
            while (len < most && in_[c + len] == in_[pos + len]) {
                ++len;
            }
            if (len > bestLen) { // chains are nearest-first, so a tie keeps the shorter distance
                bestLen = len;
                bestDist = static_cast<std::uint32_t>(pos - c);
                if (len == most) {
                    break;
                }
            }
        }
    }

    int literalsCost(std::size_t pos, std::size_t len) const
    {
        int cost = 0;
        for (std::size_t i = 0; i < len; ++i) {
            cost += symbolCost(in_[pos + i]);
        }
        return cost;
    }

    /// Length symbol (0x100.. plain, 0x108.. with kLengths' extra bits), then the 3-bit distance
    /// class and its kDistances[d].bits + 9 bits.
    static std::uint16_t lengthSymbol(std::size_t len, int& extraBits, std::uint32_t& extra)
    {
        const std::uint32_t l = static_cast<std::uint32_t>(len) - 4;
        if (l < 8) {
            extraBits = 0;
            extra = 0;
            return static_cast<std::uint16_t>(0x100 + l);
        }
        for (int j = 0;; ++j) {
            if (l < static_cast<std::uint32_t>(kLengths[j].offset) + (1u << kLengths[j].bits)) {
                extraBits = kLengths[j].bits;
                extra = l - static_cast<std::uint32_t>(kLengths[j].offset);
                return static_cast<std::uint16_t>(0x108 + j);
            }
        }
    }

    static int distanceClass(std::uint32_t dist)
    {
        for (int c = 0;; ++c) {
            if (dist < static_cast<std::uint32_t>(kDistances[c].offset) * 0x200u + (1u << (kDistances[c].bits + 9))) {
                return c;
            }
        }
    }

    int matchCost(std::size_t len, std::uint32_t dist) const
    {
        int extraBits = 0;
        std::uint32_t extra = 0;
        const std::uint16_t sym = lengthSymbol(len, extraBits, extra);
        return symbolCost(sym) + extraBits + 3 + 9 + kDistances[distanceClass(dist)].bits;
    }

    void emitMatch(std::size_t len, std::uint32_t dist)
    {
        int extraBits = 0;
        std::uint32_t extra = 0;
        const std::uint16_t sym = lengthSymbol(len, extraBits, extra);
        emitSymbol(sym);
        putBits(extra, extraBits);
        const int d = distanceClass(dist);
        putBits(static_cast<std::uint32_t>(d), 3);
        putBits(dist - static_cast<std::uint32_t>(kDistances[d].offset) * 0x200u, kDistances[d].bits + 9);
    }

    std::span<const std::uint8_t> in_;
    std::vector<std::uint8_t> out_;
    std::uint32_t acc_ = 0;
    int pending_ = 0;

    std::array<std::uint16_t, kSymbols> symbols_ = makeInitialSymbols();
    std::array<std::int16_t, kSymbols> counts_{};
    std::array<BitsOffset, 16> classes_{};
    std::array<std::uint16_t, kSymbols> indexOf_{};
    std::array<std::uint8_t, kSymbols> classOfIndex_{};
    int sinceRebuild_ = 0;
    int rebuildAt_ = 512;

    std::vector<std::int32_t> head_;
    std::vector<std::int32_t> prev_;
};

} // namespace

std::vector<std::uint8_t> nxzDecompress(std::span<const std::uint8_t> data, std::size_t size)
{
    return Decoder(data, size).run();
}

std::vector<std::uint8_t> nxzCompress(std::span<const std::uint8_t> data)
{
    return Encoder(data).run();
}

} // namespace nox::video
