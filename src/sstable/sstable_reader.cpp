#include "sstable/sstable_reader.h"
#include "util/coding.h"
#include "util/crc32.h"
#include <cassert>
#include <cstring>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace zephyrkv {

// ---------- SSTableReader ----------

SSTableReader::~SSTableReader() {
#if defined(__unix__) || defined(__APPLE__)
    if (mapped_data_ != nullptr) {
        ::munmap(const_cast<char*>(mapped_data_), mapped_size_);
        mapped_data_ = nullptr;
        mapped_size_ = 0;
    }
#endif
}

Status SSTableReader::Open(const std::string& filename,
                            SSTableReader** reader) {
    *reader = nullptr;
    // Open the file under an RAII handle so we don't leak on the early
    // return paths below.  Ownership transfers to SSTableReader on success.
    unique_file_t fh = OpenFile(filename, "rb");
    if (!fh) return Status::IOError("cannot open " + filename);

    // Determine file size.
    std::fseek(fh.get(), 0, SEEK_END);
    long fsize = std::ftell(fh.get());
    if (fsize < static_cast<long>(Footer::kEncodedLength)) {
        return Status::Corruption("file too small for SSTable");
    }

    auto* r = new SSTableReader();
    r->file_ = std::move(fh);
    r->file_size_ = static_cast<uint64_t>(fsize);
    r->filename_ = filename;
    r->TryEnableMmap();

    char footer_buf[Footer::kEncodedLength];
    Status s = r->ReadBytes(r->file_size_ - Footer::kEncodedLength,
                            Footer::kEncodedLength,
                            footer_buf);
    if (!s.ok()) { delete r; return s; }

    s = r->footer_.DecodeFrom(footer_buf, Footer::kEncodedLength);
    if (!s.ok()) { delete r; return s; }

    // Read and parse index block.
    std::string index_data;
    s = r->ReadBlock(r->footer_.index_handle, &index_data);
    if (!s.ok()) { delete r; return s; }
    r->index_block_ = std::make_unique<Block>(std::move(index_data));

    // Read filter block.
    std::string filter_raw;
    s = r->ReadBlock(r->footer_.filter_handle, &filter_raw);
    if (!s.ok()) { delete r; return s; }
    r->filter_data_ = std::move(filter_raw);

    *reader = r;
    return Status::OK();
}

bool SSTableReader::TryEnableMmap() {
#if defined(__unix__) || defined(__APPLE__)
    if (!file_ || file_size_ == 0) {
        return false;
    }

    int fd = ::fileno(file_.get());
    if (fd < 0) {
        return false;
    }

    void* mapping = ::mmap(nullptr,
                           static_cast<size_t>(file_size_),
                           PROT_READ,
                           MAP_PRIVATE,
                           fd,
                           0);
    if (mapping == MAP_FAILED) {
        return false;
    }

    mapped_data_ = static_cast<const char*>(mapping);
    mapped_size_ = static_cast<size_t>(file_size_);
    return true;
#else
    return false;
#endif
}

Status SSTableReader::ReadBytes(uint64_t offset,
                                size_t size,
                                char* dst) const {
    if (offset > file_size_ || size > file_size_ - offset) {
        return Status::Corruption("block exceeds SSTable size");
    }

    if (size == 0) {
        return Status::OK();
    }

    if (mapped_data_ != nullptr) {
        std::memcpy(dst, mapped_data_ + offset, size);
        return Status::OK();
    }

    if (std::fseek(file_.get(), static_cast<long>(offset), SEEK_SET) != 0) {
        return Status::IOError("cannot seek SSTable");
    }
    if (std::fread(dst, 1, size, file_.get()) != size) {
        return Status::IOError("cannot read SSTable bytes");
    }
    return Status::OK();
}

Status SSTableReader::ReadBlock(const BlockHandle& handle,
                                 std::string* data) const {
    // Read block_data + 5-byte trailer (CRC4 + type1).
    size_t total = static_cast<size_t>(handle.size) + 5;
    std::string buf(total, '\0');
    Status s = ReadBytes(handle.offset, total, buf.data());
    if (!s.ok()) return s;

    // Verify CRC.
    const char* trailer = buf.data() + handle.size;
    uint32_t expected_crc = crc32c::Unmask(DecodeFixed32(trailer));
    uint32_t actual_crc = crc32c::Value(buf.data(), handle.size);
    if (expected_crc != actual_crc) {
        return Status::Corruption("block CRC mismatch");
    }

    data->assign(buf.data(), static_cast<size_t>(handle.size));
    return Status::OK();
}

bool SSTableReader::KeyMayMatch(const std::string& key) const {
    return filter_data_.empty() || bloom_.KeyMayMatch(key, filter_data_);
}

Status SSTableReader::GetFirstGreaterOrEqual(const std::string& target,
                                             const std::string& filter_key,
                                             std::string* key,
                                             std::string* value) const {
    if (!KeyMayMatch(filter_key)) {
        return Status::NotFound("bloom filter negative");
    }

    Block::Iterator index_iter(index_block_.get());
    index_iter.Seek(target);
    if (!index_iter.Valid()) {
        return Status::NotFound(filter_key);
    }

    BlockHandle handle;
    {
        const std::string& hv = index_iter.value();
        const char* p = hv.data();
        Status s = handle.DecodeFrom(&p, hv.data() + hv.size());
        if (!s.ok()) return s;
    }

    std::string block_data;
    Status s = ReadBlock(handle, &block_data);
    if (!s.ok()) return s;

    Block block(std::move(block_data));
    Block::Iterator data_iter(&block);
    data_iter.Seek(target);
    if (!data_iter.Valid()) {
        index_iter.Next();
        if (!index_iter.Valid()) {
            return Status::NotFound(filter_key);
        }

        const std::string& next_hv = index_iter.value();
        const char* next_p = next_hv.data();
        Status s = handle.DecodeFrom(&next_p, next_hv.data() + next_hv.size());
        if (!s.ok()) return s;

        s = ReadBlock(handle, &block_data);
        if (!s.ok()) return s;

        Block next_block(std::move(block_data));
        Block::Iterator next_iter(&next_block);
        next_iter.SeekToFirst();
        if (!next_iter.Valid()) {
            return Status::NotFound(filter_key);
        }
        *key = next_iter.key();
        *value = next_iter.value();
        return Status::OK();
    }

    *key = data_iter.key();
    *value = data_iter.value();
    return Status::OK();
}

Status SSTableReader::Get(const std::string& key, std::string* value) const {
    // 1. Check bloom filter.
    if (!KeyMayMatch(key)) {
        return Status::NotFound("bloom filter negative");
    }

    // 2. Search index block for the data block that may contain key.
    Block::Iterator index_iter(index_block_.get());
    index_iter.Seek(key);
    if (!index_iter.Valid()) {
        return Status::NotFound(key);
    }

    // Decode the BlockHandle stored as the index entry's value.
    BlockHandle handle;
    {
        const std::string& hv = index_iter.value();
        const char* p = hv.data();
        Status s = handle.DecodeFrom(&p, hv.data() + hv.size());
        if (!s.ok()) return s;
    }

    // 3. Read the data block and search within it.
    std::string block_data;
    Status s = ReadBlock(handle, &block_data);
    if (!s.ok()) return s;

    Block block(std::move(block_data));
    Block::Iterator data_iter(&block);
    data_iter.Seek(key);
    if (data_iter.Valid() && data_iter.key() == key) {
        *value = data_iter.value();
        return Status::OK();
    }
    return Status::NotFound(key);
}

// ---------- TableIterator ----------

SSTableReader::TableIterator::TableIterator(const SSTableReader* reader)
    : reader_(reader), valid_(false) {
    index_iter_ = std::make_unique<Block::Iterator>(reader_->index_block_.get());
}

void SSTableReader::TableIterator::SeekToFirst() {
    index_iter_->SeekToFirst();
    if (index_iter_->Valid()) {
        BlockHandle handle;
        const std::string& hv = index_iter_->value();
        const char* p = hv.data();
        handle.DecodeFrom(&p, hv.data() + hv.size());
        LoadDataBlock(handle);
    } else {
        valid_ = false;
    }
}

void SSTableReader::TableIterator::Seek(const std::string& target) {
    index_iter_->Seek(target);
    if (index_iter_->Valid()) {
        BlockHandle handle;
        const std::string& hv = index_iter_->value();
        const char* p = hv.data();
        handle.DecodeFrom(&p, hv.data() + hv.size());
        LoadDataBlock(handle);
        data_iter_->Seek(target);
        if (data_iter_->Valid()) {
            current_key_ = data_iter_->key();
            current_value_ = data_iter_->value();
            valid_ = true;
        } else {
            AdvanceDataBlock();
        }
    } else {
        valid_ = false;
    }
}

void SSTableReader::TableIterator::Next() {
    assert(valid_);
    data_iter_->Next();
    if (data_iter_->Valid()) {
        current_key_ = data_iter_->key();
        current_value_ = data_iter_->value();
    } else {
        AdvanceDataBlock();
    }
}

void SSTableReader::TableIterator::LoadDataBlock(const BlockHandle& handle) {
    std::string block_data;
    Status s = reader_->ReadBlock(handle, &block_data);
    if (!s.ok()) { valid_ = false; return; }
    data_block_ = std::make_unique<Block>(std::move(block_data));
    data_iter_ = std::make_unique<Block::Iterator>(data_block_.get());
    data_iter_->SeekToFirst();
    if (data_iter_->Valid()) {
        current_key_ = data_iter_->key();
        current_value_ = data_iter_->value();
        valid_ = true;
    } else {
        valid_ = false;
    }
}

void SSTableReader::TableIterator::AdvanceDataBlock() {
    index_iter_->Next();
    if (index_iter_->Valid()) {
        BlockHandle handle;
        const std::string& hv = index_iter_->value();
        const char* p = hv.data();
        handle.DecodeFrom(&p, hv.data() + hv.size());
        LoadDataBlock(handle);
    } else {
        valid_ = false;
    }
}

}  // namespace zephyrkv
