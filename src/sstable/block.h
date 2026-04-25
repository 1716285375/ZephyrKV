#pragma once

#include "lsm/status.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace zephyrkv {

// An immutable, parsed data block.
// Owns a copy of the raw block content and provides binary-search + linear
// scan via restart points.
class Block {
public:
    // Construct from raw block data (the part before CRC + type footer).
    explicit Block(std::string data);

    Block(const Block&) = delete;
    Block& operator=(const Block&) = delete;

    // Forward-only iterator over block entries.
    class Iterator {
    public:
        explicit Iterator(const Block* block);

        bool Valid() const { return valid_; }
        void SeekToFirst();
        void Seek(const std::string& target);
        void Next();

        const std::string& key() const { return key_; }
        const std::string& value() const { return value_; }

    private:
        void ParseEntry(size_t offset);
        void SeekToRestartPoint(uint32_t index);

        const Block* block_;
        size_t offset_;      // current parse position in block data
        bool valid_;
        std::string key_;    // current full (uncompressed) key
        std::string value_;
    };

    size_t size() const { return data_.size(); }

private:
    friend class Iterator;

    uint32_t NumRestarts() const;
    uint32_t RestartOffset(uint32_t index) const;

    std::string data_;
    uint32_t restart_offset_;  // byte offset where restart array starts
};

}  // namespace zephyrkv
