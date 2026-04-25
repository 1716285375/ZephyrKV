#include "wal/wal_writer.h"
#include "util/coding.h"
#include "util/crc32.h"
#include <cassert>
#include <cerrno>
#include <cstring>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace zephyrkv {

WalWriter::WalWriter(unique_file_t file, size_t block_size)
    : file_(std::move(file)), block_size_(block_size), block_offset_(0) {
    assert(file_.get());
}

Status WalWriter::AddRecord(const std::string& data) {
    const char* ptr = data.data();
    size_t left = data.size();
    bool begin = true;

    do {
        size_t avail = block_size_ - block_offset_;

        // If the remaining space in the block can't even hold a header,
        // pad the rest with zeros and start a new block.
        if (avail < static_cast<size_t>(kHeaderSize)) {
            if (avail > 0) {
                // Fill trailer with zeros.
                static const char zeros[kHeaderSize] = {0};
                if (std::fwrite(zeros, 1, avail, file_.get()) != avail) {
                    return Status::IOError("WAL write trailer failed");
                }
            }
            block_offset_ = 0;
            avail = block_size_;
        }

        size_t fragment_length = avail - kHeaderSize;
        if (fragment_length > left)
            fragment_length = left;

        RecordType type;
        bool end = (left == fragment_length);
        if (begin && end) {
            type = kFullType;
        } else if (begin) {
            type = kFirstType;
        } else if (end) {
            type = kLastType;
        } else {
            type = kMiddleType;
        }

        Status s = EmitPhysicalRecord(type, ptr, fragment_length);
        if (!s.ok())
            return s;

        ptr += fragment_length;
        left -= fragment_length;
        begin = false;
    } while (left > 0);

    return Status::OK();
}

Status WalWriter::EmitPhysicalRecord(RecordType type, const char* data, size_t length) {
    assert(length <= 0xFFFF); // fits in 2 bytes
    assert(block_offset_ + kHeaderSize + length <= block_size_);

    // Header: CRC(4) + Length(2) + Type(1)
    char header[kHeaderSize];

    // Length (little-endian 16-bit)
    header[4] = static_cast<char>(length & 0xFF);
    header[5] = static_cast<char>(length >> 8);
    header[6] = static_cast<char>(type);

    // CRC covers type + data.
    uint32_t crc = crc32c::Value(&header[6], 1); // type byte
    crc = crc32c::Extend(crc, data, length);
    crc = crc32c::Mask(crc);
    EncodeFixed32(header, crc);

    // Write header + data.
    if (std::fwrite(header, 1, kHeaderSize, file_.get()) != kHeaderSize) {
        return Status::IOError("WAL write header failed");
    }
    if (length > 0 && std::fwrite(data, 1, length, file_.get()) != length) {
        return Status::IOError("WAL write data failed");
    }

    block_offset_ += kHeaderSize + length;
    return Status::OK();
}

Status WalWriter::Flush() {
    if (std::fflush(file_.get()) != 0) {
        return Status::IOError("fflush failed");
    }
    return Status::OK();
}

Status WalWriter::Sync() {
    Status s = Flush();
    if (!s.ok()) {
        return s;
    }
#ifndef _WIN32
    int fd = fileno(file_.get());
    if (fdatasync(fd) != 0) {
        return Status::IOError(std::string("fdatasync: ") + std::strerror(errno));
    }
#endif
    return Status::OK();
}

} // namespace zephyrkv
