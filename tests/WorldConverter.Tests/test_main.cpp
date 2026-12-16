#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "world_converter/block_mapping/block_mapper.hpp"
#include "world_converter/block_mapping/module_info.hpp"
#include "world_converter/core/binary_io.hpp"
#include "world_converter/core/compression.hpp"
#include "world_converter/core/module_info.hpp"
#include "world_converter/core/rle.hpp"
#include "world_converter/java/anvil_chunk.hpp"
#include "world_converter/java/mca_file.hpp"
#include "world_converter/java/module_info.hpp"
#include "world_converter/java/world_directory.hpp"
#include "world_converter/legacy_console/console_region.hpp"
#include "world_converter/legacy_console/entity_converter.hpp"
#include "world_converter/legacy_console/level_dat_converter.hpp"
#include "world_converter/legacy_console/module_info.hpp"
#include "world_converter/legacy_console/tu17_chunk.hpp"
#include "world_converter/legacy_console/tu17_converter.hpp"
#include "world_converter/nbt/module_info.hpp"
#include "world_converter/nbt/nbt.hpp"
#include "world_converter/save_format/module_info.hpp"
#include "world_converter/save_format/wiiu_save.hpp"

namespace {

int g_failures = 0;

void expect_true(bool cond, const char* label) {
    if (!cond) {
        std::cerr << "[FAIL] " << label << ": expected true\n";
        ++g_failures;
    }
}

template <typename T>
void expect_eq(const T& actual, const T& expected, const char* label) {
    if (actual != expected) {
        std::cerr << "[FAIL] " << label << ": mismatch\n";
        ++g_failures;
    }
}

void test_module_names() {
    expect_eq(world_converter::core::module_name(), std::string_view("WorldConverter.Core"), "Core");
    expect_eq(world_converter::nbt::module_name(), std::string_view("WorldConverter.NBT"), "NBT");
    expect_eq(world_converter::block_mapping::module_name(), std::string_view("WorldConverter.BlockMapping"), "BlockMapping");
    expect_eq(world_converter::java::module_name(), std::string_view("WorldConverter.Java"), "Java");
    expect_eq(world_converter::legacy_console::module_name(), std::string_view("WorldConverter.LegacyConsole"), "LegacyConsole");
    expect_eq(world_converter::save_format::module_name(), std::string_view("WorldConverter.SaveFormat"), "SaveFormat");
}

void test_binary_io_and_rle_and_zlib() {
    using namespace world_converter::core;

    std::vector<uint8_t> buf;
    write_u16_be(buf, 0x1234);
    write_u24_be(buf, 0xABCDEF);
    write_i32_be(buf, -42);
    expect_eq(read_u16_be(buf, 0), uint16_t{0x1234}, "read_u16_be");
    expect_eq(read_u24_be(buf, 2), uint32_t{0xABCDEF}, "read_u24_be");
    expect_eq(read_i32_be(buf, 5), int32_t{-42}, "read_i32_be");

    // RLE round-trip including 0xFF runs of length 1, 2, 3, 5, and normal runs
    const std::vector<uint8_t> rle_src = {
        0x01, 0x02, 0x03, 0x03, 0x03, 0x03, 0x03,
        0xFF,
        0x10,
        0xFF, 0xFF,
        0x20,
        0xFF, 0xFF, 0xFF,
        0x30,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x40
    };
    const auto encoded = encode_rle_ff(rle_src);
    const auto decoded = decode_rle_ff(encoded);
    expect_eq(decoded, rle_src, "RLE round-trip");

    // Zlib round-trip
    const auto z = compress_zlib(rle_src);
    const auto uz = decompress_zlib(z);
    expect_eq(uz, rle_src, "Zlib round-trip");
}

void test_nbt_roundtrip() {
    using namespace world_converter::nbt;

    NbtCompound level;
    level.insert_or_assign("xPos", NbtTag{int32_t{3}});
    level.insert_or_assign("zPos", NbtTag{int32_t{-2}});
    level.insert_or_assign("LevelName", NbtTag{std::string("TestWorld")});
    level.insert_or_assign("Blocks", NbtTag{NbtByteArray{1, 2, 3, 4}});
    level.insert_or_assign("HeightMap", NbtTag{NbtIntArray{64, 65, 66}});

    NbtDocument doc;
    doc.root_name = "";
    doc.root.insert_or_assign("Level", NbtTag{std::move(level)});

    const auto bytes = write_nbt(doc);
    const auto parsed = read_nbt(bytes);

    const auto* p_level = parsed.root.at("Level").as_compound();
    expect_true(p_level != nullptr, "NBT Level compound present");
    if (p_level) {
        expect_eq(p_level->at("xPos").as_int().value_or(0), int32_t{3}, "NBT xPos");
        expect_eq(p_level->at("zPos").as_int().value_or(0), int32_t{-2}, "NBT zPos");
        expect_eq(*p_level->at("LevelName").as_string(), std::string("TestWorld"), "NBT LevelName");
        expect_eq(p_level->at("Blocks").as_byte_array()->size(), size_t{4}, "NBT Blocks size");
        expect_eq(p_level->at("HeightMap").as_int_array()->at(1), int32_t{65}, "NBT HeightMap[1]");
    }
}

void test_block_mapper() {
    using namespace world_converter::block_mapping;

    BlockMapperOptions opts;
    opts.data_validation = true;
    opts.replace_blocks = true;
    opts.replace_biomes = true;
    opts.unknown_fallback_block = 1;
    opts.unknown_fallback_data = 0;
    opts.block_changes.push_back(BlockChangeRule{3, {-1}, {64}, 2, 0, -1}); // Dirt at y=64 -> Grass
    opts.biome_changes.push_back(BiomeChangeRule{1000, 4}); // All biomes -> Forest (4)

    auto mapper = BlockMapper::create_default_legacy(opts);

    // Known block with valid metadata
    const auto stone = mapper.map_block(1, 3, 0, 10);
    expect_eq(stone.id, uint8_t{1}, "Stone ID");
    expect_eq(stone.data, uint8_t{3}, "Stone Diorite data");

    // Known block with invalid metadata (clamped to first allowed = 0)
    const auto invalid_dirt = mapper.map_block(3, 12, 0, 10);
    expect_eq(invalid_dirt.id, uint8_t{3}, "Dirt ID");
    expect_eq(invalid_dirt.data, uint8_t{0}, "Invalid dirt data clamped");

    // Block replacement rule at y=64
    const auto replaced = mapper.map_block(3, 0, 5, 64);
    expect_eq(replaced.id, uint8_t{2}, "Dirt replaced with Grass at y=64");

    // Unknown block fallback
    const auto unknown = mapper.map_block(250, 7, 0, 10);
    expect_eq(unknown.id, uint8_t{1}, "Unknown block fallback ID");
    expect_eq(unknown.data, uint8_t{0}, "Unknown block fallback data");

    // Biome mapping
    expect_eq(mapper.map_biome(1), uint8_t{4}, "Biome mapped to 4");

    // Fence/Fence Gate IDs preserved by default (186, 187, 191, 192)
    const auto fg_186 = mapper.map_block(186, 5, 0, 64);
    expect_eq(fg_186.id, uint8_t{186}, "186 Dark Oak Fence Gate preserved");
    expect_eq(fg_186.data, uint8_t{5}, "186 data preserved");

    const auto fg_187 = mapper.map_block(187, 3, 0, 64);
    expect_eq(fg_187.id, uint8_t{187}, "187 Acacia Fence Gate preserved");
    expect_eq(fg_187.data, uint8_t{3}, "187 data preserved");

    const auto f_191 = mapper.map_block(191, 0, 0, 64);
    expect_eq(f_191.id, uint8_t{191}, "191 Dark Oak Fence preserved");

    const auto f_192 = mapper.map_block(192, 0, 0, 64);
    expect_eq(f_192.id, uint8_t{192}, "192 Acacia Fence preserved");

    // Wool color preserved by default (35, data=14 Red Wool)
    const auto wool = mapper.map_block(35, 14, 0, 64);
    expect_eq(wool.id, uint8_t{35}, "Wool ID preserved");
    expect_eq(wool.data, uint8_t{14}, "Wool color preserved");

    // Unimplemented block replacement settings (Command Blocks, Structure Void, Structure Block)
    BlockMapperOptions unimpl_opts;
    unimpl_opts.unknown_fallback_block = 0; // Air for unspecified unimplemented blocks
    unimpl_opts.set_command_blocks_replacement(152, 0); // 137, 210, 211 -> Redstone Block
    unimpl_opts.set_structure_blocks_replacement(20, 0, 1, 6); // 217 -> Glass, 255 -> Polished Andesite

    auto unimpl_mapper = BlockMapper::create_default_legacy(unimpl_opts);
    expect_eq(unimpl_mapper.map_block(137, 0, 0, 64).id, uint8_t{152}, "Command Block 137 -> 152");
    expect_eq(unimpl_mapper.map_block(210, 1, 0, 64).id, uint8_t{152}, "Repeating Command Block 210 -> 152");
    expect_eq(unimpl_mapper.map_block(211, 2, 0, 64).id, uint8_t{152}, "Chain Command Block 211 -> 152");
    expect_eq(unimpl_mapper.map_block(217, 0, 0, 64).id, uint8_t{20}, "Structure Void 217 -> 20");
    const auto sb = unimpl_mapper.map_block(255, 0, 0, 64);
    expect_eq(sb.id, uint8_t{1}, "Structure Block 255 -> 1");
    expect_eq(sb.data, uint8_t{6}, "Structure Block 255 data -> 6");
    expect_eq(unimpl_mapper.map_block(166, 0, 0, 64).id, uint8_t{166}, "Barrier 166 preserved");
}

void test_end_to_end_java_to_wiiu() {
    using namespace world_converter;

    // 1. Build a synthetic Java Anvil chunk NBT
    nbt::NbtCompound sec0;
    sec0.insert_or_assign("Y", nbt::NbtTag{int8_t{0}});
    nbt::NbtByteArray blocks(4096, 0);
    // Place Stone (ID=1) at (x=2, ly=3, z=4) -> Anvil index (ly<<8)|(z<<4)|x
    blocks[(3 << 8) | (4 << 4) | 2] = 1;
    sec0.insert_or_assign("Blocks", nbt::NbtTag{std::move(blocks)});

    nbt::NbtByteArray sec_data(2048, 0);
    // Set data=5 (Andesite) at (x=2, ly=3, z=4)
    const size_t pos = (3 << 8) | (4 << 4) | 2;
    sec_data[pos >> 1] = static_cast<uint8_t>((pos & 1u) ? (5 << 4) : 5);
    sec0.insert_or_assign("Data", nbt::NbtTag{std::move(sec_data)});
    sec0.insert_or_assign("BlockLight", nbt::NbtTag{nbt::NbtByteArray(2048, 0x00)});
    sec0.insert_or_assign("SkyLight", nbt::NbtTag{nbt::NbtByteArray(2048, 0xFF)});

    nbt::NbtList sections;
    sections.element_type = nbt::TagType::Compound;
    sections.elements.push_back(nbt::NbtTag{std::move(sec0)});

    nbt::NbtByteArray biomes(256, 0);
    // Set biome at (x=5, z=1) -> Java index (z<<4)|x = (1<<4)|5 = 21
    biomes[(1 << 4) | 5] = 21;

    nbt::NbtCompound level;
    level.insert_or_assign("xPos", nbt::NbtTag{int32_t{0}});
    level.insert_or_assign("zPos", nbt::NbtTag{int32_t{0}});
    level.insert_or_assign("Sections", nbt::NbtTag{std::move(sections)});
    level.insert_or_assign("HeightMap", nbt::NbtTag{nbt::NbtIntArray(256, 64)});
    level.insert_or_assign("Biomes", nbt::NbtTag{std::move(biomes)});

    nbt::NbtDocument doc;
    doc.root.insert_or_assign("Level", nbt::NbtTag{std::move(level)});
    const auto nbt_bytes = nbt::write_nbt(doc);
    const auto compressed_nbt = core::compress_zlib(nbt_bytes);

    // 2. Wrap into an MCA file stream and read back via McaFile + AnvilChunk
    const size_t chunk_total_bytes = 5 + compressed_nbt.size();
    const uint8_t sector_count = static_cast<uint8_t>((chunk_total_bytes + java::McaFile::kSectorBytes - 1) / java::McaFile::kSectorBytes);
    std::vector<uint8_t> mca_bytes((1 + static_cast<size_t>(sector_count)) * java::McaFile::kSectorBytes, 0);
    mca_bytes[0] = 0x00; mca_bytes[1] = 0x00; mca_bytes[2] = 0x01; mca_bytes[3] = sector_count;
    const size_t s1 = java::McaFile::kSectorBytes;
    const uint32_t mca_len = static_cast<uint32_t>(compressed_nbt.size() + 1);
    mca_bytes[s1] = static_cast<uint8_t>((mca_len >> 24) & 0xFF);
    mca_bytes[s1 + 1] = static_cast<uint8_t>((mca_len >> 16) & 0xFF);
    mca_bytes[s1 + 2] = static_cast<uint8_t>((mca_len >> 8) & 0xFF);
    mca_bytes[s1 + 3] = static_cast<uint8_t>(mca_len & 0xFF);
    mca_bytes[s1 + 4] = 2; // Zlib
    std::copy(compressed_nbt.begin(), compressed_nbt.end(), mca_bytes.begin() + static_cast<std::ptrdiff_t>(s1 + 5));

    std::string mca_str(reinterpret_cast<const char*>(mca_bytes.data()), mca_bytes.size());
    std::istringstream iss(mca_str, std::ios::binary);
    const auto mca = java::McaFile::from_stream(iss);
    const auto raw_chunk = mca.read_raw_chunk(0, 0);
    expect_true(raw_chunk.has_value(), "E2E raw_chunk present");

    const auto anvil = java::AnvilChunk::from_raw_chunk(*raw_chunk);
    expect_eq(anvil.x_pos, int32_t{0}, "E2E anvil xPos");
    expect_eq(anvil.sections.size(), size_t{1}, "E2E anvil sections count");

    // 3. Convert AnvilChunk -> TU17ChunkData
    const auto mapper = block_mapping::BlockMapper::create_default_legacy();
    const auto tu17 = legacy_console::convert_anvil_to_tu17(anvil, mapper);
    // Verify TU17 block index: (Y*4096) + (y*256) + (x*16) + z = 0 + 3*256 + 2*16 + 4
    expect_eq(tu17.blocks[3 * 256 + 2 * 16 + 4], uint8_t{1}, "E2E TU17 block ID at (2,3,4)");
    expect_eq(legacy_console::tu17_nibble_get(tu17.block_data, 2, 3, 4), uint8_t{5}, "E2E TU17 block data at (2,3,4)");
    // Verify transposed biome: dst[(x<<4)|z] = src[(z<<4)|x]
    expect_eq(tu17.biomes[(5 << 4) | 1], uint8_t{21}, "E2E TU17 transposed biome");

    // 4. Build Wii U chunk payload & Console region (.mcr)
    const auto wiiu_chunk = legacy_console::build_wiiu_chunk_payload(tu17);
    expect_eq(wiiu_chunk[0], uint8_t{0x80}, "E2E Wii U chunk header magic 0x80");

    // Verify quadrant selection (Classic Overworld = 27x27 = 729 chunks)
    const auto indices = legacy_console::select_quadrant_chunks(java::Dimension::Overworld, 0, 0, false);
    expect_eq(indices.size(), size_t{729}, "E2E Classic Overworld quadrant chunk count");

    legacy_console::ConsoleRegionWriter region_writer;
    region_writer.set_chunk(0, wiiu_chunk);
    const auto region_bytes = region_writer.build();
    expect_true(region_bytes.size() >= 8192 && (region_bytes.size() % 4096 == 0), "E2E Console region 4KB aligned");

    // 5. Pack into WiiUSaveContainer & CompressWII, then round-trip verify
    save_format::WiiUSaveContainer container;
    container.add_file("region\\r.0.0.mcr", region_bytes);
    container.add_file("level.dat", nbt_bytes);

    const auto uncompressed_save = container.build_uncompressed();
    const auto compressed_save = save_format::WiiUSaveContainer::compress_wiiu(uncompressed_save);
    const auto roundtrip_uncompressed = save_format::WiiUSaveContainer::decompress_wiiu(compressed_save);
    expect_eq(roundtrip_uncompressed, uncompressed_save, "E2E CompressWII round-trip");

    const auto parsed_container = save_format::WiiUSaveContainer::parse_uncompressed(roundtrip_uncompressed);
    expect_eq(parsed_container.files().size(), size_t{2}, "E2E parsed container file count");
    expect_eq(parsed_container.files()[0].path, std::string("region\\r.0.0.mcr"), "E2E entry 0 path");
    expect_eq(parsed_container.files()[0].data, region_bytes, "E2E entry 0 region bytes");
    expect_eq(parsed_container.files()[1].path, std::string("level.dat"), "E2E entry 1 path");
    expect_eq(parsed_container.files()[1].data, nbt_bytes, "E2E entry 1 level.dat bytes");
}

void test_reject_java_113_plus() {
    using namespace world_converter;

    // 1. level.dat with 1.12.2 (DataVersion 1343) must succeed
    {
        nbt::NbtCompound ver;
        ver.insert_or_assign("Id", nbt::NbtTag{int32_t{1343}});
        nbt::NbtCompound data;
        data.insert_or_assign("Version", nbt::NbtTag{std::move(ver)});
        nbt::NbtDocument doc;
        doc.root.insert_or_assign("Data", nbt::NbtTag{std::move(data)});
        const auto bytes = nbt::write_nbt(doc);
        const auto parsed = java::JavaWorldDirectory::parse_and_validate_level_dat(bytes);
        expect_true(parsed.root.contains("Data"), "1.12.2 level.dat accepted");
    }

    // 2. level.dat with 1.13 (DataVersion 1519) must throw
    {
        nbt::NbtCompound ver;
        ver.insert_or_assign("Id", nbt::NbtTag{int32_t{1519}});
        nbt::NbtCompound data;
        data.insert_or_assign("Version", nbt::NbtTag{std::move(ver)});
        nbt::NbtDocument doc;
        doc.root.insert_or_assign("Data", nbt::NbtTag{std::move(data)});
        const auto bytes = nbt::write_nbt(doc);
        bool threw = false;
        try {
            (void)java::JavaWorldDirectory::parse_and_validate_level_dat(bytes);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        expect_true(threw, "1.13 level.dat rejected");
    }

    // 3. Chunk with DataVersion 1519 must throw
    {
        nbt::NbtCompound level;
        level.insert_or_assign("xPos", nbt::NbtTag{int32_t{0}});
        level.insert_or_assign("zPos", nbt::NbtTag{int32_t{0}});
        nbt::NbtDocument doc;
        doc.root.insert_or_assign("DataVersion", nbt::NbtTag{int32_t{1519}});
        doc.root.insert_or_assign("Level", nbt::NbtTag{std::move(level)});
        const auto bytes = nbt::write_nbt(doc);
        bool threw = false;
        try {
            (void)java::AnvilChunk::from_nbt_bytes(bytes);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        expect_true(threw, "1.13 chunk DataVersion rejected");
    }

    // 4. Chunk with Palette section (even without DataVersion) must throw
    {
        nbt::NbtCompound sec;
        sec.insert_or_assign("Y", nbt::NbtTag{int8_t{0}});
        sec.insert_or_assign("Palette", nbt::NbtTag{nbt::NbtList{nbt::TagType::Compound, {}}});
        nbt::NbtList secs;
        secs.element_type = nbt::TagType::Compound;
        secs.elements.push_back(nbt::NbtTag{std::move(sec)});
        nbt::NbtCompound level;
        level.insert_or_assign("Sections", nbt::NbtTag{std::move(secs)});
        nbt::NbtDocument doc;
        doc.root.insert_or_assign("Level", nbt::NbtTag{std::move(level)});
        const auto bytes = nbt::write_nbt(doc);
        bool threw = false;
        try {
            (void)java::AnvilChunk::from_nbt_bytes(bytes);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        expect_true(threw, "1.13+ Palette section rejected");
    }

    // 5. 1.18+ chunk with lowercase 'sections' at root must throw
    {
        nbt::NbtDocument doc;
        doc.root.insert_or_assign("sections", nbt::NbtTag{nbt::NbtList{nbt::TagType::Compound, {}}});
        const auto bytes = nbt::write_nbt(doc);
        bool threw = false;
        try {
            (void)java::AnvilChunk::from_nbt_bytes(bytes);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        expect_true(threw, "1.18+ root 'sections' rejected");
    }
}

void test_real_wiiu_save_if_present() {
    using namespace world_converter;

    // Locate resource/260821203748 relative to repo root if available
    std::filesystem::path sample_path;
    for (const auto& candidate : {
             std::filesystem::path("resource/260821203748"),
             std::filesystem::path("../../../resource/260821203748"),
             std::filesystem::path("../../../../resource/260821203748")}) {
        if (std::filesystem::is_regular_file(candidate)) {
            sample_path = candidate;
            break;
        }
    }
    if (sample_path.empty()) {
        return;
    }

    std::ifstream ifs(sample_path, std::ios::binary);
    ifs.seekg(0, std::ios::end);
    const size_t sz = static_cast<size_t>(ifs.tellg());
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> raw(sz);
    ifs.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(sz));

    const auto uncompressed = save_format::WiiUSaveContainer::decompress_wiiu(raw);
    const auto parsed = save_format::WiiUSaveContainer::parse_uncompressed(uncompressed);
    expect_eq(parsed.files().size(), size_t{21}, "Real Wii U save file count = 21");
    expect_eq(parsed.version_flags[1], uint8_t{10}, "Real Wii U save version_flags[1] = 10");
    expect_eq(parsed.version_flags[3], uint8_t{10}, "Real Wii U save version_flags[3] = 10");

    bool found_level_dat = false;
    for (const auto& f : parsed.files()) {
        if (f.path == "level.dat") {
            found_level_dat = true;
            const auto doc = nbt::read_nbt(f.data);
            expect_true(doc.root.contains("Data"), "Real Wii U level.dat has Data compound");
        }
    }
    expect_true(found_level_dat, "Real Wii U save contains level.dat");
}

void test_entity_and_tile_entity_conversion() {
    using namespace world_converter;

    // Entities: minecraft:cow -> Cow, minecraft:item with minecraft:diamond -> Item with id=264, unknown dropped
    nbt::NbtCompound cow;
    cow.insert_or_assign("id", nbt::NbtTag{std::string("minecraft:cow")});

    nbt::NbtCompound dropped_item_inner;
    dropped_item_inner.insert_or_assign("id", nbt::NbtTag{std::string("minecraft:diamond")});
    nbt::NbtCompound item_ent;
    item_ent.insert_or_assign("id", nbt::NbtTag{std::string("minecraft:item")});
    item_ent.insert_or_assign("Item", nbt::NbtTag{std::move(dropped_item_inner)});

    nbt::NbtCompound unknown_ent;
    unknown_ent.insert_or_assign("id", nbt::NbtTag{std::string("minecraft:area_effect_cloud")});

    const auto ents = legacy_console::convert_entities({cow, item_ent, unknown_ent});
    expect_eq(ents.size(), size_t{2}, "Entities filtered to 2 supported");
    expect_eq(*ents[0].at("id").as_string(), std::string("Cow"), "Cow mapped");
    expect_eq(*ents[1].at("id").as_string(), std::string("Item"), "Item mapped");
    expect_eq(ents[1].at("Item").as_compound()->at("id").as_short().value_or(0), int16_t{264}, "Diamond item ID=264");

    // TileEntities: minecraft:chest with minecraft:stone -> Chest with id=1;
    // minecraft:sign with JSON Text1 -> Sign plain text;
    // out-of-bounds chest (x=500) -> filtered; minecraft:command_block -> filtered.
    nbt::NbtCompound chest_item;
    chest_item.insert_or_assign("id", nbt::NbtTag{std::string("minecraft:stone")});
    nbt::NbtCompound chest;
    chest.insert_or_assign("id", nbt::NbtTag{std::string("minecraft:chest")});
    chest.insert_or_assign("x", nbt::NbtTag{int32_t{10}});
    chest.insert_or_assign("z", nbt::NbtTag{int32_t{-20}});
    chest.insert_or_assign("Items", nbt::NbtTag{nbt::NbtList{nbt::TagType::Compound, {nbt::NbtTag{chest_item}}}});

    nbt::NbtCompound sign;
    sign.insert_or_assign("id", nbt::NbtTag{std::string("minecraft:sign")});
    sign.insert_or_assign("x", nbt::NbtTag{int32_t{0}});
    sign.insert_or_assign("z", nbt::NbtTag{int32_t{0}});
    sign.insert_or_assign("Text1", nbt::NbtTag{std::string("{\"text\":\"Hello\"}")});

    nbt::NbtCompound oob_chest = chest;
    oob_chest.insert_or_assign("x", nbt::NbtTag{int32_t{500}});

    nbt::NbtCompound cmd_te;
    cmd_te.insert_or_assign("id", nbt::NbtTag{std::string("minecraft:command_block")});
    cmd_te.insert_or_assign("x", nbt::NbtTag{int32_t{0}});
    cmd_te.insert_or_assign("z", nbt::NbtTag{int32_t{0}});

    const auto tes = legacy_console::convert_tile_entities({chest, sign, oob_chest, cmd_te});
    expect_eq(tes.size(), size_t{2}, "TileEntities filtered to 2");
    expect_eq(*tes[0].at("id").as_string(), std::string("Chest"), "Chest mapped");
    expect_eq(tes[0].at("Items").as_list()->elements[0].as_compound()->at("id").as_short().value_or(0),
              int16_t{1}, "Chest item stone ID=1");
    expect_eq(*tes[1].at("id").as_string(), std::string("Sign"), "Sign mapped");
    expect_eq(*tes[1].at("Text1").as_string(), std::string("Hello"), "Sign JSON text extracted");
}

void test_level_dat_conversion() {
    using namespace world_converter;

    nbt::NbtCompound jdata;
    jdata.insert_or_assign("LevelName", nbt::NbtTag{std::string("Bedwarsv2")});
    jdata.insert_or_assign("GameType", nbt::NbtTag{int32_t{1}});
    jdata.insert_or_assign("SpawnX", nbt::NbtTag{int32_t{999}}); // Out of classic bounds -> clamped to 0
    jdata.insert_or_assign("SpawnY", nbt::NbtTag{int32_t{64}});
    jdata.insert_or_assign("SpawnZ", nbt::NbtTag{int32_t{12}});
    jdata.insert_or_assign("generatorName", nbt::NbtTag{std::string("flat")});
    jdata.insert_or_assign("generatorOptions", nbt::NbtTag{std::string("3;minecraft:bedrock;1;")});

    nbt::NbtDocument java_doc;
    java_doc.root.insert_or_assign("Data", nbt::NbtTag{std::move(jdata)});

    legacy_console::LevelDatConvertOptions opts;
    opts.size_on_disk = 16039568;
    const auto out_doc = legacy_console::convert_level_dat(java_doc, opts);
    const auto* d = out_doc.root.at("Data").as_compound();
    expect_true(d != nullptr, "Wii U level.dat has Data");
    if (d) {
        expect_eq(*d->at("LevelName").as_string(), std::string("Bedwarsv2"), "LevelName");
        expect_eq(d->at("DataVersion").as_int().value_or(0), int32_t{922}, "Wii U DataVersion 922");
        expect_eq(d->at("XZSize").as_int().value_or(0), int32_t{54}, "Classic XZSize 54");
        expect_eq(d->at("SizeOnDisk").as_long().value_or(0), int64_t{16039568}, "SizeOnDisk");
        expect_eq(d->at("hasBeenInCreative").as_byte().value_or(0), int8_t{1}, "hasBeenInCreative=1");
        expect_eq(d->at("SpawnX").as_int().value_or(-1), int32_t{0}, "SpawnX clamped");
        expect_eq(d->at("SpawnZ").as_int().value_or(-1), int32_t{12}, "SpawnZ preserved");
        expect_eq(*d->at("generatorName").as_string(), std::string("flat"), "generatorName flat");
        expect_eq(d->at("generatorOptions").as_byte_array()->size(), size_t{64}, "generatorOptions 64 bytes");
        expect_true(d->contains("DimensionData"), "DimensionData present");
    }
}

} // namespace

int main() {
    test_module_names();
    test_binary_io_and_rle_and_zlib();
    test_nbt_roundtrip();
    test_block_mapper();
    test_end_to_end_java_to_wiiu();
    test_reject_java_113_plus();
    test_real_wiiu_save_if_present();
    test_entity_and_tile_entity_conversion();
    test_level_dat_conversion();

    if (g_failures != 0) {
        return 1;
    }
    std::cout << "[PASS] All WorldConverter unit and E2E tests passed.\n";
    return 0;
}
