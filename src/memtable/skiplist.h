#pragma once

#include <cassert>
#include <concepts>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <random>
#include <string>
#include <vector>

namespace zephyrkv {

// C++20 concept for a three-way key comparator.
//
// A KeyComparatorLike callable returns <0, 0, or >0 for "a<b", "a==b",
// "a>b" respectively — the same convention as strcmp/memcmp.  The concept
// is checked whenever we wrap a comparator into std::function, giving a
// readable compile-time error if the signature is off.
template <typename F>
concept KeyComparatorLike = requires(F f, const std::string& a,
                                      const std::string& b) {
    { f(a, b) } -> std::convertible_to<int>;
};

// Type-erased comparator used by SkipList/MemTable.  We keep the
// std::function indirection because the MemTable's active comparator
// is selected at construction time (user- vs. internal-key ordering).
using KeyComparator = std::function<int(const std::string&, const std::string&)>;

// Default comparator: standard lexicographic byte ordering.
inline int DefaultKeyComparator(const std::string& a, const std::string& b) {
    return a.compare(b);
}
static_assert(KeyComparatorLike<decltype(&DefaultKeyComparator)>,
              "DefaultKeyComparator must satisfy KeyComparatorLike");

// A SkipList is an ordered map from std::string keys to std::string values.
// Duplicate keys (per the comparator) are treated as updates.
class SkipList {
public:
    static constexpr int kMaxHeight = 12;

    explicit SkipList(KeyComparator cmp = DefaultKeyComparator);
    ~SkipList();

    SkipList(const SkipList&) = delete;
    SkipList& operator=(const SkipList&) = delete;

    void Insert(const std::string& key, const std::string& value);
    bool Search(const std::string& key, std::string* value) const;

    size_t Count() const { return count_; }
    size_t MemoryUsage() const { return memory_usage_; }

    class Iterator;

private:
    struct Node {
        std::string key;
        std::string value;
        int height;
        Node** next;

        Node(const std::string& k, const std::string& v, int h)
            : key(k), value(v), height(h) {
            next = new Node*[h]();
        }
        ~Node() { delete[] next; }
    };

    Node* NewNode(const std::string& key, const std::string& value, int height);
    int RandomHeight();
    Node* FindGreaterOrEqual(const std::string& key, Node** prev) const;

    KeyComparator compare_;
    Node* head_;
    int max_height_;
    size_t count_;
    size_t memory_usage_;
    std::mt19937 rng_;

public:
    class Iterator {
    public:
        explicit Iterator(const SkipList* list);

        bool Valid() const;
        void SeekToFirst();
        void Seek(const std::string& target);
        void Next();

        const std::string& key() const;
        const std::string& value() const;

    private:
        const SkipList* list_;
        const Node* node_;
    };
};

}  // namespace zephyrkv
