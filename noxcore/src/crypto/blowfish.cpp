// Standard Blowfish (see blowfish.hpp); Nox encrypts its data files with it in ECB mode.
#include "noxcore/crypto/blowfish.hpp"

#include "blowfish_tables.hpp"

#include <stdexcept>
#include <utility>

namespace nox::crypto {

namespace {

// Blowfish works on big-endian 32-bit halves of each 8-byte block.
std::uint32_t loadBE(const std::uint8_t* b) noexcept
{
    return (std::uint32_t{b[0]} << 24) | (std::uint32_t{b[1]} << 16) | (std::uint32_t{b[2]} << 8) |
           std::uint32_t{b[3]};
}

void storeBE(std::uint8_t* b, std::uint32_t v) noexcept
{
    b[0] = static_cast<std::uint8_t>(v >> 24);
    b[1] = static_cast<std::uint8_t>(v >> 16);
    b[2] = static_cast<std::uint8_t>(v >> 8);
    b[3] = static_cast<std::uint8_t>(v);
}

void requireWholeBlocks(std::span<std::uint8_t> data)
{
    if (data.size() % Blowfish::kBlockSize != 0) {
        throw std::invalid_argument("Blowfish: data size is not a multiple of the block size");
    }
}

} // namespace

Blowfish::Blowfish(std::span<const std::uint8_t> key)
    : p_(detail::kInitP)
    , s_(detail::kInitS)
{
    if (key.empty() || key.size() > kMaxKeySize) {
        throw std::invalid_argument("Blowfish: key must be 1 to 56 bytes");
    }

    // XOR the key, cycled as big-endian words, into the P-array.
    std::size_t k = 0;
    for (auto& word : p_) {
        std::uint32_t data = 0;
        for (int i = 0; i < 4; ++i) {
            data = (data << 8) | key[k];
            k = (k + 1) % key.size();
        }
        word ^= data;
    }

    // Replace P and then S with successive encryptions of an all-zero block.
    std::uint32_t l = 0;
    std::uint32_t r = 0;
    for (std::size_t i = 0; i < p_.size(); i += 2) {
        encryptWords(l, r);
        p_[i] = l;
        p_[i + 1] = r;
    }
    for (auto& box : s_) {
        for (std::size_t i = 0; i < box.size(); i += 2) {
            encryptWords(l, r);
            box[i] = l;
            box[i + 1] = r;
        }
    }
}

// 16 Feistel rounds, then undo the last swap and whiten with P[16], P[17].
void Blowfish::encryptWords(std::uint32_t& l, std::uint32_t& r) const noexcept
{
    for (std::size_t i = 0; i < 16; ++i) {
        l ^= p_[i];
        r ^= f(l);
        std::swap(l, r);
    }
    std::swap(l, r);
    r ^= p_[16];
    l ^= p_[17];
}

// The same rounds with the P-array used in reverse.
void Blowfish::decryptWords(std::uint32_t& l, std::uint32_t& r) const noexcept
{
    for (std::size_t i = 17; i > 1; --i) {
        l ^= p_[i];
        r ^= f(l);
        std::swap(l, r);
    }
    std::swap(l, r);
    r ^= p_[1];
    l ^= p_[0];
}

void Blowfish::encryptBlock(std::span<std::uint8_t, kBlockSize> block) const noexcept
{
    std::uint32_t l = loadBE(block.data());
    std::uint32_t r = loadBE(block.data() + 4);
    encryptWords(l, r);
    storeBE(block.data(), l);
    storeBE(block.data() + 4, r);
}

void Blowfish::decryptBlock(std::span<std::uint8_t, kBlockSize> block) const noexcept
{
    std::uint32_t l = loadBE(block.data());
    std::uint32_t r = loadBE(block.data() + 4);
    decryptWords(l, r);
    storeBE(block.data(), l);
    storeBE(block.data() + 4, r);
}

// In ECB mode no block needs another's, and one alone mostly waits for its own last look-up: some side by side take
// little longer than one. (Two rounds a turn, so nothing is swapped.)
template <bool kDecrypt>
void Blowfish::together(std::uint8_t* blocks) const noexcept
{
    static_assert(kTogether == 4);
    std::uint32_t l0 = loadBE(blocks), r0 = loadBE(blocks + 4);
    std::uint32_t l1 = loadBE(blocks + 8), r1 = loadBE(blocks + 12);
    std::uint32_t l2 = loadBE(blocks + 16), r2 = loadBE(blocks + 20);
    std::uint32_t l3 = loadBE(blocks + 24), r3 = loadBE(blocks + 28);
    for (std::size_t i = 0; i < 16; i += 2) {
        const std::uint32_t a = p_[kDecrypt ? 17 - i : i];
        const std::uint32_t b = p_[kDecrypt ? 16 - i : i + 1];
        l0 ^= a;
        l1 ^= a;
        l2 ^= a;
        l3 ^= a;
        r0 ^= f(l0) ^ b;
        r1 ^= f(l1) ^ b;
        r2 ^= f(l2) ^ b;
        r3 ^= f(l3) ^ b;
        l0 ^= f(r0);
        l1 ^= f(r1);
        l2 ^= f(r2);
        l3 ^= f(r3);
    }
    const std::uint32_t y = p_[kDecrypt ? 1 : 16];
    const std::uint32_t z = p_[kDecrypt ? 0 : 17];
    storeBE(blocks, r0 ^ z);
    storeBE(blocks + 4, l0 ^ y);
    storeBE(blocks + 8, r1 ^ z);
    storeBE(blocks + 12, l1 ^ y);
    storeBE(blocks + 16, r2 ^ z);
    storeBE(blocks + 20, l2 ^ y);
    storeBE(blocks + 24, r3 ^ z);
    storeBE(blocks + 28, l3 ^ y);
}

void Blowfish::encrypt(std::span<std::uint8_t> data) const
{
    requireWholeBlocks(data);
    std::size_t i = 0;
    for (; data.size() - i >= kTogether * kBlockSize; i += kTogether * kBlockSize) {
        together<false>(data.data() + i);
    }
    for (; i < data.size(); i += kBlockSize) {
        encryptBlock(data.subspan(i).first<kBlockSize>());
    }
}

void Blowfish::decrypt(std::span<std::uint8_t> data) const
{
    requireWholeBlocks(data);
    std::size_t i = 0;
    for (; data.size() - i >= kTogether * kBlockSize; i += kTogether * kBlockSize) {
        together<true>(data.data() + i);
    }
    for (; i < data.size(); i += kBlockSize) {
        decryptBlock(data.subspan(i).first<kBlockSize>());
    }
}

} // namespace nox::crypto
