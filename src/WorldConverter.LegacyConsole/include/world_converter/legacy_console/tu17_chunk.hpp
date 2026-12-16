#pragma once

#include "world_converter/nbt/nbt.hpp"

#include <array>
#include <cstdint>
#include <span>

namespace world_converter::legacy_console {

enum class TU17Version : int16_t {
    Version8 = 8,
    Version9 = 9,
    Version10 = 10,
    Version11 = 11
};

/// Reads a 4-bit nibble from a TU17 32768-byte nibble array.
inline uint8_t tu17_nibble_get(std::span<const uint8_t> data, int x, int y, int z) {
    const size_t pos = static_cast<size_t>((x * 16) | (y * 256) | z);
    const size_t byte_idx = pos >> 1;
    if (byte_idx >= data.size()) {
        return 0;
    }
    if ((pos & 1u) == 0) {
        return static_cast<uint8_t>(data[byte_idx] & 0x0F);
    }
    return static_cast<uint8_t>((data[byte_idx] >> 4) & 0x0F);
}

/// Writes a 4-bit nibble into a TU17 32768-byte nibble array.
inline void tu17_nibble_set(std::span<uint8_t> data, int x, int y, int z, uint8_t val) {
    const size_t pos = static_cast<size_t>((x * 16) | (y * 256) | z);
    const size_t byte_idx = pos >> 1;
    if (byte_idx >= data.size()) {
        return;
    }
    if ((pos & 1u) == 0) {
        data[byte_idx] = static_cast<uint8_t>((data[byte_idx] & 0xF0) | (val & 0x0F));
    } else {
        data[byte_idx] = static_cast<uint8_t>((data[byte_idx] & 0x0F) | ((val & 0x0F) << 4));
    }
}

struct TU17ChunkData {
    TU17Version version = TU17Version::Version11;
    int32_t x = 0;
    int32_t z = 0;
    std::array<uint8_t, 65536> blocks{};
    std::array<uint8_t, 32768> block_data{};
    std::array<uint8_t, 32768> block_light{};
    std::array<uint8_t, 32768> sky_light{};
    std::array<uint8_t, 256> height_map{};
    int16_t terrain_populated_flags = 2046;
    std::array<uint8_t, 256> biomes{};
    nbt::NbtCompound nbt_data;
};

} // namespace world_converter::legacy_console
