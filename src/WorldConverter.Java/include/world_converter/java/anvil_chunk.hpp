#pragma once

#include "world_converter/java/mca_file.hpp"
#include "world_converter/nbt/nbt.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace world_converter::java {

/// Reads a 4-bit nibble from a Java Anvil 2048-byte section nibble array.
inline uint8_t anvil_nibble_get(std::span<const uint8_t> data, int x, int y, int z) {
    const size_t pos = static_cast<size_t>((y << 8) | (z << 4) | x);
    const size_t byte_idx = pos >> 1;
    if (byte_idx >= data.size()) {
        return 0;
    }
    if ((pos & 1u) == 0) {
        return static_cast<uint8_t>(data[byte_idx] & 0x0F);
    }
    return static_cast<uint8_t>((data[byte_idx] >> 4) & 0x0F);
}

/// One 16x16x16 Java Anvil chunk section.
struct AnvilSection {
    uint8_t y = 0;
    std::array<uint8_t, 4096> blocks{};
    std::array<uint8_t, 2048> data{};
    std::array<uint8_t, 2048> block_light{};
    std::array<uint8_t, 2048> sky_light{};
};

/// Parsed Java Anvil chunk data extracted from Level NBT.
struct AnvilChunk {
    int32_t x_pos = 0;
    int32_t z_pos = 0;
    std::vector<AnvilSection> sections;
    std::array<int32_t, 256> height_map{};
    std::array<uint8_t, 256> biomes{};
    std::vector<nbt::NbtCompound> entities;
    std::vector<nbt::NbtCompound> tile_entities;

    /// Decompresses an McaRawChunk and parses its Anvil NBT payload.
    static AnvilChunk from_raw_chunk(const McaRawChunk& raw);

    /// Parses an already-decompressed Anvil chunk NBT buffer.
    static AnvilChunk from_nbt_bytes(std::span<const uint8_t> nbt_bytes);
};

} // namespace world_converter::java
