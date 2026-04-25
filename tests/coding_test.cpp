#include "util/coding.h"
#include <gtest/gtest.h>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace zephyrkv {

// ---------- Fixed-length encoding ----------

TEST(CodingTest, Fixed32) {
    char buf[4];
    EncodeFixed32(buf, 0);
    EXPECT_EQ(DecodeFixed32(buf), 0u);

    EncodeFixed32(buf, 12345);
    EXPECT_EQ(DecodeFixed32(buf), 12345u);

    EncodeFixed32(buf, UINT32_MAX);
    EXPECT_EQ(DecodeFixed32(buf), UINT32_MAX);
}

TEST(CodingTest, Fixed64) {
    char buf[8];
    EncodeFixed64(buf, 0);
    EXPECT_EQ(DecodeFixed64(buf), 0u);

    EncodeFixed64(buf, 123456789012345ULL);
    EXPECT_EQ(DecodeFixed64(buf), 123456789012345ULL);

    EncodeFixed64(buf, UINT64_MAX);
    EXPECT_EQ(DecodeFixed64(buf), UINT64_MAX);
}

TEST(CodingTest, PutFixed) {
    std::string buf;
    PutFixed32(&buf, 42);
    PutFixed64(&buf, 99);
    EXPECT_EQ(buf.size(), 4u + 8u);
    EXPECT_EQ(DecodeFixed32(buf.data()), 42u);
    EXPECT_EQ(DecodeFixed64(buf.data() + 4), 99u);
}

// ---------- Varint encoding ----------

TEST(CodingTest, Varint32Values) {
    std::vector<uint32_t> values = {
        0, 1, 127, 128, 255, 256,
        16383, 16384,
        (1u << 21) - 1, (1u << 21),
        (1u << 28) - 1, (1u << 28),
        UINT32_MAX
    };

    for (uint32_t v : values) {
        std::string buf;
        PutVarint32(&buf, v);

        uint32_t decoded = 0;
        const char* p = buf.data();
        ASSERT_TRUE(GetVarint32(&p, buf.data() + buf.size(), &decoded))
            << "Failed to decode " << v;
        EXPECT_EQ(decoded, v);
        EXPECT_EQ(p, buf.data() + buf.size());
    }
}

TEST(CodingTest, Varint64Values) {
    std::vector<uint64_t> values = {
        0, 1, 127, 128,
        (1ULL << 14) - 1, (1ULL << 14),
        (1ULL << 35) - 1, (1ULL << 35),
        (1ULL << 63) - 1, (1ULL << 63),
        UINT64_MAX
    };

    for (uint64_t v : values) {
        std::string buf;
        PutVarint64(&buf, v);

        uint64_t decoded = 0;
        const char* p = buf.data();
        ASSERT_TRUE(GetVarint64(&p, buf.data() + buf.size(), &decoded))
            << "Failed to decode " << v;
        EXPECT_EQ(decoded, v);
        EXPECT_EQ(p, buf.data() + buf.size());
    }
}

TEST(CodingTest, Varint32Size) {
    std::string buf;
    PutVarint32(&buf, 0);
    EXPECT_EQ(buf.size(), 1u);

    buf.clear();
    PutVarint32(&buf, 127);
    EXPECT_EQ(buf.size(), 1u);

    buf.clear();
    PutVarint32(&buf, 128);
    EXPECT_EQ(buf.size(), 2u);

    buf.clear();
    PutVarint32(&buf, UINT32_MAX);
    EXPECT_EQ(buf.size(), 5u);
}

TEST(CodingTest, MultipleVarintsInSequence) {
    std::string buf;
    PutVarint32(&buf, 100);
    PutVarint32(&buf, 200);
    PutVarint64(&buf, 300);

    const char* p = buf.data();
    const char* limit = buf.data() + buf.size();

    uint32_t v32 = 0;
    ASSERT_TRUE(GetVarint32(&p, limit, &v32));
    EXPECT_EQ(v32, 100u);

    ASSERT_TRUE(GetVarint32(&p, limit, &v32));
    EXPECT_EQ(v32, 200u);

    uint64_t v64 = 0;
    ASSERT_TRUE(GetVarint64(&p, limit, &v64));
    EXPECT_EQ(v64, 300u);

    EXPECT_EQ(p, limit);
}

TEST(CodingTest, VarintTruncatedInput) {
    // Encode a multi-byte varint, then supply only 1 byte.
    std::string buf;
    PutVarint32(&buf, 300);  // needs 2 bytes
    ASSERT_GE(buf.size(), 2u);

    uint32_t v = 0;
    const char* p = buf.data();
    EXPECT_FALSE(GetVarint32(&p, buf.data() + 1, &v));
}

// ---------- Length-prefixed slice ----------

TEST(CodingTest, LengthPrefixedSlice) {
    std::string buf;
    PutLengthPrefixedSlice(&buf, "hello");
    PutLengthPrefixedSlice(&buf, "world");

    const char* p = buf.data();
    const char* limit = buf.data() + buf.size();

    std::string out;
    ASSERT_TRUE(GetLengthPrefixedSlice(&p, limit, &out));
    EXPECT_EQ(out, "hello");

    ASSERT_TRUE(GetLengthPrefixedSlice(&p, limit, &out));
    EXPECT_EQ(out, "world");

    EXPECT_EQ(p, limit);
}

TEST(CodingTest, LengthPrefixedSliceEmpty) {
    std::string buf;
    PutLengthPrefixedSlice(&buf, "");

    const char* p = buf.data();
    std::string out;
    ASSERT_TRUE(GetLengthPrefixedSlice(&p, buf.data() + buf.size(), &out));
    EXPECT_TRUE(out.empty());
}

}  // namespace zephyrkv
