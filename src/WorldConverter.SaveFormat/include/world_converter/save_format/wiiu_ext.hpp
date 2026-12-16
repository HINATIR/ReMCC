#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace world_converter::save_format {

/// 32-bit 4J_HOSTOPTIONS bitmask stored in Wii U .ext PNG tEXt metadata.
struct WiiUHostOptions {
    uint8_t difficulty = 0;              // bits 0..1 (0=Peaceful, 1=Easy, 2=Normal, 3=Hard)
    bool friends_of_friends = true;      // bit 2 (0x4)
    bool gamertags = true;               // bit 3 (0x8)
    uint8_t game_type = 2;               // bits 4..5 (0=Survival, 1=Creative, 2=Adventure)
    bool flat_world = false;             // bit 6 (0x40)
    bool structures = false;             // bit 7 (0x80)
    bool bonus_chest = false;            // bit 8 (0x100)
    bool has_been_in_creative = false;   // bit 9 (0x200)
    bool pvp = true;                     // bit 10 (0x400)
    bool trust_players = true;           // bit 11 (0x800)
    bool tnt = false;                    // bit 12 (0x1000)
    bool fire_spreads = false;           // bit 13 (0x2000)
    bool host_can_fly = true;            // bit 14 (0x4000)
    bool host_can_change_hunger = true;  // bit 15 (0x8000)
    bool host_can_be_invisible = true;   // bit 16 (0x10000)
    bool disable_saving = false;         // bit 18 (0x40000)
    bool wasnt_save_owner = false;       // bit 19 (0x80000)
    uint8_t world_size = 0;              // bits 20..22 (0x700000: 0=Classic)
    bool mob_griefing = false;           // bit 23 (inverted: 0=ON, 1=OFF)
    bool keep_inventory = false;         // bit 24 (0x1000000: 1=ON)
    bool do_mob_spawning = false;        // bit 25 (inverted: 0=ON, 1=OFF)
    bool do_mob_loot = false;            // bit 26 (inverted: 0=ON, 1=OFF)
    bool do_tile_drops = true;           // bit 27 (inverted: 0=ON, 1=OFF)
    bool natural_regeneration = true;    // bit 28 (inverted: 0=ON, 1=OFF)
    bool do_daylight_cycle = false;      // bit 29 (inverted: 0=ON, 1=OFF)
    bool mini_game = false;              // bit 30 (0x40000000)
    bool do_weather_cycle = false;       // bit 31 (inverted: 0=ON, 1=OFF)

    [[nodiscard]] uint32_t to_bitmask() const noexcept;
    [[nodiscard]] static WiiUHostOptions from_bitmask(uint32_t mask) noexcept;
};

struct WiiUExtMetadata {
    std::string save_title; // UTF-8, encoded into 256-byte UTF-16BE header
    int64_t seed = 0;
    uint32_t host_options = 0;
    uint32_t texture_pack_id = 0;
    uint32_t extra_data = 0x8u | (10u << 4) | (1945u << 16); // ModernEnd (bit 3) + SaveVersion 10 + SaveBuild 1945 (0x079900A8)
    std::array<uint32_t, 5> explored_chunks{};
    std::string base_save_name;
    uint32_t load_count = 0;
};

/// Builds a Wii U <save_file>.ext file (256-byte UTF-16BE title + PNG with 4J tEXt chunks).
[[nodiscard]] std::vector<uint8_t> build_wiiu_ext_file(
    const WiiUExtMetadata& meta,
    std::span<const uint8_t> source_png = {});

} // namespace world_converter::save_format
