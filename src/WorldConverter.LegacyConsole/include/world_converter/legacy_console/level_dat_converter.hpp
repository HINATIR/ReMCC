#pragma once

#include "world_converter/nbt/nbt.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace world_converter::legacy_console {

struct LevelDatConvertOptions {
    std::string fallback_world_name = "ConvertedWorld";
    bool new_gen = false;
    int64_t size_on_disk = 0;

    std::optional<std::string> world_name_override;
    std::optional<int32_t> game_type_override;
    std::optional<int8_t> difficulty_override;
    std::optional<bool> difficulty_locked_override;
    std::optional<bool> allow_commands_override;
    std::optional<bool> has_been_in_creative_override;
    std::optional<bool> hardcore_override;
    std::optional<bool> map_features_override;
    std::optional<bool> spawn_bonus_chest_override;
    std::optional<std::string> generator_name_override;
    bool only_world_name_from_java = false;
};

/// Builds a complete Wii U level.dat NbtDocument from Java level.dat (and optional Wii U template).
[[nodiscard]] nbt::NbtDocument convert_level_dat(
    const nbt::NbtDocument& java_level_dat,
    const LevelDatConvertOptions& options = {},
    const std::optional<nbt::NbtDocument>& wiiu_template = std::nullopt);

} // namespace world_converter::legacy_console
