#pragma once

#include "filter/bloom_filter.h"
#include "lsm/options.h"
#include "lsm/status.h"
#include "sstable/block_builder.h"
#include "util/file_handle.h"
#include <cstdint>
#include <string>
#include <vector>

namespace zephyrkv {

// A BlockHandle stores the offset and size of a block within an SSTable.
struct BlockHandle {
    uint64_t offset = 0;
    uint64_t size = 0;

    void EncodeTo(std::string* dst) const;
    Status DecodeFrom(const char** input, const char* limit);
};

// Footer sits at the end of every SSTable file (fixed 48 bytes).
struct Footer {
    static constexpr uint64_t kMagicNumber = 0x5A657068794B5621ULL;  // "ZephyKV!"
    static constexpr size_t kEncodedLength = 48;

    BlockHandle index_handle;
    BlockHandle filter_handle;

    void EncodeTo(std::string* dst) const;
    Status DecodeFrom(const char* data, size_t n);
};

// Builds an SSTable file from a stream of sorted key-value pairs.
class SSTableBuilder {
public:
    // Takes ownership of the file handle; it is closed with the builder.
    SSTableBuilder(const Options& options, unique_file_t file);

    SSTableBuilder(const SSTableBuilder&) = delete;
    SSTableBuilder& operator=(const SSTableBuilder&) = delete;

    // Add a key-value pair.  Keys MUST be added in sorted order.
    Status Add(const std::string& key, const std::string& value);

    // Add a key-value pair while recording a separate key for the Bloom filter.
    // Used by the DB layer, which stores internal keys in the table but wants
    // the filter to operate on user keys.
    Status AddWithFilterKey(const std::string& key, const std::string& value,
                            const std::string& filter_key);

    // Finalise the SSTable (write filter, index, footer).
    Status Finish();

    // Number of entries added so far.
    uint64_t NumEntries() const { return num_entries_; }

    // Approximate file size so far.
    uint64_t FileSize() const { return offset_; }

private:
    Status FlushDataBlock();
    Status WriteBlock(BlockBuilder* block, BlockHandle* handle);
    Status WriteRawBlock(const std::string& data, BlockHandle* handle);

    Options options_;
    unique_file_t file_;
    uint64_t offset_;
    uint64_t num_entries_;
    bool closed_;

    BlockBuilder data_block_;
    BlockBuilder index_block_;

    std::string last_key_;            // last key added to data block
    bool pending_index_entry_;        // need to emit index entry for prev block
    BlockHandle pending_handle_;      // handle of the just-flushed data block

    BloomFilter bloom_;
    std::vector<std::string> filter_keys_;  // keys in current data block
    std::string filter_data_;               // accumulated filter
};

}  // namespace zephyrkv
