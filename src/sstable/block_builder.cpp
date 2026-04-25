#include "sstable/block_builder.h"
#include "util/coding.h"
#include <cassert>

namespace zephyrkv {

BlockBuilder::BlockBuilder(int restart_interval)
    : counter_(0), restart_interval_(restart_interval), finished_(false) {
    restarts_.push_back(0);  // first restart point at offset 0
}

void BlockBuilder::Add(const std::string& key, const std::string& value) {
    assert(!finished_);
    assert(last_key_.empty() || key >= last_key_);

    size_t shared = 0;
    if (counter_ < restart_interval_) {
        // Compute shared prefix length with the previous key.
        size_t min_len = std::min(last_key_.size(), key.size());
        while (shared < min_len && last_key_[shared] == key[shared]) {
            ++shared;
        }
    } else {
        // Restart point: no prefix compression.
        restarts_.push_back(static_cast<uint32_t>(buffer_.size()));
        counter_ = 0;
    }

    size_t non_shared = key.size() - shared;

    // Encode: shared_len | non_shared_len | value_len | key_delta | value
    PutVarint32(&buffer_, static_cast<uint32_t>(shared));
    PutVarint32(&buffer_, static_cast<uint32_t>(non_shared));
    PutVarint32(&buffer_, static_cast<uint32_t>(value.size()));
    buffer_.append(key.data() + shared, non_shared);
    buffer_.append(value);

    last_key_ = key;
    ++counter_;
}

std::string BlockBuilder::Finish() {
    // Append restart offsets and their count.
    for (uint32_t offset : restarts_) {
        PutFixed32(&buffer_, offset);
    }
    PutFixed32(&buffer_, static_cast<uint32_t>(restarts_.size()));
    finished_ = true;
    return buffer_;
}

size_t BlockBuilder::EstimatedSize() const {
    return buffer_.size()
         + restarts_.size() * sizeof(uint32_t)
         + sizeof(uint32_t);  // num_restarts
}

void BlockBuilder::Reset() {
    buffer_.clear();
    restarts_.clear();
    restarts_.push_back(0);
    last_key_.clear();
    counter_ = 0;
    finished_ = false;
}

}  // namespace zephyrkv
