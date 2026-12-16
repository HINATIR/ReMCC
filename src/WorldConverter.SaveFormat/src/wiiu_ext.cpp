#include "world_converter/save_format/wiiu_ext.hpp"
#include "world_converter/core/binary_io.hpp"
#include "world_converter/core/compression.hpp"

#include <array>
#include <cstring>
#include <iomanip>
#include <sstream>

namespace world_converter::save_format {

namespace {

constexpr std::array<uint8_t, 8> kPngSig = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

void append_png_chunk(std::vector<uint8_t>& out, const char type[4], std::span<const uint8_t> data) {
    core::write_u32_be(out, static_cast<uint32_t>(data.size()));
    const size_t type_off = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    const uint32_t crc = core::crc32(std::span<const uint8_t>(out.data() + type_off, 4 + data.size()));
    core::write_u32_be(out, crc);
}

std::vector<uint8_t> make_fallback_png() {
    std::vector<uint8_t> png(kPngSig.begin(), kPngSig.end());

    // 64x64 RGBA simple grass/sky thumbnail
    constexpr uint32_t kWidth = 64;
    constexpr uint32_t kHeight = 64;
    std::vector<uint8_t> ihdr;
    core::write_u32_be(ihdr, kWidth);
    core::write_u32_be(ihdr, kHeight);
    ihdr.push_back(8); // bit depth
    ihdr.push_back(6); // RGBA
    ihdr.push_back(0); // compression
    ihdr.push_back(0); // filter
    ihdr.push_back(0); // interlace
    append_png_chunk(png, "IHDR", ihdr);

    std::vector<uint8_t> raw_scanlines;
    raw_scanlines.reserve(kHeight * (1 + kWidth * 4));
    for (uint32_t y = 0; y < kHeight; ++y) {
        raw_scanlines.push_back(0); // filter none
        const bool ground = (y >= 40);
        const bool grass_top = (y >= 40 && y < 44);
        for (uint32_t x = 0; x < kWidth; ++x) {
            if (grass_top) {
                raw_scanlines.insert(raw_scanlines.end(), {0x5A, 0x9E, 0x3D, 0xFF});
            } else if (ground) {
                raw_scanlines.insert(raw_scanlines.end(), {0x79, 0x55, 0x3A, 0xFF});
            } else {
                raw_scanlines.insert(raw_scanlines.end(), {0x78, 0xA7, 0xFF, 0xFF});
            }
        }
    }
    const auto idat = core::compress_zlib(raw_scanlines);
    append_png_chunk(png, "IDAT", idat);
    return png;
}

std::vector<uint8_t> prepare_png_without_iend(std::span<const uint8_t> source_png) {
    if (source_png.size() < 8 || std::memcmp(source_png.data(), kPngSig.data(), 8) != 0) {
        return make_fallback_png();
    }

    std::vector<uint8_t> out(kPngSig.begin(), kPngSig.end());
    size_t pos = 8;
    while (pos + 12 <= source_png.size()) {
        const uint32_t len = core::read_u32_be(source_png, pos);
        if (pos + 12 + len > source_png.size()) {
            return make_fallback_png();
        }
        const char* type = reinterpret_cast<const char*>(source_png.data() + pos + 4);
        if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        out.insert(out.end(),
                   source_png.begin() + static_cast<ptrdiff_t>(pos),
                   source_png.begin() + static_cast<ptrdiff_t>(pos + 12 + len));
        pos += 12 + len;
    }
    return out;
}

std::vector<uint16_t> utf8_to_utf16(const std::string& s) {
    std::vector<uint16_t> out;
    size_t i = 0;
    while (i < s.size()) {
        uint32_t cp = 0;
        const uint8_t b0 = static_cast<uint8_t>(s[i]);
        if ((b0 & 0x80u) == 0) {
            cp = b0;
            i += 1;
        } else if ((b0 & 0xE0u) == 0xC0u && i + 1 < s.size()) {
            cp = ((b0 & 0x1Fu) << 6) | (static_cast<uint8_t>(s[i + 1]) & 0x3Fu);
            i += 2;
        } else if ((b0 & 0xF0u) == 0xE0u && i + 2 < s.size()) {
            cp = ((b0 & 0x0Fu) << 12) |
                 ((static_cast<uint8_t>(s[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<uint8_t>(s[i + 2]) & 0x3Fu);
            i += 3;
        } else if ((b0 & 0xF8u) == 0xF0u && i + 3 < s.size()) {
            cp = ((b0 & 0x07u) << 18) |
                 ((static_cast<uint8_t>(s[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<uint8_t>(s[i + 2]) & 0x3Fu) << 6) |
                 (static_cast<uint8_t>(s[i + 3]) & 0x3Fu);
            i += 4;
        } else {
            cp = '?';
            i += 1;
        }

        if (cp <= 0xFFFFu) {
            out.push_back(static_cast<uint16_t>(cp));
        } else {
            cp -= 0x10000u;
            out.push_back(static_cast<uint16_t>(0xD800u + (cp >> 10)));
            out.push_back(static_cast<uint16_t>(0xDC00u + (cp & 0x3FFu)));
        }
    }
    return out;
}

std::string hex_u32(uint32_t v) {
    std::ostringstream oss;
    oss << std::hex << v;
    return oss.str();
}

} // namespace

uint32_t WiiUHostOptions::to_bitmask() const noexcept {
    uint32_t m = 0;
    m |= static_cast<uint32_t>(difficulty & 0x3u);
    if (friends_of_friends) m |= (1u << 2);
    if (gamertags) m |= (1u << 3);
    m |= (static_cast<uint32_t>(game_type & 0x3u) << 4);
    if (flat_world) m |= (1u << 6);
    if (structures) m |= (1u << 7);
    if (bonus_chest) m |= (1u << 8);
    if (has_been_in_creative) m |= (1u << 9);
    if (pvp) m |= (1u << 10);
    if (trust_players) m |= (1u << 11);
    if (tnt) m |= (1u << 12);
    if (fire_spreads) m |= (1u << 13);
    if (host_can_fly) m |= (1u << 14);
    if (host_can_change_hunger) m |= (1u << 15);
    if (host_can_be_invisible) m |= (1u << 16);
    if (disable_saving) m |= (1u << 18);
    if (wasnt_save_owner) m |= (1u << 19);
    m |= (static_cast<uint32_t>(world_size & 0x7u) << 20);
    if (!mob_griefing) m |= (1u << 23); // inverted: 0=ON, 1=OFF
    if (keep_inventory) m |= (1u << 24);
    if (!do_mob_spawning) m |= (1u << 25); // inverted
    if (!do_mob_loot) m |= (1u << 26); // inverted
    if (!do_tile_drops) m |= (1u << 27); // inverted
    if (!natural_regeneration) m |= (1u << 28); // inverted
    if (!do_daylight_cycle) m |= (1u << 29); // inverted
    if (mini_game) m |= (1u << 30);
    if (!do_weather_cycle) m |= (1u << 31); // inverted
    return m;
}

WiiUHostOptions WiiUHostOptions::from_bitmask(uint32_t m) noexcept {
    WiiUHostOptions o;
    o.difficulty = static_cast<uint8_t>(m & 0x3u);
    o.friends_of_friends = (m & (1u << 2)) != 0;
    o.gamertags = (m & (1u << 3)) != 0;
    o.game_type = static_cast<uint8_t>((m >> 4) & 0x3u);
    o.flat_world = (m & (1u << 6)) != 0;
    o.structures = (m & (1u << 7)) != 0;
    o.bonus_chest = (m & (1u << 8)) != 0;
    o.has_been_in_creative = (m & (1u << 9)) != 0;
    o.pvp = (m & (1u << 10)) != 0;
    o.trust_players = (m & (1u << 11)) != 0;
    o.tnt = (m & (1u << 12)) != 0;
    o.fire_spreads = (m & (1u << 13)) != 0;
    o.host_can_fly = (m & (1u << 14)) != 0;
    o.host_can_change_hunger = (m & (1u << 15)) != 0;
    o.host_can_be_invisible = (m & (1u << 16)) != 0;
    o.disable_saving = (m & (1u << 18)) != 0;
    o.wasnt_save_owner = (m & (1u << 19)) != 0;
    o.world_size = static_cast<uint8_t>((m >> 20) & 0x7u);
    o.mob_griefing = (m & (1u << 23)) == 0;
    o.keep_inventory = (m & (1u << 24)) != 0;
    o.do_mob_spawning = (m & (1u << 25)) == 0;
    o.do_mob_loot = (m & (1u << 26)) == 0;
    o.do_tile_drops = (m & (1u << 27)) == 0;
    o.natural_regeneration = (m & (1u << 28)) == 0;
    o.do_daylight_cycle = (m & (1u << 29)) == 0;
    o.mini_game = (m & (1u << 30)) != 0;
    o.do_weather_cycle = (m & (1u << 31)) == 0;
    return o;
}

std::vector<uint8_t> build_wiiu_ext_file(
    const WiiUExtMetadata& meta,
    std::span<const uint8_t> source_png) {
    // 1. 256-byte UTF-16BE title header (wchar_t[128], zero-padded)
    std::vector<uint8_t> out(256, 0);
    const auto u16 = utf8_to_utf16(meta.save_title);
    const size_t max_chars = std::min<size_t>(u16.size(), 127); // leave null terminator
    for (size_t i = 0; i < max_chars; ++i) {
        out[i * 2] = static_cast<uint8_t>((u16[i] >> 8) & 0xFFu);
        out[i * 2 + 1] = static_cast<uint8_t>(u16[i] & 0xFFu);
    }

    // 2. Thumbnail PNG with a single 4J tEXt chunk (key\0value\0...) inserted right before IEND
    std::vector<uint8_t> png = prepare_png_without_iend(source_png);
    std::vector<uint8_t> text_payload;
    auto push_kv = [&](const std::string& key, const std::string& value) {
        if (!text_payload.empty()) {
            text_payload.push_back(0);
        }
        text_payload.insert(text_payload.end(), key.begin(), key.end());
        text_payload.push_back(0);
        text_payload.insert(text_payload.end(), value.begin(), value.end());
    };

    push_kv("4J_SEED", std::to_string(meta.seed));
    push_kv("4J_HOSTOPTIONS", hex_u32(meta.host_options));
    push_kv("4J_TEXTUREPACK", hex_u32(meta.texture_pack_id));
    push_kv("4J_EXTRADATA", hex_u32(meta.extra_data));

    bool has_explored = false;
    for (uint32_t v : meta.explored_chunks) {
        if (v != 0) {
            has_explored = true;
            break;
        }
    }
    if (has_explored) {
        std::ostringstream exp_oss;
        for (uint32_t v : meta.explored_chunks) {
            exp_oss << std::hex << std::setw(8) << std::setfill('0') << v;
        }
        push_kv("4J_EXPLOREDCHUNKS", exp_oss.str());
    }

    if (!meta.base_save_name.empty()) {
        push_kv("4J_BASESAVENAME", meta.base_save_name);
    }
    push_kv("4J_#LOADS", hex_u32(meta.load_count));

    append_png_chunk(png, "tEXt", text_payload);
    append_png_chunk(png, "IEND", {});

    out.insert(out.end(), png.begin(), png.end());
    return out;
}

} // namespace world_converter::save_format
