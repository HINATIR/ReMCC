#pragma once

#include "world_converter/block_mapping/block_mapper.hpp"
#include "world_converter/java/anvil_chunk.hpp"
#include "world_converter/legacy_console/tu17_chunk.hpp"

#include <cstdint>
#include <vector>

namespace world_converter::legacy_console {

/// Converts a parsed Java Anvil chunk into TU17ChunkData using the provided BlockMapper.
TU17ChunkData convert_anvil_to_tu17(
    const java::AnvilChunk& anvil,
    const block_mapping::BlockMapper& mapper,
    TU17Version version = TU17Version::Version11,
    bool convert_entities = true,
    bool convert_tile_entities = true);

/// Serializes TU17ChunkData into the uncompressed TU17+ binary chunk format.
std::vector<uint8_t> build_tu17_chunk(const TU17ChunkData& chunk);

/// Serializes, RLE-encodes, Zlib-compresses, and prepends the 8-byte Wii U chunk header.
std::vector<uint8_t> build_wiiu_chunk_payload(const TU17ChunkData& chunk);

} // namespace world_converter::legacy_console
