// MSG_NOXCPP_MATCHSTATS (match_stats.hpp).
#include "noxcore/net/match_stats.hpp"

#include "noxcore/net/messages.hpp"
#include "noxcore/util/bytes.hpp"

#include <optional>
#include <utility>

namespace nox::net::matchstats {

namespace {

using util::putU16;
using util::u16At;

constexpr std::size_t kHeader = 4;

std::vector<std::uint8_t> header(std::uint8_t sub)
{
    return {static_cast<std::uint8_t>(Op::NoxcppMatchStats), sub, 0, 0};
}

void setLength(std::vector<std::uint8_t>& m)
{
    const std::size_t n = m.size() - kHeader;
    m[2] = static_cast<std::uint8_t>(n);
    m[3] = static_cast<std::uint8_t>(n >> 8);
}

void putVarint(std::vector<std::uint8_t>& out, std::uint32_t v)
{
    while (v >= 0x80) {
        out.push_back(static_cast<std::uint8_t>(v | 0x80));
        v >>= 7;
    }
    out.push_back(static_cast<std::uint8_t>(v));
}

std::optional<std::uint32_t> takeVarint(std::span<const std::uint8_t> in, std::size_t& at)
{
    std::uint64_t v = 0;
    for (int shift = 0; shift < 35; shift += 7) {
        if (at >= in.size()) {
            return std::nullopt;
        }
        const std::uint8_t b = in[at++];
        v |= static_cast<std::uint64_t>(b & 0x7F) << shift;
        if (!(b & 0x80)) {
            return v <= 0xFFFFFFFFu ? std::optional(static_cast<std::uint32_t>(v)) : std::nullopt;
        }
    }
    return std::nullopt;
}

} // namespace

std::uint16_t changed(const Row& before, const Row& now)
{
    std::uint16_t bits = 0;
    for (std::size_t i = 0; i < kFields; ++i) {
        if (before.value[i] != now.value[i]) {
            bits = static_cast<std::uint16_t>(bits | (1u << i));
        }
    }
    return bits;
}

std::vector<std::uint8_t> encodeBegin(std::uint8_t flags)
{
    std::vector<std::uint8_t> m = header(kBegin);
    m.push_back(flags);
    setLength(m);
    return m;
}

void RowsWriter::add(std::uint16_t netCode, std::uint16_t fields, const Row& row)
{
    fields &= static_cast<std::uint16_t>((1u << kFields) - 1);
    if (fields == 0) {
        return;
    }
    if (messages_.empty() || rows_ == kRowsPerMessage) {
        messages_.push_back(header(kRows));
        rows_ = 0;
    }
    ++rows_;
    std::vector<std::uint8_t>& m = messages_.back();
    putU16(m, netCode);
    putU16(m, fields);
    for (std::size_t i = 0; i < kFields; ++i) {
        if (fields & (1u << i)) {
            putVarint(m, row.value[i]);
        }
    }
}

std::vector<std::vector<std::uint8_t>> RowsWriter::take()
{
    for (auto& m : messages_) {
        setLength(m);
    }
    rows_ = 0;
    return std::exchange(messages_, {});
}

bool Table::read(std::span<const std::uint8_t> m)
{
    if (m.size() < kHeader || m[0] != static_cast<std::uint8_t>(Op::NoxcppMatchStats)) {
        return false;
    }
    const std::size_t length = u16At(m, 2);
    if (m.size() < kHeader + length) {
        return false;
    }
    const auto rest = m.subspan(kHeader, length);
    if (m[1] == kBegin) {
        if (rest.empty()) {
            return false;
        }
        rows_.clear();
        flags_ = rest[0];
        on_ = true;
        return true;
    }
    if (m[1] != kRows || !on_) {
        return false;
    }
    // Read whole into a copy first: a message cut short or gone wrong changes nothing.
    std::map<std::uint16_t, Row> rows = rows_;
    std::size_t at = 0;
    while (at < rest.size()) {
        if (rest.size() - at < 4) {
            return false;
        }
        const std::uint16_t code = u16At(rest, at);
        const std::uint16_t fields = u16At(rest, at + 2);
        at += 4;
        Row& row = rows[code];
        if (rows.size() > kMaxRows) {
            return false;
        }
        for (std::size_t i = 0; i < 16; ++i) {
            if (!(fields & (1u << i))) {
                continue;
            }
            const auto v = takeVarint(rest, at);
            if (!v) {
                return false;
            }
            if (i < kFields) {
                row.value[i] = *v;
            }
        }
    }
    rows_ = std::move(rows);
    return true;
}

Row Table::row(std::uint16_t netCode) const
{
    const auto it = rows_.find(netCode);
    return it != rows_.end() ? it->second : Row{};
}

} // namespace nox::net::matchstats
