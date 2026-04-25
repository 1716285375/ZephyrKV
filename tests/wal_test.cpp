#include "util/file_handle.h"
#include "wal/wal_reader.h"
#include "wal/wal_writer.h"
#include <gtest/gtest.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace zephyrkv {

namespace {

// RAII temp directory for WAL test files.
class TempDir {
public:
    TempDir() {
        path_ = std::filesystem::temp_directory_path() / "zephyrkv_wal_test";
        std::filesystem::create_directories(path_);
    }
    ~TempDir() { std::filesystem::remove_all(path_); }
    std::string FilePath(const std::string& name) const {
        return (path_ / name).string();
    }
private:
    std::filesystem::path path_;
};

// Write records then read them back, verifying content.
std::vector<std::string> WriteAndRead(const std::vector<std::string>& records,
                                       size_t block_size = kDefaultBlockSize) {
    TempDir tmp;
    std::string path = tmp.FilePath("test.wal");

    // Write
    {
        unique_file_t f = OpenFile(path, "wb");
        EXPECT_TRUE(static_cast<bool>(f));
        WalWriter writer(std::move(f), block_size);
        for (const auto& r : records) {
            Status s = writer.AddRecord(r);
            EXPECT_TRUE(s.ok()) << s.ToString();
        }
        // writer dtor closes the file
    }

    // Read
    std::vector<std::string> result;
    {
        unique_file_t f = OpenFile(path, "rb");
        EXPECT_TRUE(static_cast<bool>(f));
        WalReader reader(std::move(f), block_size);
        std::string record;
        while (true) {
            Status s = reader.ReadRecord(&record);
            if (s.IsNotFound()) break;  // EOF
            EXPECT_TRUE(s.ok()) << s.ToString();
            result.push_back(record);
        }
    }
    return result;
}

}  // namespace

TEST(WalTest, SingleSmallRecord) {
    auto out = WriteAndRead({"hello"});
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0], "hello");
}

TEST(WalTest, MultipleSmallRecords) {
    std::vector<std::string> records = {"one", "two", "three", "four", "five"};
    auto out = WriteAndRead(records);
    ASSERT_EQ(out.size(), records.size());
    for (size_t i = 0; i < records.size(); ++i) {
        EXPECT_EQ(out[i], records[i]);
    }
}

TEST(WalTest, EmptyRecord) {
    auto out = WriteAndRead({""});
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0], "");
}

TEST(WalTest, LargeRecordSpansBlocks) {
    // Use a small block size to force fragmentation.
    constexpr size_t kSmallBlock = 64;
    std::string big(300, 'A');  // much bigger than one 64-byte block
    auto out = WriteAndRead({big}, kSmallBlock);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0], big);
}

TEST(WalTest, MixedSizesSmallBlock) {
    constexpr size_t kSmallBlock = 128;
    std::vector<std::string> records;
    records.push_back("tiny");
    records.push_back(std::string(200, 'B'));
    records.push_back("medium_record_123456789");
    records.push_back(std::string(500, 'C'));
    records.push_back("");

    auto out = WriteAndRead(records, kSmallBlock);
    ASSERT_EQ(out.size(), records.size());
    for (size_t i = 0; i < records.size(); ++i) {
        EXPECT_EQ(out[i], records[i]) << "mismatch at index " << i;
    }
}

TEST(WalTest, RecordExactlyFillsBlock) {
    // Block = header + data.  Data length = block_size - kHeaderSize.
    constexpr size_t kBlock = 64;
    std::string exact(kBlock - kHeaderSize, 'X');
    auto out = WriteAndRead({exact}, kBlock);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0], exact);
}

TEST(WalTest, ManyRecords) {
    std::vector<std::string> records;
    for (int i = 0; i < 1000; ++i) {
        records.push_back("record_" + std::to_string(i) +
                          "_payload_" + std::string(i % 50, 'z'));
    }
    auto out = WriteAndRead(records);
    ASSERT_EQ(out.size(), records.size());
    for (size_t i = 0; i < records.size(); ++i) {
        EXPECT_EQ(out[i], records[i]);
    }
}

TEST(WalTest, CRCCorruptionDetected) {
    TempDir tmp;
    std::string path = tmp.FilePath("corrupt.wal");

    // Write one record.
    {
        unique_file_t f = OpenFile(path, "wb");
        ASSERT_TRUE(static_cast<bool>(f));
        WalWriter writer(std::move(f), kDefaultBlockSize);
        ASSERT_TRUE(writer.AddRecord("important data").ok());
    }

    // Flip a byte in the data portion (after the 7-byte header).
    {
        std::FILE* f = std::fopen(path.c_str(), "r+b");
        ASSERT_NE(f, nullptr);
        std::fseek(f, kHeaderSize + 2, SEEK_SET);  // offset into data
        unsigned char byte = 0xFF;
        std::fwrite(&byte, 1, 1, f);
        std::fclose(f);
    }

    // Reader should NOT return the corrupted record.
    {
        unique_file_t f = OpenFile(path, "rb");
        ASSERT_TRUE(static_cast<bool>(f));
        WalReader reader(std::move(f), kDefaultBlockSize);
        std::string record;
        Status s = reader.ReadRecord(&record);
        // Should be EOF (skipped corrupted) or corruption — not OK.
        EXPECT_TRUE(s.IsNotFound() || s.IsCorruption())
            << "Expected corruption handling, got: " << s.ToString();
    }
}

TEST(WalTest, LargeRecordDefaultBlock) {
    // A record larger than one default 32KB block.
    std::string huge(100 * 1024, 'H');  // 100 KB
    auto out = WriteAndRead({huge});
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0], huge);
}

}  // namespace zephyrkv
