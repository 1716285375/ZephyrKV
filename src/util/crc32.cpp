#include "util/crc32.h"

namespace zephyrkv {
namespace crc32c {

// CRC32C lookup table (Castagnoli polynomial 0x1EDC6F41).
static uint32_t table[256];
static bool table_initialized = false;

static void InitTable() {
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t crc = i;
        for (int j = 0; j < 8; ++j) {
            if (crc & 1) {
                crc = (crc >> 1) ^ 0x82F63B78u;  // reflected polynomial
            } else {
                crc >>= 1;
            }
        }
        table[i] = crc;
    }
    table_initialized = true;
}

uint32_t Extend(uint32_t crc, const char* data, size_t size) {
    if (!table_initialized) InitTable();

    crc ^= 0xFFFFFFFFu;
    const auto* p = reinterpret_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
        crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

}  // namespace crc32c
}  // namespace zephyrkv
