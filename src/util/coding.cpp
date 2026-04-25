#include "util/coding.h"

namespace zephyrkv {

char* EncodeVarint32(char* dst, uint32_t value) noexcept {
    auto* ptr = reinterpret_cast<uint8_t*>(dst);
    while (value >= 0x80) {
        *ptr++ = static_cast<uint8_t>(value | 0x80);
        value >>= 7;
    }
    *ptr++ = static_cast<uint8_t>(value);
    return reinterpret_cast<char*>(ptr);
}

char* EncodeVarint64(char* dst, uint64_t value) noexcept {
    auto* ptr = reinterpret_cast<uint8_t*>(dst);
    while (value >= 0x80) {
        *ptr++ = static_cast<uint8_t>(value | 0x80);
        value >>= 7;
    }
    *ptr++ = static_cast<uint8_t>(value);
    return reinterpret_cast<char*>(ptr);
}

void PutVarint32(std::string* dst, uint32_t value) {
    char buf[kMaxVarint32Bytes];
    char* end = EncodeVarint32(buf, value);
    dst->append(buf, static_cast<size_t>(end - buf));
}

void PutVarint64(std::string* dst, uint64_t value) {
    char buf[kMaxVarint64Bytes];
    char* end = EncodeVarint64(buf, value);
    dst->append(buf, static_cast<size_t>(end - buf));
}

bool GetVarint32(const char** input, const char* limit, uint32_t* value) noexcept {
    const auto* p = reinterpret_cast<const uint8_t*>(*input);
    const auto* end = reinterpret_cast<const uint8_t*>(limit);
    uint32_t result = 0;
    for (uint32_t shift = 0; shift < 35 && p < end; shift += 7) {
        uint8_t byte = *p++;
        result |= static_cast<uint32_t>(byte & 0x7F) << shift;
        if ((byte & 0x80) == 0) {
            *value = result;
            *input = reinterpret_cast<const char*>(p);
            return true;
        }
    }
    return false;
}

bool GetVarint64(const char** input, const char* limit, uint64_t* value) noexcept {
    const auto* p = reinterpret_cast<const uint8_t*>(*input);
    const auto* end = reinterpret_cast<const uint8_t*>(limit);
    uint64_t result = 0;
    for (uint32_t shift = 0; shift < 70 && p < end; shift += 7) {
        uint8_t byte = *p++;
        result |= static_cast<uint64_t>(byte & 0x7F) << shift;
        if ((byte & 0x80) == 0) {
            *value = result;
            *input = reinterpret_cast<const char*>(p);
            return true;
        }
    }
    return false;
}

void PutLengthPrefixedSlice(std::string* dst, std::string_view value) {
    PutVarint32(dst, static_cast<uint32_t>(value.size()));
    dst->append(value.data(), value.size());
}

bool GetLengthPrefixedSlice(const char** input, const char* limit,
                            std::string* result) {
    uint32_t len = 0;
    if (!GetVarint32(input, limit, &len)) return false;
    if (*input + len > limit) return false;
    result->assign(*input, len);
    *input += len;
    return true;
}

}  // namespace zephyrkv
