#include "sstable/sstable_builder.h"
#include "util/coding.h"
#include "util/crc32.h"
#include <cassert>

namespace zephyrkv {

// ---------- BlockHandle ----------

void BlockHandle::EncodeTo(std::string* dst) const {
    PutVarint64(dst, offset);
    PutVarint64(dst, size);
}

Status BlockHandle::DecodeFrom(const char** input, const char* limit) {
    if (!GetVarint64(input, limit, &offset)) {
        return Status::Corruption("bad block handle offset");
    }
    if (!GetVarint64(input, limit, &size)) {
        return Status::Corruption("bad block handle size");
    }
    return Status::OK();
}

// ---------- Footer ----------

void Footer::EncodeTo(std::string* dst) const {
    size_t start = dst->size();
    index_handle.EncodeTo(dst);
    filter_handle.EncodeTo(dst);
    // Pad to kEncodedLength - 8 (magic takes last 8 bytes).
    dst->resize(start + kEncodedLength - 8, '\0');
    PutFixed64(dst, kMagicNumber);
}

Status Footer::DecodeFrom(const char* data, size_t n) {
    if (n < kEncodedLength) {
        return Status::Corruption("footer too short");
    }
    const char* magic_ptr = data + kEncodedLength - 8;
    uint64_t magic = DecodeFixed64(magic_ptr);
    if (magic != kMagicNumber) {
        return Status::Corruption("bad magic number in footer");
    }
    const char* p = data;
    const char* limit = magic_ptr;
    Status s = index_handle.DecodeFrom(&p, limit);
    if (!s.ok()) return s;
    s = filter_handle.DecodeFrom(&p, limit);
    return s;
}

// ---------- SSTableBuilder ----------

SSTableBuilder::SSTableBuilder(const Options& options, unique_file_t file)
    : options_(options),
      file_(std::move(file)),
      offset_(0),
      num_entries_(0),
      closed_(false),
      data_block_(options.block_restart_interval),
      index_block_(1),  // index block: no prefix compression
      pending_index_entry_(false),
      bloom_(options.bloom_bits_per_key) {
    assert(file_);
}

Status SSTableBuilder::Add(const std::string& key, const std::string& value) {
    return AddWithFilterKey(key, value, key);
}

Status SSTableBuilder::AddWithFilterKey(const std::string& key,
                                        const std::string& value,
                                        const std::string& filter_key) {
    assert(!closed_);
    assert(last_key_.empty() || key >= last_key_);

    // If a data block was just flushed, write its index entry now that we
    // know the first key of the *next* block (used as separator).
    if (pending_index_entry_) {
        // Use last_key_ (max key of the flushed block) as the index key.
        std::string handle_encoding;
        pending_handle_.EncodeTo(&handle_encoding);
        index_block_.Add(last_key_, handle_encoding);
        pending_index_entry_ = false;
    }

    // Collect key for the bloom filter.
    filter_keys_.push_back(filter_key);

    data_block_.Add(key, value);
    last_key_ = key;
    ++num_entries_;

    if (data_block_.EstimatedSize() >= options_.block_size) {
        return FlushDataBlock();
    }
    return Status::OK();
}

Status SSTableBuilder::FlushDataBlock() {
    if (data_block_.empty()) return Status::OK();
    Status s = WriteBlock(&data_block_, &pending_handle_);
    if (s.ok()) {
        pending_index_entry_ = true;
        std::fflush(file_.get());
    }
    return s;
}

Status SSTableBuilder::WriteBlock(BlockBuilder* block, BlockHandle* handle) {
    std::string raw = block->Finish();
    Status s = WriteRawBlock(raw, handle);
    block->Reset();
    return s;
}

Status SSTableBuilder::WriteRawBlock(const std::string& data,
                                      BlockHandle* handle) {
    handle->offset = offset_;
    handle->size = data.size();

    // Write block data.
    if (std::fwrite(data.data(), 1, data.size(), file_.get()) != data.size()) {
        return Status::IOError("SSTable block write failed");
    }

    // Write 5-byte trailer: CRC(4) + type(1).
    uint32_t crc = crc32c::Value(data.data(), data.size());
    crc = crc32c::Mask(crc);
    char trailer[5];
    EncodeFixed32(trailer, crc);
    trailer[4] = 0;  // no compression
    if (std::fwrite(trailer, 1, 5, file_.get()) != 5) {
        return Status::IOError("SSTable trailer write failed");
    }

    offset_ += data.size() + 5;
    return Status::OK();
}

Status SSTableBuilder::Finish() {
    assert(!closed_);
    closed_ = true;

    // 1. Flush the last data block.
    Status s = FlushDataBlock();
    if (!s.ok()) return s;

    // 2. Write the filter block (bloom filter for all keys).
    BlockHandle filter_handle;
    if (!filter_keys_.empty()) {
        filter_data_ = bloom_.CreateFilter(filter_keys_);
    }
    s = WriteRawBlock(filter_data_, &filter_handle);
    if (!s.ok()) return s;

    // 3. Write the last pending index entry.
    if (pending_index_entry_) {
        std::string handle_encoding;
        pending_handle_.EncodeTo(&handle_encoding);
        index_block_.Add(last_key_, handle_encoding);
        pending_index_entry_ = false;
    }

    // 4. Write the index block.
    BlockHandle index_handle;
    s = WriteBlock(&index_block_, &index_handle);
    if (!s.ok()) return s;

    // 5. Write the footer.
    Footer footer;
    footer.index_handle = index_handle;
    footer.filter_handle = filter_handle;
    std::string footer_encoding;
    footer.EncodeTo(&footer_encoding);
    if (std::fwrite(footer_encoding.data(), 1, footer_encoding.size(),
                    file_.get()) != footer_encoding.size()) {
        return Status::IOError("SSTable footer write failed");
    }
    offset_ += footer_encoding.size();

    return Status::OK();
}

}  // namespace zephyrkv
