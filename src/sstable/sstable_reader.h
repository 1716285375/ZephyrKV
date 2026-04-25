#pragma once

#include "filter/bloom_filter.h"
#include "lsm/status.h"
#include "sstable/block.h"
#include "sstable/sstable_builder.h"  // BlockHandle, Footer
#include "util/file_handle.h"
#include <cstdint>
#include <memory>
#include <string>

namespace zephyrkv {

// Reads an SSTable file.  Parses footer, caches index block and filter
// in memory, reads data blocks on demand.
class SSTableReader {
public:
    ~SSTableReader();

    SSTableReader(const SSTableReader&) = delete;
    SSTableReader& operator=(const SSTableReader&) = delete;

    // Open an SSTable file.  On success *reader is set.
    static Status Open(const std::string& filename, SSTableReader** reader);

    // Point lookup.
    Status Get(const std::string& key, std::string* value) const;

    // Exposed for diagnostics and regression tests.
    bool IsMemoryMapped() const { return mapped_data_ != nullptr; }

    // Bloom-filter probe using the logical lookup key supplied by the caller.
    bool KeyMayMatch(const std::string& key) const;

    // Seek to the first entry >= `target`. `filter_key` is used for the Bloom
    // filter and may differ from the on-disk key ordering key.
    Status GetFirstGreaterOrEqual(const std::string& target,
                                  const std::string& filter_key,
                                  std::string* key,
                                  std::string* value) const;

    // Iterator over the entire SSTable (data blocks in order).
    // Caller owns the returned iterator.
    class TableIterator {
    public:
        TableIterator(const SSTableReader* reader);

        bool Valid() const { return valid_; }
        void SeekToFirst();
        void Seek(const std::string& target);
        void Next();

        const std::string& key() const { return current_key_; }
        const std::string& value() const { return current_value_; }

    private:
        void LoadDataBlock(const BlockHandle& handle);
        void AdvanceDataBlock();

        const SSTableReader* reader_;
        std::unique_ptr<Block::Iterator> index_iter_;
        std::unique_ptr<Block> data_block_;
        std::unique_ptr<Block::Iterator> data_iter_;
        bool valid_;
        std::string current_key_;
        std::string current_value_;
    };

private:
    SSTableReader() = default;

    bool TryEnableMmap();
    Status ReadBytes(uint64_t offset, size_t size, char* dst) const;
    Status ReadBlock(const BlockHandle& handle, std::string* data) const;

    unique_file_t file_;
    uint64_t file_size_ = 0;
    std::string filename_;
    const char* mapped_data_ = nullptr;
    size_t mapped_size_ = 0;

    Footer footer_;
    std::unique_ptr<Block> index_block_;
    std::string filter_data_;
    BloomFilter bloom_;
};

}  // namespace zephyrkv
