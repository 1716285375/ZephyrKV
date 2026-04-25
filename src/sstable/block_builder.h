#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace zephyrkv {

// Builds a single data/index block with prefix-compressed keys and
// periodic restart points for binary search.
class BlockBuilder {
public:
    explicit BlockBuilder(int restart_interval = 16);

    BlockBuilder(const BlockBuilder&) = delete;
    BlockBuilder& operator=(const BlockBuilder&) = delete;

    // Add a key-value pair.  Keys must be added in sorted order.
    void Add(const std::string& key, const std::string& value);

    // Finalise the block: append restart-point array + count.
    // Returns the serialised block content (without the trailing
    // CRC + compression-type footer — caller adds those).
    std::string Finish();

    // Approximate current size (for deciding when to flush).
    size_t EstimatedSize() const;

    // Reset for reuse.
    void Reset();

    bool empty() const { return counter_ == 0 && restarts_.size() <= 1; }

private:
    std::string buffer_;
    std::vector<uint32_t> restarts_;
    std::string last_key_;
    int counter_;            // entries since last restart point
    int restart_interval_;
    bool finished_;
};

}  // namespace zephyrkv
