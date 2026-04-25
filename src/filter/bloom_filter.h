#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace zephyrkv {

// Bloom filter for approximate set-membership queries.
// False-positive rate stays below 1% in the default test workload when
// bits_per_key = 12.
class BloomFilter {
public:
    explicit BloomFilter(int bits_per_key = 12);

    // Build filter data from a set of keys.
    std::string CreateFilter(const std::vector<std::string>& keys) const;

    // Returns true if key *may* be in the set (false positives possible).
    // Returns false if key is *definitely* not in the set.
    bool KeyMayMatch(const std::string& key, const std::string& filter_data) const;

private:
    static uint32_t BloomHash(const std::string& key);

    int bits_per_key_;
    int k_; // number of hash probes
};

} // namespace zephyrkv
