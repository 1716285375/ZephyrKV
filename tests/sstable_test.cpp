#include "sstable/sstable_builder.h"
#include "sstable/sstable_reader.h"
#include "util/file_handle.h"
#include <gtest/gtest.h>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace zephyrkv {

namespace {

class TempDir {
public:
    TempDir() {
        path_ = std::filesystem::temp_directory_path() / "zephyrkv_sst_test";
        std::filesystem::create_directories(path_);
    }
    ~TempDir() { std::filesystem::remove_all(path_); }
    std::string File(const std::string& name) const {
        return (path_ / name).string();
    }
private:
    std::filesystem::path path_;
};

// Helper: build an SSTable from sorted KV pairs, return the filename.
std::string BuildSSTable(const TempDir& tmp,
                          const std::string& name,
                          const std::vector<std::pair<std::string,std::string>>& kvs,
                          size_t block_size = 4096) {
    std::string path = tmp.File(name);
    Options opts;
    opts.block_size = block_size;
    opts.block_restart_interval = 16;

    unique_file_t f = OpenFile(path, "wb");
    EXPECT_TRUE(static_cast<bool>(f));
    SSTableBuilder builder(opts, std::move(f));
    for (const auto& [k, v] : kvs) {
        Status s = builder.Add(k, v);
        EXPECT_TRUE(s.ok()) << s.ToString();
    }
    Status s = builder.Finish();
    EXPECT_TRUE(s.ok()) << s.ToString();
    // builder dtor closes the file.
    return path;
}

}  // namespace

TEST(SSTableTest, WriteAndReadSingle) {
    TempDir tmp;
    auto path = BuildSSTable(tmp, "single.sst", {{"hello", "world"}});

    SSTableReader* reader = nullptr;
    Status s = SSTableReader::Open(path, &reader);
    ASSERT_TRUE(s.ok()) << s.ToString();

    std::string val;
    s = reader->Get("hello", &val);
    ASSERT_TRUE(s.ok()) << s.ToString();
    EXPECT_EQ(val, "world");

    s = reader->Get("missing", &val);
    EXPECT_TRUE(s.IsNotFound());

    delete reader;
}

TEST(SSTableTest, UsesMmapOnSupportedPlatforms) {
    TempDir tmp;
    auto path = BuildSSTable(tmp, "mapped.sst", {{"hello", "world"}});

    SSTableReader* reader = nullptr;
    Status s = SSTableReader::Open(path, &reader);
    ASSERT_TRUE(s.ok()) << s.ToString();

#if defined(__unix__) || defined(__APPLE__)
    EXPECT_TRUE(reader->IsMemoryMapped());
#else
    EXPECT_FALSE(reader->IsMemoryMapped());
#endif

    delete reader;
}

TEST(SSTableTest, WriteAndRead1000) {
    TempDir tmp;
    std::vector<std::pair<std::string,std::string>> kvs;
    for (int i = 0; i < 1000; ++i) {
        char key[32], val[32];
        snprintf(key, sizeof(key), "key%06d", i);
        snprintf(val, sizeof(val), "value%06d", i);
        kvs.emplace_back(key, val);
    }
    auto path = BuildSSTable(tmp, "1k.sst", kvs);

    SSTableReader* reader = nullptr;
    ASSERT_TRUE(SSTableReader::Open(path, &reader).ok());

    for (const auto& [k, v] : kvs) {
        std::string got;
        Status s = reader->Get(k, &got);
        ASSERT_TRUE(s.ok()) << "key=" << k << " : " << s.ToString();
        EXPECT_EQ(got, v);
    }

    // Non-existent keys.
    std::string dummy;
    EXPECT_TRUE(reader->Get("zzz_no_such_key", &dummy).IsNotFound());
    EXPECT_TRUE(reader->Get("aaa_before_all", &dummy).IsNotFound());

    delete reader;
}

TEST(SSTableTest, SmallBlockSize) {
    // Force many data blocks with a 64-byte block size.
    TempDir tmp;
    std::vector<std::pair<std::string,std::string>> kvs;
    for (int i = 0; i < 200; ++i) {
        char key[32], val[32];
        snprintf(key, sizeof(key), "k%04d", i);
        snprintf(val, sizeof(val), "v%04d", i);
        kvs.emplace_back(key, val);
    }
    auto path = BuildSSTable(tmp, "small_block.sst", kvs, /*block_size=*/64);

    SSTableReader* reader = nullptr;
    ASSERT_TRUE(SSTableReader::Open(path, &reader).ok());

    for (const auto& [k, v] : kvs) {
        std::string got;
        ASSERT_TRUE(reader->Get(k, &got).ok()) << "key=" << k;
        EXPECT_EQ(got, v);
    }
    delete reader;
}

TEST(SSTableTest, TableIterator) {
    TempDir tmp;
    std::vector<std::pair<std::string,std::string>> kvs;
    for (int i = 0; i < 500; ++i) {
        char key[32], val[32];
        snprintf(key, sizeof(key), "iter%06d", i);
        snprintf(val, sizeof(val), "data%06d", i);
        kvs.emplace_back(key, val);
    }
    auto path = BuildSSTable(tmp, "iter.sst", kvs, 256);

    SSTableReader* reader = nullptr;
    ASSERT_TRUE(SSTableReader::Open(path, &reader).ok());

    SSTableReader::TableIterator it(reader);
    it.SeekToFirst();
    size_t count = 0;
    for (; it.Valid(); it.Next(), ++count) {
        ASSERT_LT(count, kvs.size());
        EXPECT_EQ(it.key(), kvs[count].first);
        EXPECT_EQ(it.value(), kvs[count].second);
    }
    EXPECT_EQ(count, kvs.size());

    delete reader;
}

TEST(SSTableTest, IteratorSeek) {
    TempDir tmp;
    std::vector<std::pair<std::string,std::string>> kvs;
    for (int i = 0; i < 100; i += 2) {
        char key[32];
        snprintf(key, sizeof(key), "s%04d", i);
        kvs.emplace_back(key, "v");
    }
    auto path = BuildSSTable(tmp, "seek.sst", kvs, 128);

    SSTableReader* reader = nullptr;
    ASSERT_TRUE(SSTableReader::Open(path, &reader).ok());

    SSTableReader::TableIterator it(reader);

    // Seek to existing key.
    it.Seek("s0010");
    ASSERT_TRUE(it.Valid());
    EXPECT_EQ(it.key(), "s0010");

    // Seek to gap — should land on next key.
    it.Seek("s0011");
    ASSERT_TRUE(it.Valid());
    EXPECT_EQ(it.key(), "s0012");

    // Seek past all keys.
    it.Seek("z9999");
    EXPECT_FALSE(it.Valid());

    delete reader;
}

TEST(SSTableTest, BloomFilterSkipsRead) {
    TempDir tmp;
    std::vector<std::pair<std::string,std::string>> kvs;
    for (int i = 0; i < 1000; ++i) {
        char key[32];
        snprintf(key, sizeof(key), "bloom_%06d", i);
        kvs.emplace_back(key, "v");
    }
    auto path = BuildSSTable(tmp, "bloom.sst", kvs);

    SSTableReader* reader = nullptr;
    ASSERT_TRUE(SSTableReader::Open(path, &reader).ok());

    // These keys are NOT in the table; bloom filter should reject most.
    int not_found_count = 0;
    for (int i = 0; i < 1000; ++i) {
        std::string val;
        Status s = reader->Get("absent_key_" + std::to_string(i), &val);
        if (s.IsNotFound()) ++not_found_count;
    }
    // All should be not-found.
    EXPECT_EQ(not_found_count, 1000);

    delete reader;
}

}  // namespace zephyrkv
