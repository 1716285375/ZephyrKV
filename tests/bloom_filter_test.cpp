#include "filter/bloom_filter.h"
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace zephyrkv {

TEST(BloomFilterTest, NoFalseNegatives) {
    BloomFilter bf(12);
    std::vector<std::string> keys;
    for (int i = 0; i < 10000; ++i) {
        keys.push_back("key" + std::to_string(i));
    }
    std::string filter = bf.CreateFilter(keys);

    // Every inserted key MUST return true (no false negatives).
    for (const auto& k : keys) {
        EXPECT_TRUE(bf.KeyMayMatch(k, filter)) << "false negative: " << k;
    }
}

TEST(BloomFilterTest, FalsePositiveRate) {
    BloomFilter bf(12);
    std::vector<std::string> keys;
    for (int i = 0; i < 10000; ++i) {
        keys.push_back("present_" + std::to_string(i));
    }
    std::string filter = bf.CreateFilter(keys);

    // Check 10000 keys that were NOT inserted.
    int false_positives = 0;
    for (int i = 0; i < 10000; ++i) {
        if (bf.KeyMayMatch("absent_" + std::to_string(i), filter)) {
            ++false_positives;
        }
    }
    double rate = static_cast<double>(false_positives) / 10000.0;
    EXPECT_LT(rate, 0.01) << "false positive rate too high: " << rate;
}

TEST(BloomFilterTest, EmptyFilter) {
    BloomFilter bf(12);
    std::string filter = bf.CreateFilter({});
    // Empty filter should probably match nothing, but our impl returns
    // the minimum-size filter. Either way, no crash.
    (void)bf.KeyMayMatch("test", filter);
}

TEST(BloomFilterTest, SingleKey) {
    BloomFilter bf(12);
    std::string filter = bf.CreateFilter({"only"});
    EXPECT_TRUE(bf.KeyMayMatch("only", filter));
}

} // namespace zephyrkv
