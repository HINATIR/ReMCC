#include "world_converter/java/anvil_chunk.hpp"
#include "world_converter/java/world_directory.hpp"
#include "world_converter/core/compression.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace world_converter::java {

namespace {

template <size_t N>
void copy_byte_array(const nbt::NbtCompound& comp, const char* key, std::array<uint8_t, N>& dst) {
    auto it = comp.find(key);
    if (it == comp.end()) {
        return;
    }
    const auto* arr = it->second.as_byte_array();
    if (!arr) {
        return;
    }
    const size_t count = std::min(N, arr->size());
    std::copy_n(arr->begin(), count, dst.begin());
}

void extract_compound_list(const nbt::NbtCompound& level, const char* key,
                           std::vector<nbt::NbtCompound>& out) {
    auto it = level.find(key);
    if (it == level.end()) {
        return;
    }
    const auto* list = it->second.as_list();
    if (!list) {
        return;
    }
    for (const auto& elem : list->elements) {
        if (const auto* c = elem.as_compound()) {
            out.push_back(*c);
        }
    }
}

} // namespace

AnvilChunk AnvilChunk::from_raw_chunk(const McaRawChunk& raw) {
    std::vector<uint8_t> nbt_bytes;
    switch (raw.compression) {
        case ChunkCompression::GZip:
            nbt_bytes = core::decompress_gzip(raw.compressed_payload);
            break;
        case ChunkCompression::Zlib:
            nbt_bytes = core::decompress_zlib(raw.compressed_payload);
            break;
        case ChunkCompression::Uncompressed:
            nbt_bytes = raw.compressed_payload;
            break;
        default:
            throw std::runtime_error("AnvilChunk::from_raw_chunk: unsupported compression type");
    }
    return from_nbt_bytes(nbt_bytes);
}

AnvilChunk AnvilChunk::from_nbt_bytes(std::span<const uint8_t> nbt_bytes) {
    const nbt::NbtDocument doc = nbt::read_nbt(nbt_bytes);

    if (auto dv_it = doc.root.find("DataVersion"); dv_it != doc.root.end()) {
        if (auto dv = dv_it->second.as_int()) {
            if (*dv > kMaxSupportedJavaDataVersion) {
                throw std::runtime_error(
                    "AnvilChunk: unsupported Java 1.13+ chunk DataVersion " + std::to_string(*dv) +
                    " (max supported is 1343 / 1.12.2)");
            }
        }
    }
    if (doc.root.contains("sections")) {
        throw std::runtime_error("AnvilChunk: unsupported Java 1.18+ chunk format ('sections' at root)");
    }

    auto level_it = doc.root.find("Level");
    if (level_it == doc.root.end()) {
        throw std::runtime_error("AnvilChunk::from_nbt_bytes: missing Level compound");
    }
    const auto* level = level_it->second.as_compound();
    if (!level) {
        throw std::runtime_error("AnvilChunk::from_nbt_bytes: Level is not a compound");
    }

    AnvilChunk chunk;
    if (auto it = level->find("xPos"); it != level->end()) {
        if (auto v = it->second.as_int()) chunk.x_pos = *v;
    }
    if (auto it = level->find("zPos"); it != level->end()) {
        if (auto v = it->second.as_int()) chunk.z_pos = *v;
    }

    if (auto it = level->find("HeightMap"); it != level->end()) {
        if (const auto* arr = it->second.as_int_array()) {
            const size_t count = std::min<size_t>(256, arr->size());
            std::copy_n(arr->begin(), count, chunk.height_map.begin());
        }
    }

    copy_byte_array(*level, "Biomes", chunk.biomes);

    if (auto it = level->find("Sections"); it != level->end()) {
        if (const auto* list = it->second.as_list()) {
            for (const auto& elem : list->elements) {
                const auto* sec_comp = elem.as_compound();
                if (!sec_comp) {
                    continue;
                }
                if (sec_comp->contains("Palette") || sec_comp->contains("BlockStates") ||
                    sec_comp->contains("block_states")) {
                    throw std::runtime_error(
                        "AnvilChunk: unsupported Java 1.13+ Flattening section (Palette/BlockStates)");
                }
                AnvilSection sec;
                if (auto y_it = sec_comp->find("Y"); y_it != sec_comp->end()) {
                    if (auto y_val = y_it->second.as_byte()) {
                        sec.y = static_cast<uint8_t>(*y_val);
                    }
                }
                copy_byte_array(*sec_comp, "Blocks", sec.blocks);
                copy_byte_array(*sec_comp, "Data", sec.data);
                copy_byte_array(*sec_comp, "BlockLight", sec.block_light);
                copy_byte_array(*sec_comp, "SkyLight", sec.sky_light);
                chunk.sections.push_back(std::move(sec));
            }
        }
    }

    extract_compound_list(*level, "Entities", chunk.entities);
    extract_compound_list(*level, "TileEntities", chunk.tile_entities);
    return chunk;
}

} // namespace world_converter::java
