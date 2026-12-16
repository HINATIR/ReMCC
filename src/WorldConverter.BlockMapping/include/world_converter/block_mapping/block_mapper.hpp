#pragma once

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace world_converter::block_mapping {

struct BlockChangeRule {
    int32_t from_block = -1; // -1 = any block, 10000 = unknown fallback
    std::vector<int32_t> from_data; // empty or contains -1 = any data
    std::vector<int32_t> layers;    // empty or contains -1 = any Y layer
    uint8_t to_block = 0;
    int32_t to_data = -1;        // -1 = keep original
    int32_t to_block_light = -1; // -1 = keep original
};

struct BiomeChangeRule {
    int32_t from_biome = 1000; // 1000 = any biome
    uint8_t to_biome = 1;
};

struct BlockReplacementTarget {
    uint8_t to_block = 0;
    uint8_t to_data = 0;
};

struct BlockMapperOptions {
    bool replace_blocks = false;
    bool data_validation = true;
    bool replace_biomes = false;
    bool swap_legacy_console_fences = false; // 186<->187, 191<->192 (disabled by default)
    uint8_t unknown_fallback_block = 0;
    uint8_t unknown_fallback_data = 0;
    std::unordered_map<uint8_t, BlockReplacementTarget> unimplemented_replacements;
    std::vector<BlockChangeRule> block_changes;
    std::vector<BiomeChangeRule> biome_changes;

    /// Sets replacement target for a specific unimplemented block ID (e.g. 137, 210, 211, 217, 255).
    void set_unimplemented_replacement(uint8_t from_id, uint8_t to_id, uint8_t to_data = 0) {
        unimplemented_replacements[from_id] = BlockReplacementTarget{to_id, to_data};
    }

    /// Sets replacement target for all Command Block variants (137, 210, 211).
    void set_command_blocks_replacement(uint8_t to_id, uint8_t to_data = 0) {
        set_unimplemented_replacement(137, to_id, to_data); // Command Block
        set_unimplemented_replacement(210, to_id, to_data); // Repeating Command Block
        set_unimplemented_replacement(211, to_id, to_data); // Chain Command Block
    }

    /// Sets replacement targets for Structure Void (217) and Structure Block (255).
    void set_structure_blocks_replacement(uint8_t void_to_id, uint8_t void_to_data,
                                          uint8_t struct_to_id, uint8_t struct_to_data) {
        set_unimplemented_replacement(217, void_to_id, void_to_data);     // Structure Void
        set_unimplemented_replacement(255, struct_to_id, struct_to_data); // Structure Block
    }
};

struct MappedBlock {
    uint8_t id = 0;
    uint8_t data = 0;
    uint8_t block_light = 0;
};

/// Translates and validates Java legacy block IDs/metadata and biome IDs for Wii U.
class BlockMapper {
public:
    explicit BlockMapper(BlockMapperOptions options = {});

    /// Registers a known legacy block ID and its permitted metadata values (0..15).
    void register_known_block(uint8_t id, std::vector<uint8_t> allowed_data = {0});

    /// Returns true if the block ID is known in this mapper.
    [[nodiscard]] bool is_known_block(uint8_t id) const noexcept;

    /// Maps a single block (id, data, block_light) at world Y coordinate.
    [[nodiscard]] MappedBlock map_block(uint8_t id, uint8_t data, uint8_t block_light, int y) const;

    /// Maps a biome ID according to BiomeChangeRule entries.
    [[nodiscard]] uint8_t map_biome(uint8_t biome_id) const;

    /// Creates a mapper pre-populated with core pre-Flattening block IDs and data rules.
    static BlockMapper create_default_legacy(BlockMapperOptions options = {});

private:
    BlockMapperOptions options_;
    std::unordered_set<uint8_t> known_blocks_;
    std::unordered_map<uint8_t, std::vector<uint8_t>> allowed_data_;
};

} // namespace world_converter::block_mapping
