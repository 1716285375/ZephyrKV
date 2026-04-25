#include "compaction/merger.h"

namespace zephyrkv {

MergingIterator::MergingIterator(std::vector<SSTableReader*> readers)
    : readers_(std::move(readers)) {
    iters_.reserve(readers_.size());
    for (auto* r : readers_) {
        iters_.push_back(std::make_unique<SSTableReader::TableIterator>(r));
    }
}

MergingIterator::~MergingIterator() {
    // Readers are NOT owned — they come from the table cache.
}

void MergingIterator::SeekToFirst() {
    // Clear heap.
    while (!heap_.empty()) heap_.pop();

    for (size_t i = 0; i < iters_.size(); ++i) {
        iters_[i]->SeekToFirst();
        if (iters_[i]->Valid()) {
            Advance(static_cast<int>(i));
        }
    }

    if (!heap_.empty()) {
        HeapEntry top = heap_.top();
        heap_.pop();
        current_key_   = std::move(top.key);
        current_value_ = std::move(top.value);
        valid_ = true;

        // Push the next entry from the same iterator.
        iters_[top.index]->Next();
        if (iters_[top.index]->Valid()) {
            Advance(top.index);
        }
    } else {
        valid_ = false;
    }
}

bool MergingIterator::Valid() const { return valid_; }

void MergingIterator::Next() {
    if (!valid_) return;

    if (!heap_.empty()) {
        HeapEntry top = heap_.top();
        heap_.pop();
        current_key_   = std::move(top.key);
        current_value_ = std::move(top.value);
        valid_ = true;

        iters_[top.index]->Next();
        if (iters_[top.index]->Valid()) {
            Advance(top.index);
        }
    } else {
        valid_ = false;
    }
}

void MergingIterator::Advance(int idx) {
    HeapEntry e;
    e.key   = iters_[idx]->key();
    e.value = iters_[idx]->value();
    e.index = idx;
    heap_.push(std::move(e));
}

}  // namespace zephyrkv
