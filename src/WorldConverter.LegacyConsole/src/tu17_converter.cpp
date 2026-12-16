#include "world_converter/legacy_console/tu17_converter.hpp"
#include "world_converter/legacy_console/entity_converter.hpp"
#include "world_converter/core/binary_io.hpp"
#include "world_converter/core/compression.hpp"
#include "world_converter/core/rle.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace world_converter::legacy_console {

namespace {

struct BlockGroupIndex {
    uint8_t index = 0;
    uint8_t multiplier = 0;
};

std::array<uint8_t, 64> extract_group64(int base_offset, std::span<const uint8_t> blocks) {
    std::array<uint8_t, 64> out{};
    size_t pos = 0;
    for (int i = 0; i < 4; ++i) {
        const int off_i = i * 16;
        for (int j = 0; j < 4; ++j) {
            const int off_j = j;
            for (int k = 0; k < 4; ++k) {
                const int off_k = k * 256;
                out[pos++] = blocks[static_cast<size_t>(base_offset + off_i + off_k + off_j)];
            }
        }
    }
    return out;
}

std::vector<uint8_t> unique_bytes(std::span<const uint8_t> group) {
    std::vector<uint8_t> palette;
    for (uint8_t b : group) {
        if (std::find(palette.begin(), palette.end(), b) == palette.end()) {
            palette.push_back(b);
        }
    }
    return palette;
}

int find_in_palette(uint8_t val, std::span<const uint8_t> palette) {
    for (size_t i = 0; i < palette.size(); ++i) {
        if (palette[i] == val) {
            return static_cast<int>(i);
        }
    }
    return 0;
}

std::vector<uint8_t> make_palette_prefix(std::span<const uint8_t> palette, size_t pal_size, size_t data_size) {
    std::vector<uint8_t> buf(pal_size + data_size, 0);
    std::fill_n(buf.begin(), pal_size, uint8_t{0xFF});
    std::copy(palette.begin(), palette.end(), buf.begin());
    return buf;
}

std::vector<uint8_t> pack_1bit(std::span<const uint8_t> group, std::span<const uint8_t> palette) {
    auto buf = make_palette_prefix(palette, 2, 8);
    size_t out_pos = 2;
    for (size_t i = 0; i < 16; i += 2) {
        uint8_t b = 0;
        const size_t base = i * 4;
        for (int j = 3; j >= 0; --j) {
            b = static_cast<uint8_t>((b << 1) + find_in_palette(group[base + static_cast<size_t>(j) + 4], palette));
        }
        for (int j = 3; j >= 0; --j) {
            b = static_cast<uint8_t>((b << 1) + find_in_palette(group[base + static_cast<size_t>(j)], palette));
        }
        buf[out_pos++] = b;
    }
    return buf;
}

std::vector<uint8_t> pack_2bit(std::span<const uint8_t> group, std::span<const uint8_t> palette) {
    auto buf = make_palette_prefix(palette, 4, 16);
    size_t out_pos = 4;
    for (size_t i = 0; i < 16; ++i) {
        uint8_t b = 0;
        for (int j = 3; j >= 0; --j) {
            b = static_cast<uint8_t>((b << 2) + find_in_palette(group[i * 4 + static_cast<size_t>(j)], palette));
        }
        buf[out_pos++] = b;
    }
    return buf;
}

std::vector<uint8_t> pack_4bit(std::span<const uint8_t> group, std::span<const uint8_t> palette) {
    auto buf = make_palette_prefix(palette, 16, 32);
    size_t out_pos = 16;
    for (size_t i = 0; i < 16; ++i) {
        int packed = 0;
        for (int j = 3; j >= 0; --j) {
            packed = (packed << 4) + find_in_palette(group[i * 4 + static_cast<size_t>(j)], palette);
        }
        buf[out_pos++] = static_cast<uint8_t>(packed & 0xFF);
        buf[out_pos++] = static_cast<uint8_t>((packed >> 8) & 0xFF);
    }
    return buf;
}

void set_group_index(BlockGroupIndex& idx, std::vector<uint8_t>& payload, int mode) {
    if (mode == 3) {
        const size_t pad = payload.size() & 3u;
        payload.insert(payload.end(), pad, 0);
    }
    const size_t pos = payload.size();
    idx.index = static_cast<uint8_t>((pos % 128) * 2 + static_cast<size_t>(mode));
    idx.multiplier = static_cast<uint8_t>(pos / 128);
}

bool write_block_half(std::span<const uint8_t> blocks, int half_offset, std::vector<uint8_t>& out) {
    bool has_non_air = false;
    std::array<BlockGroupIndex, 512> indices{};
    std::vector<uint8_t> payload;

    size_t group_idx = 0;
    for (int j = 0; j < 4; ++j) {
        const int off_j = j * 64;
        for (int k = 0; k < 4; ++k) {
            const int off_k = k * 4;
            for (int l = 0; l < 32; ++l) {
                const int off_l = l * 1024;
                const auto group = extract_group64(off_j + off_l + off_k + half_offset, blocks);
                const auto palette = unique_bytes(group);

                if (palette.size() == 1) {
                    indices[group_idx].index = 7;
                    indices[group_idx].multiplier = palette[0];
                    if (palette[0] != 0) {
                        has_non_air = true;
                    }
                } else if (palette.size() <= 2) {
                    set_group_index(indices[group_idx], payload, 0);
                    auto packed = pack_1bit(group, palette);
                    payload.insert(payload.end(), packed.begin(), packed.end());
                    has_non_air = true;
                } else if (palette.size() <= 4) {
                    set_group_index(indices[group_idx], payload, 1);
                    auto packed = pack_2bit(group, palette);
                    payload.insert(payload.end(), packed.begin(), packed.end());
                    has_non_air = true;
                } else if (palette.size() <= 16) {
                    set_group_index(indices[group_idx], payload, 2);
                    auto packed = pack_4bit(group, palette);
                    payload.insert(payload.end(), packed.begin(), packed.end());
                    has_non_air = true;
                } else {
                    set_group_index(indices[group_idx], payload, 3);
                    payload.insert(payload.end(), group.begin(), group.end());
                    has_non_air = true;
                }
                ++group_idx;
            }
        }
    }

    core::write_i32_be(out, static_cast<int32_t>(1024 + payload.size()));
    for (const auto& entry : indices) {
        out.push_back(entry.index);
        out.push_back(entry.multiplier);
    }
    out.insert(out.end(), payload.begin(), payload.end());
    return has_non_air;
}

void write_nibble_half(std::span<const uint8_t> data, size_t offset, std::vector<uint8_t>& out) {
    std::array<uint8_t, 128> table{};
    std::vector<std::array<uint8_t, 128>> unique_slices;

    for (size_t i = 0; i < 128; ++i) {
        const size_t src = offset + i * 128;
        std::array<uint8_t, 128> slice{};
        std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(src), 128, slice.begin());

        const uint8_t first = slice[0];
        const bool uniform = std::all_of(slice.begin(), slice.end(),
                                         [first](uint8_t b) { return b == first; });
        if (uniform && (first == 0 || first == 0xFF)) {
            table[i] = (first == 0) ? 0x80 : 0x81;
            continue;
        }
        table[i] = static_cast<uint8_t>(unique_slices.size());
        unique_slices.push_back(slice);
    }

    core::write_i32_be(out, static_cast<int32_t>(unique_slices.size()));
    out.insert(out.end(), table.begin(), table.end());
    for (const auto& slice : unique_slices) {
        out.insert(out.end(), slice.begin(), slice.end());
    }
}

void write_empty_nibble_half(uint8_t fill_byte, std::vector<uint8_t>& out) {
    core::write_i32_be(out, 0);
    const uint8_t marker = (fill_byte == 0) ? 0x80 : 0x81;
    out.insert(out.end(), 128, marker);
}

nbt::NbtList make_compound_list(const std::vector<nbt::NbtCompound>& items) {
    nbt::NbtList list;
    list.element_type = nbt::TagType::Compound;
    list.elements.reserve(items.size());
    for (const auto& item : items) {
        list.elements.push_back(nbt::NbtTag{item});
    }
    return list;
}

} // namespace

TU17ChunkData convert_anvil_to_tu17(
    const java::AnvilChunk& anvil,
    const block_mapping::BlockMapper& mapper,
    TU17Version version,
    bool convert_entities,
    bool convert_tile_entities) {
    TU17ChunkData tu17;
    tu17.version = version;
    tu17.x = anvil.x_pos;
    tu17.z = anvil.z_pos;
    tu17.sky_light.fill(0xFF);

    for (const auto& sec : anvil.sections) {
        if (sec.y >= 16) {
            continue;
        }
        const int base_y = static_cast<int>(sec.y) * 16;
        const size_t sec_block_base = static_cast<size_t>(sec.y) * 4096;

        for (int x = 0; x < 16; ++x) {
            for (int ly = 0; ly < 16; ++ly) {
                const int world_y = base_y + ly;
                const size_t tu17_y_off = static_cast<size_t>(ly) * 256;
                for (int z = 0; z < 16; ++z) {
                    const size_t anvil_idx = static_cast<size_t>((ly << 8) | (z << 4) | x);
                    const uint8_t raw_id = sec.blocks[anvil_idx];
                    const uint8_t raw_data = (raw_id != 0) ? java::anvil_nibble_get(sec.data, x, ly, z) : 0;
                    const uint8_t raw_bl = java::anvil_nibble_get(sec.block_light, x, ly, z);
                    const uint8_t raw_sl = java::anvil_nibble_get(sec.sky_light, x, ly, z);

                    const auto mapped = mapper.map_block(raw_id, raw_data, raw_bl, world_y);

                    tu17.blocks[sec_block_base + tu17_y_off + static_cast<size_t>(x * 16 + z)] = mapped.id;
                    tu17_nibble_set(tu17.block_data, x, world_y, z, mapped.data);
                    tu17_nibble_set(tu17.sky_light, x, world_y, z, raw_sl);
                    tu17_nibble_set(tu17.block_light, x, world_y, z, mapped.block_light);
                }
            }
        }
    }

    for (size_t i = 0; i < 256; ++i) {
        tu17.height_map[i] = static_cast<uint8_t>(anvil.height_map[i] & 0xFF);
    }

    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z) {
            const uint8_t src_biome = anvil.biomes[static_cast<size_t>((z << 4) | x)];
            tu17.biomes[static_cast<size_t>((x << 4) | z)] = mapper.map_biome(src_biome);
        }
    }

    if (convert_entities) {
        const auto converted = legacy_console::convert_entities(anvil.entities);
        tu17.nbt_data.insert_or_assign("Entities", nbt::NbtTag{make_compound_list(converted)});
    } else {
        tu17.nbt_data.insert_or_assign("Entities", nbt::NbtTag{nbt::NbtList{nbt::TagType::Compound, {}}});
    }

    if (convert_tile_entities) {
        const auto converted = legacy_console::convert_tile_entities(anvil.tile_entities);
        tu17.nbt_data.insert_or_assign("TileEntities", nbt::NbtTag{make_compound_list(converted)});
    } else {
        tu17.nbt_data.insert_or_assign("TileEntities", nbt::NbtTag{nbt::NbtList{nbt::TagType::Compound, {}}});
    }

    tu17.nbt_data.insert_or_assign("TileTicks", nbt::NbtTag{nbt::NbtList{nbt::TagType::Compound, {}}});
    return tu17;
}

std::vector<uint8_t> build_tu17_chunk(const TU17ChunkData& chunk) {
    std::vector<uint8_t> out;
    out.reserve(8192);

    // 1. Header
    core::write_i16_be(out, static_cast<int16_t>(chunk.version));
    core::write_i32_be(out, chunk.x);
    core::write_i32_be(out, chunk.z);
    const size_t zero_pad = (chunk.version == TU17Version::Version8) ? 8 : 16;
    out.insert(out.end(), zero_pad, 0);

    // 2. Blocks (lower y=0..127, upper y=128..255)
    (void)write_block_half(chunk.blocks, 0, out);
    const bool has_upper_blocks = write_block_half(chunk.blocks, 32768, out);

    // 3. BlockData, SkyLight, BlockLight
    write_nibble_half(chunk.block_data, 0, out);
    if (has_upper_blocks) {
        write_nibble_half(chunk.block_data, 16384, out);
    } else {
        write_empty_nibble_half(0, out);
    }

    write_nibble_half(chunk.sky_light, 0, out);
    if (has_upper_blocks) {
        write_nibble_half(chunk.sky_light, 16384, out);
    } else {
        write_empty_nibble_half(0xFF, out);
    }

    write_nibble_half(chunk.block_light, 0, out);
    if (has_upper_blocks) {
        write_nibble_half(chunk.block_light, 16384, out);
    } else {
        write_empty_nibble_half(0, out);
    }

    // 4. HeightMap, TerrainPopulatedFlags, Biomes
    out.insert(out.end(), chunk.height_map.begin(), chunk.height_map.end());
    core::write_i16_be(out, chunk.terrain_populated_flags);
    out.insert(out.end(), chunk.biomes.begin(), chunk.biomes.end());

    // 5. NBTData
    nbt::NbtDocument doc;
    doc.root_name = "";
    doc.root = chunk.nbt_data;
    const auto nbt_bytes = nbt::write_nbt(doc);
    out.insert(out.end(), nbt_bytes.begin(), nbt_bytes.end());

    return out;
}

std::vector<uint8_t> build_wiiu_chunk_payload(const TU17ChunkData& chunk) {
    const std::vector<uint8_t> raw_tu17 = build_tu17_chunk(chunk);
    const std::vector<uint8_t> rle = core::encode_rle_ff(raw_tu17);
    const std::vector<uint8_t> compressed = core::compress_zlib(rle);

    std::vector<uint8_t> out;
    out.reserve(8 + compressed.size());

    // 8-byte Wii U chunk header: [0x80, len_b1, len_b2, len_b3, new_file_size_be]
    const uint32_t comp_len = static_cast<uint32_t>(compressed.size());
    out.push_back(0x80);
    out.push_back(static_cast<uint8_t>((comp_len >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((comp_len >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(comp_len & 0xFF));
    core::write_i32_be(out, static_cast<int32_t>(raw_tu17.size()));

    out.insert(out.end(), compressed.begin(), compressed.end());
    return out;
}

} // namespace world_converter::legacy_console
