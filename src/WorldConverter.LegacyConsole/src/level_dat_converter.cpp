#include "world_converter/legacy_console/level_dat_converter.hpp"

#include <algorithm>
#include <cctype>

namespace world_converter::legacy_console {

namespace {

int32_t clamp_classic_xz(int32_t v) {
    return (v > 431 || v < -432) ? 0 : v;
}

void set_default_if_missing(nbt::NbtCompound& data, const char* key, nbt::NbtTag val) {
    if (!data.contains(key)) {
        data.insert_or_assign(key, std::move(val));
    }
}

int8_t read_byte_or(const nbt::NbtCompound& c, const char* key, int8_t def) {
    if (auto it = c.find(key); it != c.end()) {
        if (auto v = it->second.as_byte()) return *v;
        if (auto v = it->second.as_int()) return static_cast<int8_t>(*v);
    }
    return def;
}

int32_t read_int_or(const nbt::NbtCompound& c, const char* key, int32_t def) {
    if (auto it = c.find(key); it != c.end()) {
        if (auto v = it->second.as_int()) return *v;
        if (auto v = it->second.as_byte()) return static_cast<int32_t>(*v);
    }
    return def;
}

int64_t read_long_or(const nbt::NbtCompound& c, const char* key, int64_t def) {
    if (auto it = c.find(key); it != c.end()) {
        if (auto v = it->second.as_long()) return *v;
        if (auto v = it->second.as_int()) return static_cast<int64_t>(*v);
    }
    return def;
}

std::string map_generator_name(const nbt::NbtCompound& src) {
    auto it = src.find("generatorName");
    if (it == src.end()) {
        return "default";
    }
    const auto* s = it->second.as_string();
    if (!s) {
        return "default";
    }
    std::string lower = *s;
    for (char& ch : lower) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (lower == "flat") {
        return "flat";
    }
    return "default";
}

} // namespace

nbt::NbtDocument convert_level_dat(
    const nbt::NbtDocument& java_level_dat,
    const LevelDatConvertOptions& options,
    const std::optional<nbt::NbtDocument>& wiiu_template) {
    nbt::NbtDocument out_doc;
    nbt::NbtCompound data;

    if (wiiu_template) {
        out_doc.root_name = wiiu_template->root_name;
        if (auto it = wiiu_template->root.find("Data"); it != wiiu_template->root.end()) {
            if (const auto* d = it->second.as_compound()) {
                data = *d;
            }
        }
    }

    const nbt::NbtCompound* java_data = nullptr;
    if (auto it = java_level_dat.root.find("Data"); it != java_level_dat.root.end()) {
        java_data = it->second.as_compound();
    }

    // Ensure all standard Wii U Data tags exist with valid defaults (matching real Wii U level.dat).
    if (!data.contains("DimensionData")) {
        nbt::NbtCompound dim_data;
        dim_data.insert_or_assign("1", nbt::NbtTag{nbt::NbtCompound{}});
        data.insert_or_assign("DimensionData", nbt::NbtTag{std::move(dim_data)});
    }
    set_default_if_missing(data, "allowCommands", nbt::NbtTag{int8_t{0}});
    set_default_if_missing(data, "Difficulty", nbt::NbtTag{int8_t{1}});
    set_default_if_missing(data, "DifficultyLocked", nbt::NbtTag{int8_t{0}});
    set_default_if_missing(data, "hardcore", nbt::NbtTag{int8_t{0}});
    set_default_if_missing(data, "hasBeenInCreative", nbt::NbtTag{int8_t{0}});
    set_default_if_missing(data, "hasStronghold", nbt::NbtTag{int8_t{0}});
    set_default_if_missing(data, "hasStrongholdEndPortal", nbt::NbtTag{int8_t{0}});
    set_default_if_missing(data, "initialized", nbt::NbtTag{int8_t{1}});
    set_default_if_missing(data, "MapFeatures", nbt::NbtTag{int8_t{1}});
    set_default_if_missing(data, "ModernEnd", nbt::NbtTag{int8_t{1}});
    set_default_if_missing(data, "newSeaLevel", nbt::NbtTag{int8_t{1}});
    set_default_if_missing(data, "raining", nbt::NbtTag{int8_t{0}});
    set_default_if_missing(data, "spawnBonusChest", nbt::NbtTag{int8_t{0}});
    set_default_if_missing(data, "thundering", nbt::NbtTag{int8_t{0}});

    set_default_if_missing(data, "BiomeCentreXChunk", nbt::NbtTag{int32_t{0}});
    set_default_if_missing(data, "BiomeCentreZChunk", nbt::NbtTag{int32_t{0}});
    set_default_if_missing(data, "BiomeScale", nbt::NbtTag{int32_t{0}});
    set_default_if_missing(data, "clearWeatherTime", nbt::NbtTag{int32_t{0}});
    set_default_if_missing(data, "rainTime", nbt::NbtTag{int32_t{0}});
    set_default_if_missing(data, "thunderTime", nbt::NbtTag{int32_t{0}});
    set_default_if_missing(data, "generatorVersion", nbt::NbtTag{int32_t{0}});
    set_default_if_missing(data, "HellScale", nbt::NbtTag{int32_t{3}});
    set_default_if_missing(data, "StrongholdEndPortalX", nbt::NbtTag{int32_t{0}});
    set_default_if_missing(data, "StrongholdEndPortalZ", nbt::NbtTag{int32_t{0}});
    set_default_if_missing(data, "StrongholdX", nbt::NbtTag{int32_t{0}});
    set_default_if_missing(data, "StrongholdY", nbt::NbtTag{int32_t{0}});
    set_default_if_missing(data, "StrongholdZ", nbt::NbtTag{int32_t{0}});
    set_default_if_missing(data, "LastPlayed", nbt::NbtTag{int64_t{0}});

    if (java_data && !options.only_world_name_from_java) {
        std::string level_name = options.fallback_world_name;
        if (auto it = java_data->find("LevelName"); it != java_data->end()) {
            if (const auto* s = it->second.as_string(); s && !s->empty()) {
                level_name = *s;
            }
        }
        if (options.world_name_override && !options.world_name_override->empty()) {
            level_name = *options.world_name_override;
        }
        data.insert_or_assign("LevelName", nbt::NbtTag{level_name});

        const int32_t game_type = options.game_type_override.value_or(read_int_or(*java_data, "GameType", 0));
        data.insert_or_assign("GameType", nbt::NbtTag{game_type});
        if (options.has_been_in_creative_override.has_value()) {
            data.insert_or_assign("hasBeenInCreative",
                                   nbt::NbtTag{int8_t{*options.has_been_in_creative_override ? 1 : 0}});
        } else if (game_type == 1) {
            data.insert_or_assign("hasBeenInCreative", nbt::NbtTag{int8_t{1}});
        }

        data.insert_or_assign("Difficulty",
                               nbt::NbtTag{options.difficulty_override.value_or(read_byte_or(*java_data, "Difficulty", 1))});
        data.insert_or_assign("DifficultyLocked",
                               nbt::NbtTag{options.difficulty_locked_override.has_value()
                                               ? int8_t{*options.difficulty_locked_override ? 1 : 0}
                                               : read_byte_or(*java_data, "DifficultyLocked", 0)});
        data.insert_or_assign("allowCommands",
                               nbt::NbtTag{options.allow_commands_override.has_value()
                                               ? int8_t{*options.allow_commands_override ? 1 : 0}
                                               : read_byte_or(*java_data, "allowCommands", 0)});
        data.insert_or_assign("hardcore",
                               nbt::NbtTag{options.hardcore_override.has_value()
                                               ? int8_t{*options.hardcore_override ? 1 : 0}
                                               : read_byte_or(*java_data, "hardcore", 0)});
        data.insert_or_assign("MapFeatures",
                               nbt::NbtTag{options.map_features_override.has_value()
                                               ? int8_t{*options.map_features_override ? 1 : 0}
                                               : read_byte_or(*java_data, "MapFeatures", 1)});
        if (options.spawn_bonus_chest_override.has_value()) {
            data.insert_or_assign("spawnBonusChest",
                                   nbt::NbtTag{int8_t{*options.spawn_bonus_chest_override ? 1 : 0}});
        }
        data.insert_or_assign("raining", nbt::NbtTag{read_byte_or(*java_data, "raining", 0)});
        data.insert_or_assign("thundering", nbt::NbtTag{read_byte_or(*java_data, "thundering", 0)});

        data.insert_or_assign("rainTime", nbt::NbtTag{read_int_or(*java_data, "rainTime", 0)});
        data.insert_or_assign("thunderTime", nbt::NbtTag{read_int_or(*java_data, "thunderTime", 0)});
        data.insert_or_assign("clearWeatherTime", nbt::NbtTag{read_int_or(*java_data, "clearWeatherTime", 0)});

        int32_t sx = read_int_or(*java_data, "SpawnX", 0);
        const int32_t sy = read_int_or(*java_data, "SpawnY", 64);
        int32_t sz = read_int_or(*java_data, "SpawnZ", 0);
        if (!options.new_gen) {
            sx = clamp_classic_xz(sx);
            sz = clamp_classic_xz(sz);
        }
        data.insert_or_assign("SpawnX", nbt::NbtTag{sx});
        data.insert_or_assign("SpawnY", nbt::NbtTag{sy});
        data.insert_or_assign("SpawnZ", nbt::NbtTag{sz});

        data.insert_or_assign("RandomSeed", nbt::NbtTag{read_long_or(*java_data, "RandomSeed", 0)});
        data.insert_or_assign("Time", nbt::NbtTag{read_long_or(*java_data, "Time", 100)});
        data.insert_or_assign("DayTime", nbt::NbtTag{read_long_or(*java_data, "DayTime", 0)});
        data.insert_or_assign("LastPlayed", nbt::NbtTag{read_long_or(*java_data, "LastPlayed", 0)});
        std::string gen_name = map_generator_name(*java_data);
        if (options.generator_name_override && !options.generator_name_override->empty()) {
            gen_name = *options.generator_name_override;
        }
        data.insert_or_assign("generatorName", nbt::NbtTag{gen_name});
    } else {
        std::string level_name = options.fallback_world_name;
        if (java_data) {
            if (auto it = java_data->find("LevelName"); it != java_data->end()) {
                if (const auto* s = it->second.as_string(); s && !s->empty()) {
                    level_name = *s;
                }
            }
        }
        if (options.world_name_override && !options.world_name_override->empty()) {
            level_name = *options.world_name_override;
        }
        data.insert_or_assign("LevelName", nbt::NbtTag{level_name});

        if (options.game_type_override.has_value()) {
            data.insert_or_assign("GameType", nbt::NbtTag{*options.game_type_override});
        } else {
            set_default_if_missing(data, "GameType", nbt::NbtTag{int32_t{0}});
        }
        if (options.has_been_in_creative_override.has_value()) {
            data.insert_or_assign("hasBeenInCreative",
                                   nbt::NbtTag{int8_t{*options.has_been_in_creative_override ? 1 : 0}});
        }
        if (options.difficulty_override.has_value()) {
            data.insert_or_assign("Difficulty", nbt::NbtTag{*options.difficulty_override});
        }
        if (options.difficulty_locked_override.has_value()) {
            data.insert_or_assign("DifficultyLocked",
                                   nbt::NbtTag{int8_t{*options.difficulty_locked_override ? 1 : 0}});
        }
        if (options.allow_commands_override.has_value()) {
            data.insert_or_assign("allowCommands",
                                   nbt::NbtTag{int8_t{*options.allow_commands_override ? 1 : 0}});
        }
        if (options.hardcore_override.has_value()) {
            data.insert_or_assign("hardcore",
                                   nbt::NbtTag{int8_t{*options.hardcore_override ? 1 : 0}});
        }
        if (options.map_features_override.has_value()) {
            data.insert_or_assign("MapFeatures",
                                   nbt::NbtTag{int8_t{*options.map_features_override ? 1 : 0}});
        }
        if (options.spawn_bonus_chest_override.has_value()) {
            data.insert_or_assign("spawnBonusChest",
                                   nbt::NbtTag{int8_t{*options.spawn_bonus_chest_override ? 1 : 0}});
        }
        set_default_if_missing(data, "SpawnX", nbt::NbtTag{int32_t{0}});
        set_default_if_missing(data, "SpawnY", nbt::NbtTag{int32_t{64}});
        set_default_if_missing(data, "SpawnZ", nbt::NbtTag{int32_t{0}});
        if (java_data) {
            data.insert_or_assign("RandomSeed", nbt::NbtTag{read_long_or(*java_data, "RandomSeed", 0)});
        } else {
            set_default_if_missing(data, "RandomSeed", nbt::NbtTag{int64_t{0}});
        }
        set_default_if_missing(data, "Time", nbt::NbtTag{int64_t{100}});
        set_default_if_missing(data, "DayTime", nbt::NbtTag{int64_t{0}});
        if (options.generator_name_override && !options.generator_name_override->empty()) {
            data.insert_or_assign("generatorName", nbt::NbtTag{*options.generator_name_override});
        } else {
            set_default_if_missing(data, "generatorName", nbt::NbtTag{std::string("default")});
        }
    }

    // Wii U-specific fixed/enforced fields:
    data.insert_or_assign("DataVersion", nbt::NbtTag{int32_t{922}});
    data.insert_or_assign("version", nbt::NbtTag{int32_t{19132}});
    data.insert_or_assign("XZSize", nbt::NbtTag{int32_t{options.new_gen ? 64 : 54}});
    data.insert_or_assign("SizeOnDisk", nbt::NbtTag{options.size_on_disk});
    data.insert_or_assign("initialized", nbt::NbtTag{int8_t{1}});

    // Wii U expects generatorOptions as a 64-byte TAG_Byte_Array, not Java's TAG_String.
    if (auto go_it = data.find("generatorOptions");
        go_it == data.end() || go_it->second.as_byte_array() == nullptr) {
        data.insert_or_assign("generatorOptions", nbt::NbtTag{nbt::NbtByteArray(64, 0)});
    }

    out_doc.root.insert_or_assign("Data", nbt::NbtTag{std::move(data)});
    return out_doc;
}

} // namespace world_converter::legacy_console
