#include "world_converter/block_mapping/block_mapper.hpp"

#include <algorithm>

namespace world_converter::block_mapping {

namespace {

bool contains_or_wildcard(const std::vector<int32_t>& list, int32_t value) {
    if (list.empty()) {
        return true;
    }
    for (int32_t v : list) {
        if (v == -1 || v == value) {
            return true;
        }
    }
    return false;
}

} // namespace

BlockMapper::BlockMapper(BlockMapperOptions options)
    : options_(std::move(options)) {}

void BlockMapper::register_known_block(uint8_t id, std::vector<uint8_t> allowed_data) {
    known_blocks_.insert(id);
    if (!allowed_data.empty()) {
        allowed_data_[id] = std::move(allowed_data);
    }
}

bool BlockMapper::is_known_block(uint8_t id) const noexcept {
    return known_blocks_.contains(id);
}

MappedBlock BlockMapper::map_block(uint8_t id, uint8_t data, uint8_t block_light, int y) const {
    uint8_t out_id = id;
    uint8_t out_data = (id == 0) ? 0 : data;
    uint8_t out_light = block_light;

    if (!is_known_block(out_id)) {
        if (auto it = options_.unimplemented_replacements.find(out_id);
            it != options_.unimplemented_replacements.end()) {
            out_id = it->second.to_block;
            out_data = it->second.to_data;
        } else {
            out_id = options_.unknown_fallback_block;
            out_data = options_.unknown_fallback_data;
        }
    } else {
        if (options_.swap_legacy_console_fences) {
            switch (out_id) {
                case 186: out_id = 187; break; // Dark Oak Fence Gate -> Acacia Fence Gate
                case 187: out_id = 186; break; // Acacia Fence Gate -> Dark Oak Fence Gate
                case 191: out_id = 192; break; // Dark Oak Fence -> Acacia Fence
                case 192: out_id = 191; break; // Acacia Fence -> Dark Oak Fence
                default: break;
            }
        }
        if (options_.replace_blocks) {
            for (const auto& rule : options_.block_changes) {
                if (rule.from_block == 10000) {
                    continue;
                }
                if ((rule.from_block == -1 || static_cast<int32_t>(out_id) == rule.from_block) &&
                    contains_or_wildcard(rule.layers, y) &&
                    contains_or_wildcard(rule.from_data, static_cast<int32_t>(out_data))) {
                    out_id = rule.to_block;
                    if (rule.to_data != -1) {
                        out_data = static_cast<uint8_t>(rule.to_data & 0x0F);
                    }
                    if (rule.to_block_light != -1) {
                        out_light = static_cast<uint8_t>(rule.to_block_light & 0x0F);
                    }
                    break;
                }
            }
        }
    }

    if (options_.data_validation && out_data > 0) {
        auto it = allowed_data_.find(out_id);
        if (it != allowed_data_.end() && !it->second.empty()) {
            const auto& valid = it->second;
            if (std::find(valid.begin(), valid.end(), out_data) == valid.end()) {
                out_data = valid.front();
            }
        } else {
            out_data = 0;
        }
    }

    return MappedBlock{out_id, out_data, out_light};
}

uint8_t BlockMapper::map_biome(uint8_t biome_id) const {
    if (!options_.replace_biomes) {
        return biome_id;
    }
    for (const auto& rule : options_.biome_changes) {
        if (rule.from_biome == 1000 || static_cast<int32_t>(biome_id) == rule.from_biome) {
            return rule.to_biome;
        }
    }
    return biome_id;
}

BlockMapper BlockMapper::create_default_legacy(BlockMapperOptions options) {
    BlockMapper mapper(std::move(options));
    std::vector<uint8_t> all_4bit = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};

    // Core pre-Flattening block IDs (0..175 + Legacy Console 176..252 subset from BlockDataValues.cs).
    // Note: 137 (Command Block), 210/211 (Repeating/Chain Command Block),
    // 217 (Structure Void), 255 (Structure Block) are intentionally NOT registered as known,
    // so they are handled by unimplemented_replacements / unknown_fallback_block.
    for (uint16_t id = 0; id <= 197; ++id) {
        if (id == 137) {
            continue;
        }
        mapper.register_known_block(static_cast<uint8_t>(id), all_4bit);
    }
    mapper.register_known_block(166, {0});                    // Barrier (no metadata variants)
    mapper.register_known_block(177, {2, 3, 4, 5});              // Wall Banner
    mapper.register_known_block(179, {0, 1, 2});                 // Red Sandstone
    mapper.register_known_block(180, {0, 1, 2, 3, 4, 5, 6, 7});  // Red Sandstone Stairs
    mapper.register_known_block(181, {0, 8});                    // Double Red Sandstone Slab
    mapper.register_known_block(182, {0, 8});                    // Red Sandstone Slab
    mapper.register_known_block(212, {0, 1, 2, 3});              // Frosted Ice
    mapper.register_known_block(251, all_4bit);                  // Concrete
    mapper.register_known_block(252, all_4bit);                  // Concrete Powder

    // Override specific metadata ranges observed in BlockDataValues.cs
    mapper.register_known_block(1, {0, 1, 2, 3, 4, 5, 6});       // Stone / Granite / Diorite / Andesite
    mapper.register_known_block(3, {0, 1, 2});                   // Dirt / Coarse / Podzol
    mapper.register_known_block(5, {0, 1, 2, 3, 4, 5});          // Planks
    mapper.register_known_block(12, {0, 1});                     // Sand / Red Sand
    return mapper;
}

} // namespace world_converter::block_mapping
