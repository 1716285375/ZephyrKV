#include "util/crc32.h"
#include <gtest/gtest.h>
#include <cstring>
#include <string>

namespace zephyrkv {

TEST(CRC32Test, EmptyData) {
    uint32_t crc = crc32c::Value("", 0);
    EXPECT_EQ(crc, 0u);
}

TEST(CRC32Test, KnownValues) {
    // CRC32C of "123456789" is a well-known test vector: 0xE3069283
    const char* data = "123456789";
    uint32_t crc = crc32c::Value(data, std::strlen(data));
    EXPECT_EQ(crc, 0xE3069283u);
}

TEST(CRC32Test, Extend) {
    const char* part1 = "hello";
    const char* part2 = " world";

    // Computing incrementally should equal computing all at once.
    uint32_t crc1 = crc32c::Value(part1, std::strlen(part1));
    uint32_t crc2 = crc32c::Extend(crc1, part2, std::strlen(part2));

    std::string full = std::string(part1) + part2;
    uint32_t crc_full = crc32c::Value(full.data(), full.size());
    EXPECT_EQ(crc2, crc_full);
}

TEST(CRC32Test, DifferentDataDifferentCRC) {
    uint32_t a = crc32c::Value("abc", 3);
    uint32_t b = crc32c::Value("abd", 3);
    EXPECT_NE(a, b);
}

TEST(CRC32Test, MaskUnmask) {
    uint32_t crc = crc32c::Value("test", 4);
    uint32_t masked = crc32c::Mask(crc);
    EXPECT_NE(crc, masked);
    EXPECT_EQ(crc, crc32c::Unmask(masked));
}

TEST(CRC32Test, MaskDoesNotEqualValue) {
    // Mask should produce a different value to prevent false positives
    // when the CRC is stored alongside its data.
    uint32_t crc = crc32c::Value("data", 4);
    EXPECT_NE(crc, crc32c::Mask(crc));
}

TEST(CRC32Test, SingleByte) {
    uint32_t a = crc32c::Value("a", 1);
    uint32_t b = crc32c::Value("b", 1);
    EXPECT_NE(a, 0u);
    EXPECT_NE(b, 0u);
    EXPECT_NE(a, b);
}

}  // namespace zephyrkv
