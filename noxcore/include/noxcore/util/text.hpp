// Text helpers shared across noxcore and its programs: lower-case copies, compares without case
// (std::tolower's: the programs never change the C locale, so ASCII letters only), image names'
// lookup keys, UTF-8 cut at a whole character and checked, and UTF-16LE fields read to their NUL.
#pragma once

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nox::util {

/// A lower-case copy.
inline std::string lowered(std::string s)
{
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}
inline std::string lowered(std::string_view s) { return lowered(std::string(s)); }
inline std::string lowered(const char* s) { return lowered(std::string(s)); }

/// Leading and trailing white space (std::isspace's) off.
inline std::string_view trim(std::string_view s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return s;
}

/// Equal without case.
inline bool equalsNoCase(std::string_view a, std::string_view b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

/// std::tolower's answer in the C locale (the programs' only one), without its call: A-Z lowered,
/// every other byte as it is.
constexpr unsigned char lowerAscii(char c) noexcept
{
    const auto u = static_cast<unsigned char>(c);
    return u >= 'A' && u <= 'Z' ? static_cast<unsigned char>(u + ('a' - 'A')) : u;
}

/// A std::string index's hash looked up by any string_view without a copy (with std::equal_to<>).
struct StringHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view s) const noexcept { return std::hash<std::string_view>{}(s); }
};

/// A hash and equality without case (equalsNoCase's), for an index looked up by any string_view
/// without a lower-case copy.
struct NoCaseHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view s) const noexcept
    {
        std::size_t h = 14695981039346656037ull; // (FNV-1a over the lower-cased bytes)
        for (const char c : s) {
            h = (h ^ lowerAscii(c)) * 1099511628211ull;
        }
        return h;
    }
};
struct NoCaseEqual {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const noexcept
    {
        if (a.size() != b.size()) {
            return false;
        }
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (lowerAscii(a[i]) != lowerAscii(b[i])) {
                return false;
            }
        }
        return true;
    }
};

/// strcmp-style compare without case: -1, 0 or 1.
inline int compareNoCase(std::string_view a, std::string_view b) noexcept
{
    const std::size_t n = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i) {
        const int ca = std::tolower(static_cast<unsigned char>(a[i]));
        const int cb = std::tolower(static_cast<unsigned char>(b[i]));
        if (ca != cb) {
            return ca < cb ? -1 : 1;
        }
    }
    return a.size() == b.size() ? 0 : (a.size() < b.size() ? -1 : 1);
}

/// An image name as VideoBag::findImage and ImagePack look it up: without its extension, in
/// lower case.
inline std::string normalizeName(std::string_view name)
{
    std::string s(name);
    if (const auto dot = s.rfind('.'); dot != std::string::npos) {
        s.resize(dot);
    }
    for (auto& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

/// An image name to look up in an index of normalizeName's keys, normalised as it's compared
/// (no copy made).
struct RawImageName {
    std::string_view name;
    std::string_view stem() const { return name.substr(0, name.rfind('.')); } ///< (without its extension)
};
/// The hash and equality of such an index: keys as normalizeName made them, looked up by a
/// RawImageName (the same answer as comparing normalizeName of it).
struct ImageNameHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view key) const noexcept { return NoCaseHash{}(key); }
    std::size_t operator()(RawImageName raw) const noexcept { return NoCaseHash{}(raw.stem()); }
};
struct ImageNameEqual {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const noexcept { return a == b; }
    bool operator()(RawImageName raw, std::string_view key) const noexcept { return NoCaseEqual{}(raw.stem(), key); }
    bool operator()(std::string_view key, RawImageName raw) const noexcept { return NoCaseEqual{}(raw.stem(), key); }
};

/// Two strings of any one kind (a name in UTF-8 or UTF-16) equal but for the case of A-Z.
template <class A, class B>
bool sameButAsciiCase(const A& a, const B& b)
{
    const auto fold = [](auto c) { return (c >= 'A' && c <= 'Z') ? static_cast<decltype(c)>(c + 0x20) : c; };
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [&](auto x, auto y) { return fold(x) == fold(y); });
}

/// The whole number `s` starts with (atoi's, no blanks or '+' first); 0 for none.
inline int leadingNumber(std::string_view s)
{
    int v = 0;
    std::from_chars(s.data(), s.data() + s.size(), v);
    return v;
}

/// A line's words: split at any of `blanks`, a "quoted run" kept whole.
inline std::vector<std::string> quotedWords(std::string_view line, std::string_view blanks)
{
    std::vector<std::string> out;
    for (std::size_t i = line.find_first_not_of(blanks); i < line.size(); i = line.find_first_not_of(blanks, i)) {
        const bool quoted = line[i] == '"';
        i += quoted ? 1 : 0;
        const std::size_t end = std::min(quoted ? line.find('"', i) : line.find_first_of(blanks, i), line.size());
        out.emplace_back(line.substr(i, end - i));
        i = end + (quoted ? 1 : 0);
        if (i >= line.size()) {
            break;
        }
    }
    return out;
}

/// A character appended as UTF-8.
inline void appendUtf8(std::string& out, char32_t c)
{
    if (c < 0x80) {
        out += static_cast<char>(c);
    } else if (c < 0x800) {
        out += static_cast<char>(0xC0 | (c >> 6));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        out += static_cast<char>(0xE0 | (c >> 12));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (c >> 18));
        out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
}

/// How many of `s`'s bytes, `most` at most, end at a whole UTF-8 character: all of it when it
/// fits, else `most` taken back to the start of the character it would split. (0 when every byte
/// from the start to the cut continues a character: bytes that aren't UTF-8.)
constexpr std::size_t utf8CutLength(std::string_view s, std::size_t most) noexcept
{
    std::size_t n = std::min(s.size(), most);
    if (n < s.size()) {
        while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) {
            --n;
        }
    }
    return n;
}

/// Whether `s` is well-formed UTF-8 (overlong forms, surrogates and past U+10FFFF refused).
constexpr bool validUtf8(std::string_view s) noexcept
{
    for (std::size_t i = 0; i < s.size();) {
        const auto b = static_cast<unsigned char>(s[i]);
        if (b < 0x80) {
            ++i;
            continue;
        }
        std::size_t n = 0;
        char32_t c = 0;
        if (b >= 0xC2 && b <= 0xDF) {
            n = 1;
            c = b & 0x1Fu;
        } else if (b >= 0xE0 && b <= 0xEF) {
            n = 2;
            c = b & 0x0Fu;
        } else if (b >= 0xF0 && b <= 0xF4) {
            n = 3;
            c = b & 0x07u;
        } else {
            return false;
        }
        if (i + n >= s.size()) {
            return false;
        }
        for (std::size_t k = 1; k <= n; ++k) {
            const auto t = static_cast<unsigned char>(s[i + k]);
            if ((t & 0xC0) != 0x80) {
                return false;
            }
            c = (c << 6) | (t & 0x3Fu);
        }
        if ((n == 2 && c < 0x800) || (n == 3 && (c < 0x10000 || c > 0x10FFFF)) || (c >= 0xD800 && c <= 0xDFFF)) {
            return false;
        }
        i += n + 1;
    }
    return true;
}

/// Whether `s` is a plain name: 1 to `most` of A-Z, a-z, 0-9, '_' and '-' (a file's stem, a maps
/// folder's name).
inline bool plainName(std::string_view s, std::size_t most)
{
    return !s.empty() && s.size() <= most && std::ranges::all_of(s, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

/// A text message's text appended as MSG_TEXT_MESSAGE carries it: each character a byte (narrow:
/// its low byte) or UTF-16LE, then the NUL in the same width.
inline void appendText(std::vector<std::uint8_t>& out, std::u16string_view text, bool narrow)
{
    for (const char16_t c : text) {
        out.push_back(static_cast<std::uint8_t>(c));
        if (!narrow) {
            out.push_back(static_cast<std::uint8_t>(c >> 8));
        }
    }
    out.push_back(0);
    if (!narrow) {
        out.push_back(0);
    }
}

/// UTF-16LE bytes up to the first NUL (or the end).
inline std::u16string utf16Until(std::span<const std::uint8_t> b)
{
    std::u16string s;
    for (std::size_t i = 0; i + 1 < b.size(); i += 2) {
        const auto c = static_cast<char16_t>(b[i] | b[i + 1] << 8);
        if (c == 0) {
            break;
        }
        s += c;
    }
    return s;
}

} // namespace nox::util
