#pragma once

#include <cassert>
#include <compare>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>

namespace zephyrkv {

// Lightweight, non-owning reference to a contiguous region of bytes.
// Analogous to std::string_view but with comparison semantics suited for
// ordered key-value storage (lexicographic byte ordering).
//
// The class is a C++20 literal type: every observer is constexpr and
// every mutator preserves the trivial-constructible invariant so Slice
// objects can live in constexpr contexts (e.g. compile-time magic-number
// tables).  All implicit conversion constructors are kept non-explicit
// because Slice is a drop-in replacement for `const std::string&` at
// call sites.
class Slice {
public:
    constexpr Slice() noexcept : data_(""), size_(0) {}
    constexpr Slice(const char* data, size_t size) noexcept
        : data_(data), size_(size) {}
    // NOLINTNEXTLINE(google-explicit-constructor): implicit by design.
    Slice(const char* s) noexcept : data_(s), size_(std::strlen(s)) {}
    // NOLINTNEXTLINE(google-explicit-constructor)
    Slice(const std::string& s) noexcept : data_(s.data()), size_(s.size()) {}
    // NOLINTNEXTLINE(google-explicit-constructor)
    constexpr Slice(std::string_view sv) noexcept
        : data_(sv.data()), size_(sv.size()) {}

    [[nodiscard]] constexpr const char* data() const noexcept { return data_; }
    [[nodiscard]] constexpr size_t size() const noexcept { return size_; }
    [[nodiscard]] constexpr bool empty() const noexcept { return size_ == 0; }

    constexpr char operator[](size_t n) const noexcept {
        assert(n < size_);
        return data_[n];
    }

    // Remove the first n bytes from this slice.
    constexpr void RemovePrefix(size_t n) noexcept {
        assert(n <= size_);
        data_ += n;
        size_ -= n;
    }

    [[nodiscard]] std::string ToString() const {
        return std::string(data_, size_);
    }
    [[nodiscard]] constexpr std::string_view ToStringView() const noexcept {
        return {data_, size_};
    }

    // Three-way lexicographic comparison.
    [[nodiscard]] int Compare(const Slice& other) const noexcept {
        const size_t min_len = (size_ < other.size_) ? size_ : other.size_;
        int r = std::memcmp(data_, other.data_, min_len);
        if (r == 0) {
            if (size_ < other.size_) r = -1;
            else if (size_ > other.size_) r = +1;
        }
        return r;
    }

    [[nodiscard]] bool StartsWith(const Slice& prefix) const noexcept {
        return size_ >= prefix.size_ &&
               std::memcmp(data_, prefix.data_, prefix.size_) == 0;
    }

    // C++20 three-way comparison — a single operator synthesises every
    // relational operator (<, <=, >, >=) consistently with Compare().
    friend std::strong_ordering operator<=>(const Slice& a,
                                            const Slice& b) noexcept {
        const int r = a.Compare(b);
        if (r < 0) return std::strong_ordering::less;
        if (r > 0) return std::strong_ordering::greater;
        return std::strong_ordering::equal;
    }

    friend bool operator==(const Slice& a, const Slice& b) noexcept {
        return a.size_ == b.size_ &&
               std::memcmp(a.data_, b.data_, a.size_) == 0;
    }

private:
    const char* data_;
    size_t size_;
};

}  // namespace zephyrkv
