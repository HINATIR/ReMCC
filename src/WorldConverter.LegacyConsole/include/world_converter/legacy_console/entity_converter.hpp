#pragma once

#include "world_converter/nbt/nbt.hpp"

#include <optional>
#include <string>
#include <vector>

namespace world_converter::legacy_console {

struct EntityConvertOptions {
    bool classic_bounds_check = true; // Clamp/filter TileEntities outside [-432, 431]
    bool is_the_end = false;
    bool retain_spawner_settings = false;
};

/// Maps a Java Entity ID (e.g. "minecraft:pig" or "Pig") to Wii U Console ID, or nullopt if unsupported.
[[nodiscard]] std::optional<std::string> map_entity_id(const std::string& pc_id);

/// Maps a Java TileEntity ID (e.g. "minecraft:chest" or "Chest") to Wii U Console ID, or nullopt if unsupported.
[[nodiscard]] std::optional<std::string> map_tile_entity_id(const std::string& pc_id);

/// Maps a Java Item/Block string ID (e.g. "minecraft:stone") to Legacy numeric ID, or nullopt if unknown.
[[nodiscard]] std::optional<int16_t> map_item_id(const std::string& pc_item_id);

/// Converts Java Entities list to Wii U Console Entities list (filtering unsupported & converting IDs/items).
[[nodiscard]] std::vector<nbt::NbtCompound> convert_entities(
    const std::vector<nbt::NbtCompound>& entities,
    const EntityConvertOptions& options = {});

/// Converts Java TileEntities list to Wii U Console TileEntities list.
[[nodiscard]] std::vector<nbt::NbtCompound> convert_tile_entities(
    const std::vector<nbt::NbtCompound>& tile_entities,
    const EntityConvertOptions& options = {});

} // namespace world_converter::legacy_console
