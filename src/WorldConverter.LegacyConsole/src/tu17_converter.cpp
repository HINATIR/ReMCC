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

                if (std::any_of(group.begin(), group.end(), [](uint8_t b) { return b != 0; })) {
                    has_non_air = true;
                }
                set_group_index(indices[group_idx], payload, 3);
                payload.insert(payload.end(), group.begin(), group.end());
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

void write_nibble_half(std::span<const uint8_t> data,
                       size_t offset,
                       std::vector<uint8_t>& out,
                       bool allow_all_ff_marker) {
    std::array<uint8_t, 128> table{};
    std::vector<std::array<uint8_t, 128>> unique_slices;

    for (size_t i = 0; i < 128; ++i) {
        const size_t src = offset + i * 128;
        std::array<uint8_t, 128> slice{};
        std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(src), 128, slice.begin());

        const uint8_t first = slice[0];
        const bool uniform = std::all_of(slice.begin(), slice.end(),
                                         [first](uint8_t b) { return b == first; });
        if (uniform && (first == 0 || (allow_all_ff_marker && first == 0xFF))) {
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
    list.element_type = items.empty() ? nbt::TagType::End : nbt::TagType::Compound;
    list.elements.reserve(items.size());
    for (const auto& item : items) {
        list.elements.push_back(nbt::NbtTag{item});
    }
    return list;
}

uint8_t block_luminance(uint8_t id) noexcept {
    switch (id) {
        case 10:  // Flowing lava
        case 11:  // Stationary lava
        case 51:  // Fire
        case 89:  // Glowstone
        case 91:  // Jack o'Lantern
        case 138: // Beacon
        case 169: // Sea Lantern
            return 15;
        case 50:  // Torch
        case 198: // End Rod
            return 14;
        case 62:  // Lit Furnace
            return 13;
        case 90:  // Nether Portal
            return 11;
        case 74:  // Lit Redstone Ore
            return 9;
        case 76:  // Redstone Torch (on)
        case 130: // Ender Chest
            return 7;
        case 117: // Brewing Stand
        case 120: // End Portal Frame
        case 122: // Dragon Egg
            return 1;
        default:
            return 0;
    }
}

uint8_t block_light_attenuation(uint8_t id) noexcept {
    switch (id) {
        case 0:   // Air
        case 6:   // Sapling
        case 20:  // Glass
        case 27:  // Powered Rail
        case 28:  // Detector Rail
        case 30:  // Cobweb
        case 31:  // Tall Grass
        case 32:  // Dead Bush
        case 37:  // Dandelion
        case 38:  // Poppy
        case 39:  // Brown Mushroom
        case 40:  // Red Mushroom
        case 50:  // Torch
        case 51:  // Fire
        case 55:  // Redstone Wire
        case 59:  // Wheat
        case 63:  // Standing Sign
        case 64:  // Wooden Door
        case 65:  // Ladder
        case 66:  // Rail
        case 68:  // Wall Sign
        case 69:  // Lever
        case 70:  // Stone Pressure Plate
        case 71:  // Iron Door
        case 72:  // Wooden Pressure Plate
        case 75:  // Redstone Torch (off)
        case 76:  // Redstone Torch (on)
        case 77:  // Stone Button
        case 78:  // Snow Layer
        case 83:  // Sugar Cane
        case 85:  // Oak Fence
        case 90:  // Nether Portal
        case 93:  // Repeater (off)
        case 94:  // Repeater (on)
        case 95:  // Stained Glass
        case 96:  // Wooden Trapdoor
        case 101: // Iron Bars
        case 102: // Glass Pane
        case 104: // Pumpkin Stem
        case 105: // Melon Stem
        case 106: // Vines
        case 107: // Fence Gate
        case 111: // Lily Pad
        case 113: // Nether Brick Fence
        case 115: // Nether Wart
        case 131: // Tripwire Hook
        case 132: // Tripwire
        case 140: // Flower Pot
        case 141: // Carrots
        case 142: // Potatoes
        case 143: // Wooden Button
        case 147: // Weighted Pressure Plate (Light)
        case 148: // Weighted Pressure Plate (Heavy)
        case 149: // Comparator (off)
        case 150: // Comparator (on)
        case 157: // Activator Rail
        case 160: // Stained Glass Pane
        case 167: // Iron Trapdoor
        case 171: // Carpet
        case 175: // Double Plant
        case 176: // Standing Banner
        case 177: // Wall Banner
        case 183: case 184: case 185: case 186: case 187: // Fence Gates
        case 188: case 189: case 190: case 191: case 192: // Fences
        case 193: case 194: case 195: case 196: case 197: // Doors
        case 198: // End Rod
            return 1;
        case 8:   // Flowing Water
        case 9:   // Stationary Water
        case 18:  // Leaves
        case 79:  // Ice
        case 161: // Leaves2
        case 174: // Packed Ice
            return 3;
        default:
            return 15;
    }
}

void recompute_block_light(const std::array<uint8_t, 65536>& blocks,
                           std::array<uint8_t, 32768>& block_light) {
    struct Node {
        uint8_t x;
        uint8_t y;
        uint8_t z;
    };
    std::array<uint8_t, 65536> levels{};
    std::vector<Node> queue;
    queue.reserve(512);

    auto get_block = [&](int x, int y, int z) -> uint8_t {
        const size_t base = (y >= 128) ? 32768u : 0u;
        const size_t y_off = static_cast<size_t>(y & 127) * 256u;
        return blocks[base + y_off + static_cast<size_t>(x * 16 + z)];
    };

    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z) {
            for (int y = 0; y < 256; ++y) {
                const uint8_t lum = block_luminance(get_block(x, y, z));
                if (lum > 0) {
                    const size_t idx = (static_cast<size_t>(x) * 16u + static_cast<size_t>(z)) * 256u +
                                       static_cast<size_t>(y);
                    levels[idx] = lum;
                    queue.push_back(Node{static_cast<uint8_t>(x), static_cast<uint8_t>(y), static_cast<uint8_t>(z)});
                }
            }
        }
    }

    static constexpr int kDx[6] = {1, -1, 0, 0, 0, 0};
    static constexpr int kDy[6] = {0, 0, 1, -1, 0, 0};
    static constexpr int kDz[6] = {0, 0, 0, 0, 1, -1};

    size_t head = 0;
    while (head < queue.size()) {
        const Node cur = queue[head++];
        const size_t cur_idx = (static_cast<size_t>(cur.x) * 16u + static_cast<size_t>(cur.z)) * 256u +
                               static_cast<size_t>(cur.y);
        const uint8_t cur_lvl = levels[cur_idx];
        if (cur_lvl <= 1) continue;

        for (int dir = 0; dir < 6; ++dir) {
            const int nx = static_cast<int>(cur.x) + kDx[dir];
            const int ny = static_cast<int>(cur.y) + kDy[dir];
            const int nz = static_cast<int>(cur.z) + kDz[dir];
            if (nx < 0 || nx >= 16 || ny < 0 || ny >= 256 || nz < 0 || nz >= 16) {
                continue;
            }
            const uint8_t att = block_light_attenuation(get_block(nx, ny, nz));
            if (cur_lvl <= att) continue;
            const uint8_t next_lvl = static_cast<uint8_t>(cur_lvl - att);
            const size_t n_idx = (static_cast<size_t>(nx) * 16u + static_cast<size_t>(nz)) * 256u +
                                 static_cast<size_t>(ny);
            if (next_lvl > levels[n_idx]) {
                levels[n_idx] = next_lvl;
                queue.push_back(Node{static_cast<uint8_t>(nx), static_cast<uint8_t>(ny), static_cast<uint8_t>(nz)});
            }
        }
    }

    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z) {
            const size_t col_base = (static_cast<size_t>(x) * 16u + static_cast<size_t>(z)) * 256u;
            for (int y = 0; y < 256; ++y) {
                const uint8_t bfs_lvl = levels[col_base + static_cast<size_t>(y)];
                const size_t nib_base = (y >= 128) ? 16384u : 0u;
                const size_t pos = nib_base + static_cast<size_t>((y & 127) * 128) +
                                   static_cast<size_t>((x * 16 + z) >> 1);
                const bool high = ((z & 1) != 0);
                const uint8_t prev = high ? ((block_light[pos] >> 4) & 0x0Fu) : (block_light[pos] & 0x0Fu);
                const uint8_t merged = std::max(prev, bfs_lvl);
                if (high) {
                    block_light[pos] = static_cast<uint8_t>((block_light[pos] & 0x0Fu) | ((merged & 0x0Fu) << 4));
                } else {
                    block_light[pos] = static_cast<uint8_t>((block_light[pos] & 0xF0u) | (merged & 0x0Fu));
                }
            }
        }
    }
}

void recompute_sky_light(const std::array<uint8_t, 65536>& blocks,
                         std::array<uint8_t, 32768>& sky_light) {
    struct Node {
        uint8_t x;
        uint8_t y;
        uint8_t z;
    };
    std::array<uint8_t, 65536> levels{};
    std::vector<Node> queue;
    queue.reserve(1024);

    auto get_block = [&](int x, int y, int z) -> uint8_t {
        const size_t base = (y >= 128) ? 32768u : 0u;
        const size_t y_off = static_cast<size_t>(y & 127) * 256u;
        return blocks[base + y_off + static_cast<size_t>(x * 16 + z)];
    };

    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z) {
            const size_t col_base = (static_cast<size_t>(x) * 16u + static_cast<size_t>(z)) * 256u;
            uint8_t col_lvl = 15;
            for (int y = 255; y >= 0; --y) {
                const uint8_t id = get_block(x, y, z);
                const uint8_t att = block_light_attenuation(id);
                const uint8_t vert_att = (att == 1) ? 0 : att;
                if (col_lvl <= vert_att) {
                    col_lvl = 0;
                    break;
                }
                col_lvl = static_cast<uint8_t>(col_lvl - vert_att);
                levels[col_base + static_cast<size_t>(y)] = col_lvl;
                queue.push_back(Node{static_cast<uint8_t>(x), static_cast<uint8_t>(y), static_cast<uint8_t>(z)});
            }
        }
    }

    static constexpr int kDx[6] = {1, -1, 0, 0, 0, 0};
    static constexpr int kDy[6] = {0, 0, 1, -1, 0, 0};
    static constexpr int kDz[6] = {0, 0, 0, 0, 1, -1};

    size_t head = 0;
    while (head < queue.size()) {
        const Node cur = queue[head++];
        const size_t cur_idx = (static_cast<size_t>(cur.x) * 16u + static_cast<size_t>(cur.z)) * 256u +
                               static_cast<size_t>(cur.y);
        const uint8_t cur_lvl = levels[cur_idx];
        if (cur_lvl <= 1) continue;

        for (int dir = 0; dir < 6; ++dir) {
            const int nx = static_cast<int>(cur.x) + kDx[dir];
            const int ny = static_cast<int>(cur.y) + kDy[dir];
            const int nz = static_cast<int>(cur.z) + kDz[dir];
            if (nx < 0 || nx >= 16 || ny < 0 || ny >= 256 || nz < 0 || nz >= 16) {
                continue;
            }
            const uint8_t att = block_light_attenuation(get_block(nx, ny, nz));
            if (cur_lvl <= att) continue;
            const uint8_t next_lvl = static_cast<uint8_t>(cur_lvl - att);
            const size_t n_idx = (static_cast<size_t>(nx) * 16u + static_cast<size_t>(nz)) * 256u +
                                 static_cast<size_t>(ny);
            if (next_lvl > levels[n_idx]) {
                levels[n_idx] = next_lvl;
                queue.push_back(Node{static_cast<uint8_t>(nx), static_cast<uint8_t>(ny), static_cast<uint8_t>(nz)});
            }
        }
    }

    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z) {
            const size_t col_base = (static_cast<size_t>(x) * 16u + static_cast<size_t>(z)) * 256u;
            for (int y = 0; y < 256; ++y) {
                const uint8_t lvl = levels[col_base + static_cast<size_t>(y)];
                const size_t nib_base = (y >= 128) ? 16384u : 0u;
                const size_t pos = nib_base + static_cast<size_t>((y & 127) * 128) +
                                   static_cast<size_t>((x * 16 + z) >> 1);
                if ((z & 1) != 0) {
                    sky_light[pos] = static_cast<uint8_t>((sky_light[pos] & 0x0Fu) | ((lvl & 0x0Fu) << 4));
                } else {
                    sky_light[pos] = static_cast<uint8_t>((sky_light[pos] & 0xF0u) | (lvl & 0x0Fu));
                }
            }
        }
    }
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

    recompute_sky_light(tu17.blocks, tu17.sky_light);
    recompute_block_light(tu17.blocks, tu17.block_light);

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
        tu17.nbt_data.insert_or_assign("Entities", nbt::NbtTag{nbt::NbtList{nbt::TagType::End, {}}});
    }

    if (convert_tile_entities) {
        const auto converted = legacy_console::convert_tile_entities(anvil.tile_entities);
        tu17.nbt_data.insert_or_assign("TileEntities", nbt::NbtTag{make_compound_list(converted)});
    } else {
        tu17.nbt_data.insert_or_assign("TileEntities", nbt::NbtTag{nbt::NbtList{nbt::TagType::End, {}}});
    }

    tu17.nbt_data.insert_or_assign("TileTicks", nbt::NbtTag{nbt::NbtList{nbt::TagType::End, {}}});
    return tu17;
}

std::vector<uint8_t> build_tu17_chunk(const TU17ChunkData& chunk) {
    std::vector<uint8_t> out;
    out.reserve(8192);

    // 1. Header
    core::write_i16_be(out, static_cast<int16_t>(chunk.version));
    core::write_i32_be(out, chunk.x);
    core::write_i32_be(out, chunk.z);
    if (chunk.version == TU17Version::Version8) {
        out.insert(out.end(), 8, 0);
    } else {
        core::write_u32_be(out, 0);
        core::write_u32_be(out, 100); // LastUpdate
        core::write_u32_be(out, 0);
        core::write_u32_be(out, 1);   // InhabitedTime
    }

    // 2. Blocks (lower y=0..127, upper y=128..255)
    (void)write_block_half(chunk.blocks, 0, out);
    const bool has_upper_blocks = write_block_half(chunk.blocks, 32768, out);

    // 3. BlockData (SparseDataStorage: 0x80 only, never 0x81), SkyLight & BlockLight (SparseLightStorage: 0x80 and 0x81)
    write_nibble_half(chunk.block_data, 0, out, false);
    if (has_upper_blocks) {
        write_nibble_half(chunk.block_data, 16384, out, false);
    } else {
        write_empty_nibble_half(0, out);
    }

    write_nibble_half(chunk.sky_light, 0, out, true);
    if (has_upper_blocks) {
        write_nibble_half(chunk.sky_light, 16384, out, true);
    } else {
        write_empty_nibble_half(0xFF, out);
    }

    write_nibble_half(chunk.block_light, 0, out, true);
    if (has_upper_blocks) {
        write_nibble_half(chunk.block_light, 16384, out, true);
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
