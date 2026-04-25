#include "sstable/block.h"
#include "util/coding.h"
#include <algorithm>
#include <cassert>

namespace zephyrkv {

// ---------- Block ----------

Block::Block(std::string data) : data_(std::move(data)) {
    if (data_.size() < sizeof(uint32_t)) {
        // Degenerate block — no restarts.
        restart_offset_ = 0;
        return;
    }
    uint32_t num_restarts = DecodeFixed32(
        data_.data() + data_.size() - sizeof(uint32_t));
    restart_offset_ = static_cast<uint32_t>(
        data_.size() - (num_restarts + 1) * sizeof(uint32_t));
}

uint32_t Block::NumRestarts() const {
    if (data_.size() < sizeof(uint32_t)) return 0;
    return DecodeFixed32(data_.data() + data_.size() - sizeof(uint32_t));
}

uint32_t Block::RestartOffset(uint32_t index) const {
    return DecodeFixed32(data_.data() + restart_offset_ + index * sizeof(uint32_t));
}

// ---------- Block::Iterator ----------

Block::Iterator::Iterator(const Block* block)
    : block_(block), offset_(0), valid_(false) {}

void Block::Iterator::SeekToFirst() {
    offset_ = 0;
    key_.clear();
    ParseEntry(offset_);
}

void Block::Iterator::SeekToRestartPoint(uint32_t index) {
    offset_ = block_->RestartOffset(index);
    key_.clear();  // restart points have shared == 0
}

void Block::Iterator::Next() {
    assert(valid_);
    ParseEntry(offset_);
}

void Block::Iterator::ParseEntry(size_t off) {
    if (off >= block_->restart_offset_) {
        valid_ = false;
        return;
    }

    const char* p = block_->data_.data() + off;
    const char* limit = block_->data_.data() + block_->restart_offset_;

    uint32_t shared = 0, non_shared = 0, value_len = 0;
    if (!GetVarint32(&p, limit, &shared)) { valid_ = false; return; }
    if (!GetVarint32(&p, limit, &non_shared)) { valid_ = false; return; }
    if (!GetVarint32(&p, limit, &value_len)) { valid_ = false; return; }

    if (p + non_shared + value_len > limit) { valid_ = false; return; }

    // Reconstruct the full key from prefix compression.
    key_.resize(shared);
    key_.append(p, non_shared);
    p += non_shared;

    value_.assign(p, value_len);
    p += value_len;

    offset_ = static_cast<size_t>(p - block_->data_.data());
    valid_ = true;
}

void Block::Iterator::Seek(const std::string& target) {
    uint32_t num_restarts = block_->NumRestarts();
    if (num_restarts == 0) { valid_ = false; return; }

    // Binary search over restart points.
    uint32_t lo = 0, hi = num_restarts - 1;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo + 1) / 2;
        SeekToRestartPoint(mid);
        ParseEntry(offset_);
        if (!valid_) { hi = mid - 1; continue; }
        if (key_ < target) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }

    // Linear scan from the chosen restart point.
    SeekToRestartPoint(lo);
    key_.clear();
    ParseEntry(offset_);
    while (valid_ && key_ < target) {
        Next();
    }
}

}  // namespace zephyrkv
