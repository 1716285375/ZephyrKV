#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace zephyrkv::crc32c {

// Compute the CRC32C of data[0..size-1], starting from an initial CRC.
uint32_t Extend(uint32_t crc, const char* data, size_t size);

// Compute the CRC32C of data[0..size-1].
[[nodiscard]] inline uint32_t Value(const char* data, size_t size) noexcept {
    return Extend(0, data, size);
}

// C++20 ergonomic overloads: accept any contiguous range of bytes.
// std::span<const char> binds to std::string, std::vector<char>,
// string literals, and raw buffers alike — callers no longer juggle
// (ptr, size) pairs at every call site.
[[nodiscard]] inline uint32_t Value(std::span<const char> bytes) noexcept {
    return Extend(0, bytes.data(), bytes.size());
}

[[nodiscard]] inline uint32_t Value(std::string_view sv) noexcept {
    return Extend(0, sv.data(), sv.size());
}

// Mask/unmask a CRC so it can be safely stored alongside the data it
// checksums.  The motivation is the same as in LevelDB: a CRC of a
// string that happens to equal the CRC stored next to it would be a
// false positive on a corruption check.
[[nodiscard]] constexpr uint32_t Mask(uint32_t crc) noexcept {
    return ((crc >> 15) | (crc << 17)) + 0xa282ead8u;
}

[[nodiscard]] constexpr uint32_t Unmask(uint32_t masked) noexcept {
    uint32_t rot = masked - 0xa282ead8u;
    return (rot >> 17) | (rot << 15);
}

}  // namespace zephyrkv::crc32c
