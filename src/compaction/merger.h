#pragma once

#include "memtable/memtable.h"  // InternalKeyCompare
#include "sstable/sstable_reader.h"
#include <memory>
#include <queue>
#include <string>
#include <vector>

namespace zephyrkv {

// A MergingIterator merges multiple sorted SSTable iterators into a single
// sorted stream.  For duplicate user_keys it yields all versions so the
// caller can decide which to keep.
class MergingIterator {
public:
    // Takes ownership of the readers.  Each reader must be heap-allocated.
    explicit MergingIterator(std::vector<SSTableReader*> readers);
    ~MergingIterator();

    MergingIterator(const MergingIterator&) = delete;
    MergingIterator& operator=(const MergingIterator&) = delete;

    void SeekToFirst();
    bool Valid() const;
    void Next();

    const std::string& key() const   { return current_key_; }
    const std::string& value() const { return current_value_; }

private:
    struct HeapEntry {
        std::string key;
        std::string value;
        int index;  // which child iterator produced this entry

        // Min-heap ordered by InternalKeyComparator (user_key ASC, seq DESC).
        // For identical internal keys, lower index (newer file) wins.
        bool operator>(const HeapEntry& o) const {
            int cmp = InternalKeyCompare(key, o.key);
            if (cmp != 0) return cmp > 0;
            return index > o.index;
        }
    };

    void Advance(int idx);

    std::vector<SSTableReader*> readers_;
    std::vector<std::unique_ptr<SSTableReader::TableIterator>> iters_;
    std::priority_queue<HeapEntry, std::vector<HeapEntry>,
                        std::greater<HeapEntry>> heap_;

    std::string current_key_;
    std::string current_value_;
    bool valid_ = false;
};

}  // namespace zephyrkv
