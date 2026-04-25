#pragma once

#include "lsm/status.h"
#include "util/file_handle.h"
#include <cstddef>
#include <cstdint>
#include <string>

namespace zephyrkv {

// WAL record types.
enum RecordType : uint8_t {
    kZeroType = 0, // reserved for pre-allocated blocks
    kFullType = 1,
    kFirstType = 2,
    kMiddleType = 3,
    kLastType = 4,
};

// Record header: CRC(4) + Length(2) + Type(1) = 7 bytes.
constexpr int kHeaderSize = 7;

// Default WAL block size: 32 KB.
constexpr size_t kDefaultBlockSize = 32 * 1024;

// Writes records to a WAL file, splitting across fixed-size blocks.
class WalWriter {
public:
    // Takes ownership of the file handle.  block_size is typically 32 KB.
    // The file is closed automatically when the WalWriter is destroyed.
    explicit WalWriter(unique_file_t file, size_t block_size = kDefaultBlockSize);

    WalWriter(const WalWriter&) = delete;
    WalWriter& operator=(const WalWriter&) = delete;

    // Append a logical record (may be split across blocks).
    Status AddRecord(const std::string& data);

    // Flush libc buffers so the data reaches the kernel page cache even when
    // sync=false. This keeps async WAL writes recoverable across abrupt exits.
    Status Flush();

    // Flush OS buffer to disk.
    Status Sync();

private:
    Status EmitPhysicalRecord(RecordType type, const char* data, size_t length);

    unique_file_t file_;
    size_t block_size_;
    size_t block_offset_; // bytes written in the current block
};

} // namespace zephyrkv
