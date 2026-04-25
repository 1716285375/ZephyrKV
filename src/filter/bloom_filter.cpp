#include "filter/bloom_filter.h"
#include <algorithm>
#include <cstring>

namespace zephyrkv {

// A simple MurmurHash-like hash used by LevelDB's bloom filter.
uint32_t BloomFilter::BloomHash(const std::string& key) {
    const uint32_t seed = 0xbc9f1d34;
    const uint32_t m = 0xc6a4a793;
    const char* data = key.data();
    size_t n = key.size();
    uint32_t h = seed ^ static_cast<uint32_t>(n * m);
    while (n >= 4) {
        uint32_t w;
        std::memcpy(&w, data, sizeof(w));
        h += w;
        h *= m;
        h ^= (h >> 16);
        data += 4;
        n -= 4;
    }
    switch (n) {
        case 3: h += static_cast<uint8_t>(data[2]) << 16; [[fallthrough]];
        case 2: h += static_cast<uint8_t>(data[1]) << 8;  [[fallthrough]];
        case 1: h += static_cast<uint8_t>(data[0]);
                h *= m;
                h ^= (h >> 24);
                break;
    }
    return h;
}

BloomFilter::BloomFilter(int bits_per_key) : bits_per_key_(bits_per_key) {
    // Optimal k = bits_per_key * ln(2) ≈ bits_per_key * 0.69
    k_ = static_cast<int>(bits_per_key * 0.69);
    k_ = std::max(1, std::min(30, k_));
}

std::string BloomFilter::CreateFilter(
    const std::vector<std::string>& keys) const {
    size_t n = keys.size();
    size_t bits = n * bits_per_key_;
    if (bits < 64) bits = 64;  // minimum filter size

    size_t bytes = (bits + 7) / 8;
    bits = bytes * 8;  // round up

    // filter_data: byte array + 1 trailing byte storing k_
    std::string filter(bytes + 1, '\0');
    filter[bytes] = static_cast<char>(k_);

    for (const auto& key : keys) {
        uint32_t h = BloomHash(key);
        uint32_t delta = (h >> 17) | (h << 15);  // rotate right 17
        for (int j = 0; j < k_; ++j) {
            uint32_t bitpos = h % static_cast<uint32_t>(bits);
            filter[bitpos / 8] |= static_cast<char>(1 << (bitpos % 8));
            h += delta;
        }
    }
    return filter;
}

bool BloomFilter::KeyMayMatch(const std::string& key,
                               const std::string& filter_data) const {
    if (filter_data.size() < 2) return true;  // degenerate — assume match

    size_t bytes = filter_data.size() - 1;
    int k = static_cast<uint8_t>(filter_data[bytes]);
    if (k > 30) return true;  // reserved for future, assume match

    size_t bits = bytes * 8;
    uint32_t h = BloomHash(key);
    uint32_t delta = (h >> 17) | (h << 15);
    for (int j = 0; j < k; ++j) {
        uint32_t bitpos = h % static_cast<uint32_t>(bits);
        if ((static_cast<uint8_t>(filter_data[bitpos / 8]) &
             (1 << (bitpos % 8))) == 0) {
            return false;  // definitely not present
        }
        h += delta;
    }
    return true;  // possibly present
}

}  // namespace zephyrkv
