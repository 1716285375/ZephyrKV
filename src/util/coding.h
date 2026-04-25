#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace zephyrkv {

// ---------- Fixed-length encoding (little-endian) ----------
//
// These helpers are noexcept and are safe to call in constexpr-adjacent
// contexts.  The std::memcpy guarantees defined behaviour for strict
// aliasing while still compiling down to a single mov instruction on
// every little-endian target.

inline void EncodeFixed32(char* dst, uint32_t value) noexcept {
    std::memcpy(dst, &value, sizeof(value));  // works on little-endian
}

inline void EncodeFixed64(char* dst, uint64_t value) noexcept {
    std::memcpy(dst, &value, sizeof(value));
}

[[nodiscard]] inline uint32_t DecodeFixed32(const char* ptr) noexcept {
    uint32_t result;
    std::memcpy(&result, ptr, sizeof(result));
    return result;
}

[[nodiscard]] inline uint64_t DecodeFixed64(const char* ptr) noexcept {
    uint64_t result;
    std::memcpy(&result, ptr, sizeof(result));
    return result;
}

inline void PutFixed32(std::string* dst, uint32_t value) {
    char buf[sizeof(value)];
    EncodeFixed32(buf, value);
    dst->append(buf, sizeof(buf));
}

inline void PutFixed64(std::string* dst, uint64_t value) {
    char buf[sizeof(value)];
    EncodeFixed64(buf, value);
    dst->append(buf, sizeof(buf));
}

// ---------- Variable-length encoding (varint) ----------

// Encode a 32-bit value into dst.  Returns pointer past the last byte written.
char* EncodeVarint32(char* dst, uint32_t value) noexcept;

// Encode a 64-bit value into dst.  Returns pointer past the last byte written.
char* EncodeVarint64(char* dst, uint64_t value) noexcept;

// Append varint-encoded value to *dst.
void PutVarint32(std::string* dst, uint32_t value);
void PutVarint64(std::string* dst, uint64_t value);

// Decode a varint from [*input, limit).
// On success advances *input past the consumed bytes and stores the result.
// Returns false on malformed input.
[[nodiscard]] bool GetVarint32(const char** input, const char* limit,
                                uint32_t* value) noexcept;
[[nodiscard]] bool GetVarint64(const char** input, const char* limit,
                                uint64_t* value) noexcept;

// Convenience: encode a length-prefixed string.  Overload takes a
// std::string_view so callers with a std::string, C-string, or Slice
// can avoid unnecessary temporaries.
void PutLengthPrefixedSlice(std::string* dst, std::string_view value);

// Decode a length-prefixed string.
[[nodiscard]] bool GetLengthPrefixedSlice(const char** input, const char* limit,
                                          std::string* result);

// Maximum bytes a varint32/64 can occupy.
inline constexpr int kMaxVarint32Bytes = 5;
inline constexpr int kMaxVarint64Bytes = 10;

}  // namespace zephyrkv
