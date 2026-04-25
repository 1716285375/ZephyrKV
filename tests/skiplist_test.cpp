#include "memtable/skiplist.h"
#include <gtest/gtest.h>
#include <algorithm>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace zephyrkv {

TEST(SkipListTest, Empty) {
    SkipList sl;
    EXPECT_EQ(sl.Count(), 0u);

    std::string val;
    EXPECT_FALSE(sl.Search("key", &val));
}

TEST(SkipListTest, InsertAndSearch) {
    SkipList sl;
    sl.Insert("apple", "red");
    sl.Insert("banana", "yellow");
    sl.Insert("cherry", "dark red");

    EXPECT_EQ(sl.Count(), 3u);

    std::string val;
    EXPECT_TRUE(sl.Search("apple", &val));
    EXPECT_EQ(val, "red");

    EXPECT_TRUE(sl.Search("banana", &val));
    EXPECT_EQ(val, "yellow");

    EXPECT_TRUE(sl.Search("cherry", &val));
    EXPECT_EQ(val, "dark red");

    EXPECT_FALSE(sl.Search("date", &val));
}

TEST(SkipListTest, UpdateExistingKey) {
    SkipList sl;
    sl.Insert("key1", "v1");
    sl.Insert("key1", "v2");

    EXPECT_EQ(sl.Count(), 1u);

    std::string val;
    EXPECT_TRUE(sl.Search("key1", &val));
    EXPECT_EQ(val, "v2");
}

TEST(SkipListTest, ManyInserts) {
    SkipList sl;
    constexpr int N = 10000;

    for (int i = 0; i < N; ++i) {
        std::string key = "key" + std::to_string(i);
        std::string value = "value" + std::to_string(i);
        sl.Insert(key, value);
    }

    EXPECT_EQ(sl.Count(), static_cast<size_t>(N));

    for (int i = 0; i < N; ++i) {
        std::string key = "key" + std::to_string(i);
        std::string val;
        ASSERT_TRUE(sl.Search(key, &val)) << "key not found: " << key;
        EXPECT_EQ(val, "value" + std::to_string(i));
    }
}

TEST(SkipListTest, RandomInsertAndSearch) {
    SkipList sl;
    std::mt19937 rng(42);
    std::set<std::string> keys;

    constexpr int N = 5000;
    for (int i = 0; i < N; ++i) {
        std::string key = "rnd_" + std::to_string(rng() % 10000);
        std::string value = "val_" + std::to_string(i);
        sl.Insert(key, value);
        keys.insert(key);
    }

    EXPECT_EQ(sl.Count(), keys.size());

    for (const auto& key : keys) {
        std::string val;
        EXPECT_TRUE(sl.Search(key, &val));
    }
}

TEST(SkipListTest, IteratorEmpty) {
    SkipList sl;
    SkipList::Iterator it(&sl);
    it.SeekToFirst();
    EXPECT_FALSE(it.Valid());
}

TEST(SkipListTest, IteratorOrdered) {
    SkipList sl;
    std::vector<std::string> keys = {"delta", "alpha", "charlie", "bravo", "echo"};
    for (const auto& k : keys) {
        sl.Insert(k, k + "_val");
    }

    std::sort(keys.begin(), keys.end());

    SkipList::Iterator it(&sl);
    it.SeekToFirst();
    size_t idx = 0;
    while (it.Valid()) {
        ASSERT_LT(idx, keys.size());
        EXPECT_EQ(it.key(), keys[idx]);
        EXPECT_EQ(it.value(), keys[idx] + "_val");
        it.Next();
        ++idx;
    }
    EXPECT_EQ(idx, keys.size());
}

TEST(SkipListTest, IteratorSeek) {
    SkipList sl;
    for (int i = 0; i < 100; i += 2) {
        std::string key = "k" + std::to_string(1000 + i);
        sl.Insert(key, "v");
    }

    SkipList::Iterator it(&sl);

    // Seek to existing key
    it.Seek("k1010");
    ASSERT_TRUE(it.Valid());
    EXPECT_EQ(it.key(), "k1010");

    // Seek to non-existing key lands on next greater
    it.Seek("k1011");
    ASSERT_TRUE(it.Valid());
    EXPECT_EQ(it.key(), "k1012");

    // Seek past all keys
    it.Seek("z");
    EXPECT_FALSE(it.Valid());
}

TEST(SkipListTest, IteratorFullScan) {
    SkipList sl;
    constexpr int N = 1000;
    for (int i = 0; i < N; ++i) {
        char buf[32];
        snprintf(buf, sizeof(buf), "key%06d", i);
        sl.Insert(buf, "v");
    }

    SkipList::Iterator it(&sl);
    it.SeekToFirst();
    int count = 0;
    std::string prev_key;
    while (it.Valid()) {
        if (count > 0) {
            EXPECT_LT(prev_key, it.key()) << "Not ordered at position " << count;
        }
        prev_key = it.key();
        it.Next();
        ++count;
    }
    EXPECT_EQ(count, N);
}

TEST(SkipListTest, MemoryUsageGrows) {
    SkipList sl;
    size_t initial = sl.MemoryUsage();

    for (int i = 0; i < 100; ++i) {
        sl.Insert("key" + std::to_string(i), std::string(100, 'x'));
    }

    EXPECT_GT(sl.MemoryUsage(), initial);
    EXPECT_GT(sl.MemoryUsage(), 100u * 100);  // at least 100 values of 100 bytes
}

}  // namespace zephyrkv
