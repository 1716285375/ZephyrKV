#pragma once

#include "lsm/status.h"
#include "util/file_handle.h"
#include <cstddef>
#include <string>

namespace zephyrkv {

// Reads records from a WAL file, reassembling fragments that span blocks.
class WalReader {
public:
    // Takes ownership of the file handle; it is closed with the reader.
    explicit WalReader(unique_file_t file, size_t block_size = 32 * 1024);

    WalReader(const WalReader&) = delete;
    WalReader& operator=(const WalReader&) = delete;

    // Read the next logical record.
    // Returns OK + record, NotFound at EOF, Corruption on bad CRC / format.
    Status ReadRecord(std::string* record);

private:
    // Read one physical record header + data.  Returns the RecordType,
    // fills *fragment.  Returns kZeroType on EOF or short read.
    unsigned int ReadPhysicalRecord(std::string* fragment);

    unique_file_t file_;
    size_t block_size_;
    size_t block_offset_;
    std::string backing_store_;  // read buffer (one block)
    bool eof_;
};

}  // namespace zephyrkv
