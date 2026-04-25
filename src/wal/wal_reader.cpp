#include "wal/wal_reader.h"
#include "wal/wal_writer.h"  // RecordType, kHeaderSize
#include "util/coding.h"
#include "util/crc32.h"
#include <cassert>
#include <cstring>

namespace zephyrkv {

WalReader::WalReader(unique_file_t file, size_t block_size)
    : file_(std::move(file)),
      block_size_(block_size),
      block_offset_(0),
      eof_(false) {
    assert(file_);
    backing_store_.resize(block_size_);
}

Status WalReader::ReadRecord(std::string* record) {
    record->clear();
    bool in_fragmented_record = false;

    while (true) {
        std::string fragment;
        unsigned int record_type = ReadPhysicalRecord(&fragment);

        switch (record_type) {
            case kFullType:
                if (in_fragmented_record) {
                    return Status::Corruption(
                        "partial record without end before new full record");
                }
                *record = std::move(fragment);
                return Status::OK();

            case kFirstType:
                if (in_fragmented_record) {
                    return Status::Corruption(
                        "partial record without end before new first record");
                }
                *record = std::move(fragment);
                in_fragmented_record = true;
                break;

            case kMiddleType:
                if (!in_fragmented_record) {
                    return Status::Corruption(
                        "missing first fragment before middle");
                }
                record->append(fragment);
                break;

            case kLastType:
                if (!in_fragmented_record) {
                    return Status::Corruption(
                        "missing first fragment before last");
                }
                record->append(fragment);
                return Status::OK();

            case kZeroType:
                if (in_fragmented_record) {
                    return Status::Corruption(
                        "partial record at end of file");
                }
                return Status::NotFound("EOF");

            default:
                return Status::Corruption(
                    "unknown record type: " + std::to_string(record_type));
        }
    }
}

unsigned int WalReader::ReadPhysicalRecord(std::string* fragment) {
    while (true) {
        // If less than a header remains in the current block, skip to
        // the next block boundary.  The writer zero-padded the trailer.
        if (block_offset_ + kHeaderSize > block_size_) {
            block_offset_ = block_size_;
        }

        // Read the next full block when we've consumed the current one.
        if (block_offset_ >= block_size_) {
            if (eof_) return kZeroType;
            size_t n = std::fread(&backing_store_[0], 1, block_size_,
                                  file_.get());
            if (n < block_size_) {
                eof_ = true;
                if (n == 0) return kZeroType;
                std::memset(&backing_store_[n], 0, block_size_ - n);
            }
            block_offset_ = 0;
        }

        // Parse header at current offset.
        const char* header = backing_store_.data() + block_offset_;
        uint32_t expected_crc = DecodeFixed32(header);
        uint16_t length = static_cast<uint16_t>(
            static_cast<uint8_t>(header[4]) |
            (static_cast<uint8_t>(header[5]) << 8));
        uint8_t type = static_cast<uint8_t>(header[6]);

        // Zero type + zero length = trailer padding — advance to next block.
        if (type == kZeroType && length == 0) {
            block_offset_ = block_size_;
            continue;
        }

        // Sanity: does the record fit within this block?
        if (block_offset_ + kHeaderSize + length > block_size_) {
            block_offset_ = block_size_;
            return kZeroType;
        }

        // Verify CRC (covers type byte + data).
        const char* data = header + kHeaderSize;
        uint32_t actual_crc = crc32c::Value(&header[6], 1);
        actual_crc = crc32c::Extend(actual_crc, data, length);
        actual_crc = crc32c::Mask(actual_crc);

        if (actual_crc != expected_crc) {
            block_offset_ += kHeaderSize + length;
            return kZeroType;
        }

        fragment->assign(data, length);
        block_offset_ += kHeaderSize + length;
        return type;
    }
}

}  // namespace zephyrkv
