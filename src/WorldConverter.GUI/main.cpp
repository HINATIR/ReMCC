#include <wx/wx.h>
#include <wx/artprov.h>
#include <wx/bmpcbox.h>
#include <wx/dirdlg.h>
#include <wx/filedlg.h>
#include <wx/notebook.h>
#include <wx/stdpaths.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "world_converter/block_mapping/block_mapper.hpp"
#include "world_converter/java/anvil_chunk.hpp"
#include "world_converter/java/mca_file.hpp"
#include "world_converter/java/world_directory.hpp"
#include "world_converter/legacy_console/console_region.hpp"
#include "world_converter/legacy_console/level_dat_converter.hpp"
#include "world_converter/legacy_console/tu17_converter.hpp"
#include "world_converter/nbt/nbt.hpp"
#include "world_converter/save_format/wiiu_ext.hpp"
#include "world_converter/save_format/wiiu_save.hpp"

namespace {

namespace fs = std::filesystem;

wxString u8(const char* s) {
    return wxString::FromUTF8(s);
}

wxString u8(const std::string& s) {
    return wxString::FromUTF8(s.c_str());
}

wxString path_to_wx(const fs::path& p) {
    return wxString(p.wstring());
}

std::string path_to_u8(const fs::path& p) {
    const auto u8s = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8s.data()), u8s.size());
}

fs::path wx_to_path(const wxString& s) {
    return fs::path(s.ToStdWstring());
}

fs::path get_gui_config_path() {
    const wxString exe = wxStandardPaths::Get().GetExecutablePath();
    if (!exe.empty()) {
        return wx_to_path(exe).parent_path() / "remcc_config.json";
    }
    return fs::current_path() / "remcc_config.json";
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[7];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

class SimpleJsonObjectParser {
public:
    explicit SimpleJsonObjectParser(std::string src) : src_(std::move(src)) {}

    bool parse(std::unordered_map<std::string, bool>& bools,
               std::unordered_map<std::string, std::string>& strings,
               std::unordered_map<std::string, std::vector<std::string>>& arrays) {
        skip_ws();
        if (!consume('{')) return false;
        skip_ws();
        if (consume('}')) return true;
        while (true) {
            skip_ws();
            std::string key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (!consume(':')) return false;
            skip_ws();
            if (peek() == '"') {
                std::string val;
                if (!parse_string(val)) return false;
                strings[key] = std::move(val);
            } else if (starts_with("true")) {
                pos_ += 4;
                bools[key] = true;
            } else if (starts_with("false")) {
                pos_ += 5;
                bools[key] = false;
            } else if (peek() == '[') {
                std::vector<std::string> arr;
                if (!parse_string_array(arr)) return false;
                arrays[key] = std::move(arr);
            } else {
                return false;
            }
            skip_ws();
            if (consume('}')) return true;
            if (!consume(',')) return false;
        }
    }

private:
    std::string src_;
    size_t pos_ = 0;

    void skip_ws() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    char peek() const { return pos_ < src_.size() ? src_[pos_] : '\0'; }

    bool consume(char ch) {
        if (pos_ < src_.size() && src_[pos_] == ch) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool starts_with(const char* lit) const {
        const size_t len = std::strlen(lit);
        return src_.compare(pos_, len, lit) == 0;
    }

    bool parse_string(std::string& out) {
        if (!consume('"')) return false;
        out.clear();
        while (pos_ < src_.size()) {
            const char c = src_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= src_.size()) return false;
                const char esc = src_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    default: out.push_back(esc); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_string_array(std::vector<std::string>& out) {
        if (!consume('[')) return false;
        out.clear();
        skip_ws();
        if (consume(']')) return true;
        while (true) {
            skip_ws();
            std::string item;
            if (!parse_string(item)) return false;
            out.push_back(std::move(item));
            skip_ws();
            if (consume(']')) return true;
            if (!consume(',')) return false;
        }
    }
};

struct BlockCatalogEntry {
    int id;
    const char* label;
};

const std::vector<BlockCatalogEntry>& get_block_catalog() {
    static const std::vector<BlockCatalogEntry> kCatalog = {
        {0, "0: Air (空気)"},
        {1, "1: Stone (石)"},
        {2, "2: Grass Block (草ブロック)"},
        {3, "3: Dirt (土)"},
        {4, "4: Cobblestone (丸石)"},
        {5, "5: Planks (木材)"},
        {6, "6: Sapling (苗木)"},
        {7, "7: Bedrock (岩盤)"},
        {8, "8: Flowing Water (水流)"},
        {9, "9: Water (水)"},
        {10, "10: Flowing Lava (溶岩流)"},
        {11, "11: Lava (溶岩)"},
        {12, "12: Sand (砂)"},
        {13, "13: Gravel (砂利)"},
        {14, "14: Gold Ore (金鉱石)"},
        {15, "15: Iron Ore (鉄鉱石)"},
        {16, "16: Coal Ore (石炭鉱石)"},
        {17, "17: Log (原木)"},
        {18, "18: Leaves (葉)"},
        {19, "19: Sponge (スポンジ)"},
        {20, "20: Glass (ガラス)"},
        {21, "21: Lapis Ore (ラピスラズリ鉱石)"},
        {22, "22: Lapis Block (ラピスラズリブロック)"},
        {23, "23: Dispenser (ディスペンサー)"},
        {24, "24: Sandstone (砂岩)"},
        {25, "25: Note Block (音符ブロック)"},
        {26, "26: Bed (ベッド)"},
        {27, "27: Powered Rail (パワードレール)"},
        {28, "28: Detector Rail (ディテクターレール)"},
        {29, "29: Sticky Piston (粘着ピストン)"},
        {30, "30: Cobweb (クモの巣)"},
        {31, "31: Tall Grass (草)"},
        {32, "32: Dead Bush (枯れ木)"},
        {33, "33: Piston (ピストン)"},
        {35, "35: Wool (羊毛)"},
        {37, "37: Dandelion (タンポポ)"},
        {38, "38: Poppy (ポピー)"},
        {39, "39: Brown Mushroom (茶色のキノコ)"},
        {40, "40: Red Mushroom (赤色のキノコ)"},
        {41, "41: Gold Block (金ブロック)"},
        {42, "42: Iron Block (鉄ブロック)"},
        {43, "43: Double Stone Slab (石の二重ハーフブロック)"},
        {44, "44: Stone Slab (石のハーフブロック)"},
        {45, "45: Bricks (レンガ)"},
        {46, "46: TNT"},
        {47, "47: Bookshelf (本棚)"},
        {48, "48: Mossy Cobblestone (苔むした丸石)"},
        {49, "49: Obsidian (黒曜石)"},
        {50, "50: Torch (松明)"},
        {51, "51: Fire (炎)"},
        {52, "52: Monster Spawner (スポナー)"},
        {53, "53: Oak Stairs (オークの階段)"},
        {54, "54: Chest (チェスト)"},
        {56, "56: Diamond Ore (ダイヤモンド鉱石)"},
        {57, "57: Diamond Block (ダイヤモンドブロック)"},
        {58, "58: Crafting Table (作業台)"},
        {60, "60: Farmland (耕地)"},
        {61, "61: Furnace (かまど)"},
        {63, "63: Standing Sign (看板)"},
        {64, "64: Oak Door (オークのドア)"},
        {65, "65: Ladder (はしご)"},
        {66, "66: Rail (レール)"},
        {67, "67: Cobblestone Stairs (丸石の階段)"},
        {69, "69: Lever (レバー)"},
        {70, "70: Stone Pressure Plate (石の感圧板)"},
        {72, "72: Wooden Pressure Plate (木の感圧板)"},
        {73, "73: Redstone Ore (レッドストーン鉱石)"},
        {76, "76: Redstone Torch (レッドストーントーチ)"},
        {77, "77: Stone Button (石のボタン)"},
        {78, "78: Snow Layer (雪)"},
        {79, "79: Ice (氷)"},
        {80, "80: Snow Block (雪ブロック)"},
        {81, "81: Cactus (サボテン)"},
        {82, "82: Clay (粘土)"},
        {83, "83: Sugar Cane (サトウキビ)"},
        {84, "84: Jukebox (ジュークボックス)"},
        {85, "85: Oak Fence (オークのフェンス)"},
        {86, "86: Pumpkin (カボチャ)"},
        {87, "87: Netherrack (ネザーラック)"},
        {88, "88: Soul Sand (ソウルサンド)"},
        {89, "89: Glowstone (グロウストーン)"},
        {90, "90: Nether Portal (ネザーポータル)"},
        {91, "91: Jack o'Lantern (ジャック・オ・ランタン)"},
        {95, "95: Stained Glass (色付きガラス)"},
        {96, "96: Trapdoor (トラップドア)"},
        {98, "98: Stone Bricks (石レンガ)"},
        {101, "101: Iron Bars (鉄格子)"},
        {102, "102: Glass Pane (板ガラス)"},
        {103, "103: Melon Block (スイカ)"},
        {106, "106: Vines (ツタ)"},
        {107, "107: Oak Fence Gate (オークのフェンスゲート)"},
        {108, "108: Brick Stairs (レンガの階段)"},
        {109, "109: Stone Brick Stairs (石レンガの階段)"},
        {110, "110: Mycelium (菌糸)"},
        {111, "111: Lily Pad (スイレンの葉)"},
        {112, "112: Nether Brick (ネザーレンガ)"},
        {113, "113: Nether Brick Fence (ネザーレンガフェンス)"},
        {114, "114: Nether Brick Stairs (ネザーレンガの階段)"},
        {116, "116: Enchanting Table (エンチャントテーブル)"},
        {118, "118: Cauldron (大釜)"},
        {119, "119: End Portal (エンドポータル)"},
        {120, "120: End Portal Frame (エンドポータルフレーム)"},
        {121, "121: End Stone (エンドストーン)"},
        {122, "122: Dragon Egg (ドラゴンの卵)"},
        {123, "123: Redstone Lamp (レッドストーンランプ)"},
        {125, "125: Double Wood Slab (木の二重ハーフブロック)"},
        {126, "126: Wood Slab (木のハーフブロック)"},
        {128, "128: Sandstone Stairs (砂岩の階段)"},
        {129, "129: Emerald Ore (エメラルド鉱石)"},
        {130, "130: Ender Chest (エンダーチェスト)"},
        {131, "131: Tripwire Hook (トリップワイヤーフック)"},
        {133, "133: Emerald Block (エメラルドブロック)"},
        {134, "134: Spruce Stairs (トウヒの階段)"},
        {135, "135: Birch Stairs (シラカバの階段)"},
        {136, "136: Jungle Stairs (ジャングルの階段)"},
        {137, "137: Command Block (コマンドブロック)"},
        {138, "138: Beacon (ビーコン)"},
        {139, "139: Cobblestone Wall (丸石の壁)"},
        {140, "140: Flower Pot (植木鉢)"},
        {143, "143: Wooden Button (木のボタン)"},
        {144, "144: Skull (頭)"},
        {145, "145: Anvil (金床)"},
        {146, "146: Trapped Chest (トラップチェスト)"},
        {151, "151: Daylight Detector (日照センサー)"},
        {152, "152: Redstone Block (レッドストーンブロック)"},
        {153, "153: Nether Quartz Ore (ネザークォーツ鉱石)"},
        {154, "154: Hopper (ホッパー)"},
        {155, "155: Quartz Block (クォーツブロック)"},
        {156, "156: Quartz Stairs (クォーツの階段)"},
        {157, "157: Activator Rail (アクティベーターレール)"},
        {158, "158: Dropper (ドロッパー)"},
        {159, "159: Terracotta (テラコッタ / 色付き粘土)"},
        {160, "160: Stained Glass Pane (色付き板ガラス)"},
        {161, "161: Acacia/Dark Oak Leaves (葉2)"},
        {162, "162: Acacia/Dark Oak Log (原木2)"},
        {163, "163: Acacia Stairs (アカシアの階段)"},
        {164, "164: Dark Oak Stairs (ダークオークの階段)"},
        {165, "165: Slime Block (スライムブロック)"},
        {166, "166: Barrier (バリアブロック)"},
        {167, "167: Iron Trapdoor (鉄のトラップドア)"},
        {168, "168: Prismarine (プリズマリン)"},
        {169, "169: Sea Lantern (シーランタン)"},
        {170, "170: Hay Bale (干草の俵)"},
        {171, "171: Carpet (カーペット)"},
        {172, "172: Hardened Clay (色なしテラコッタ)"},
        {173, "173: Coal Block (石炭ブロック)"},
        {174, "174: Packed Ice (氷塊)"},
        {175, "175: Double Plant (大きな花)"},
        {176, "176: Standing Banner (旗)"},
        {179, "179: Red Sandstone (赤い砂岩)"},
        {180, "180: Red Sandstone Stairs (赤い砂岩の階段)"},
        {181, "181: Double Red Sandstone Slab"},
        {182, "182: Red Sandstone Slab (赤い砂岩のハーフ)"},
        {183, "183: Spruce Fence Gate (トウヒのフェンスゲート)"},
        {184, "184: Birch Fence Gate (シラカバのフェンスゲート)"},
        {185, "185: Jungle Fence Gate (ジャングルのフェンスゲート)"},
        {186, "186: Dark Oak Fence Gate (ダークオークのフェンスゲート)"},
        {187, "187: Acacia Fence Gate (アカシアのフェンスゲート)"},
        {188, "188: Spruce Fence (トウヒのフェンス)"},
        {189, "189: Birch Fence (シラカバのフェンス)"},
        {190, "190: Jungle Fence (ジャングルのフェンス)"},
        {191, "191: Dark Oak Fence (ダークオークのフェンス)"},
        {192, "192: Acacia Fence (アカシアのフェンス)"},
        {210, "210: Repeating Command Block (リピートコマンドブロック)"},
        {211, "211: Chain Command Block (チェインコマンドブロック)"},
        {212, "212: Frosted Ice (薄氷)"},
        {217, "217: Structure Void (ストラクチャーヴォイド)"},
        {251, "251: Concrete (コンクリート)"},
        {252, "252: Concrete Powder (コンクリートパウダー)"},
        {255, "255: Structure Block (ストラクチャーブロック)"},
    };
    return kCatalog;
}

const std::vector<BlockCatalogEntry>& get_biome_catalog() {
    static const std::vector<BlockCatalogEntry> kBiomes = {
        {0, "0: Ocean (海洋)"},
        {1, "1: Plains (平原)"},
        {2, "2: Desert (砂漠)"},
        {3, "3: Extreme Hills (山岳)"},
        {4, "4: Forest (森林)"},
        {5, "5: Taiga (タイガ)"},
        {6, "6: Swampland (湿地)"},
        {7, "7: River (河川)"},
        {8, "8: Hell / Nether (ネザー)"},
        {9, "9: The End (エンド)"},
        {10, "10: Frozen Ocean (凍った海)"},
        {11, "11: Frozen River (凍った川)"},
        {12, "12: Ice Plains (雪原)"},
        {13, "13: Ice Mountains (雪山)"},
        {14, "14: Mushroom Island (キノコ島)"},
        {15, "15: Mushroom Island Shore (キノコ島の岸)"},
        {16, "16: Beach (砂浜)"},
        {17, "17: Desert Hills (砂漠の丘陵)"},
        {18, "18: Forest Hills (森林の丘陵)"},
        {19, "19: Taiga Hills (タイガの丘陵)"},
        {20, "20: Extreme Hills Edge (山岳の縁)"},
        {21, "21: Jungle (ジャングル)"},
        {22, "22: Jungle Hills (ジャングルの丘陵)"},
        {23, "23: Jungle Edge (ジャングルの縁)"},
        {24, "24: Deep Ocean (深海)"},
        {25, "25: Stone Beach (石の海岸)"},
        {26, "26: Cold Beach (寒冷な砂浜)"},
        {27, "27: Birch Forest (シラカバの森)"},
        {28, "28: Birch Forest Hills (シラカバの森の丘陵)"},
        {29, "29: Roofed Forest (覆われた森)"},
        {30, "30: Cold Taiga (寒冷なタイガ)"},
        {31, "31: Cold Taiga Hills (寒冷なタイガの丘陵)"},
        {32, "32: Mega Taiga (メガタイガ)"},
        {33, "33: Mega Taiga Hills (メガタイガの丘陵)"},
        {34, "34: Extreme Hills+ (山岳+)"},
        {35, "35: Savanna (サバンナ)"},
        {36, "36: Savanna Plateau (サバンナの高原)"},
        {37, "37: Mesa (メサ)"},
        {38, "38: MesaRock / Mesa Plateau F (森のあるメサの高原)"},
        {39, "39: MesaClearRock / Mesa Plateau (メサの高原)"},
        {40, "40: WarmOcean (暖かい海)"},
        {41, "41: DeepWarmOcean (暖かい深海)"},
        {42, "42: LukewarmOcean (ぬるい海)"},
        {43, "43: DeepLukewarmOcean (ぬるい深海)"},
        {44, "44: ColdOcean (冷たい海)"},
        {45, "45: DeepColdOcean (冷たい深海)"},
        {46, "46: FrozenOcean (凍った海)"},
        {47, "47: DeepFrozenOcean (凍った深海)"},
        {127, "127: The Void (奈落)"},
        {129, "129: Sunflower Plains (ヒマワリ平原)"},
        {130, "130: Desert Mutated (砂漠M)"},
        {131, "131: Extreme Hills Mutated (山岳M)"},
        {132, "132: Flower Forest (花の森)"},
        {133, "133: Taiga Mutated (タイガM)"},
        {134, "134: Swampland Mutated (湿地M)"},
        {140, "140: Ice Plains Spikes (樹氷)"},
        {149, "149: Jungle Mutated (ジャングルM)"},
        {151, "151: Jungle Edge Mutated (ジャングルの縁M)"},
        {155, "155: Birch Forest Mutated (シラカバの森M)"},
        {156, "156: Birch Forest Hills Mutated (シラカバの森の丘陵M)"},
        {157, "157: Roofed Forest Mutated (覆われた森M)"},
        {158, "158: Cold Taiga Mutated (寒冷なタイガM)"},
        {160, "160: Mega Spruce Taiga (メガトウヒタイガ)"},
        {161, "161: Redwood Taiga Hills Mutated (メガタイガの丘陵M)"},
        {162, "162: Extreme Hills+ Trees Mutated (山岳+M)"},
        {163, "163: Savanna Mutated (サバンナM)"},
        {164, "164: Savanna Plateau Mutated (サバンナの高原M)"},
        {165, "165: Mesa Bryce (メサ ブライス)"},
        {166, "166: Mesa Rock Mutated (森のあるメサの高原M)"},
        {167, "167: Mesa Clear Rock Mutated (メサの高原M)"},
    };
    return kBiomes;
}

int parse_leading_int(const std::string& text) {
    size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) {
        ++i;
    }
    if (i >= text.size()) {
        throw std::runtime_error("数値が空です");
    }
    size_t start = i;
    if (text[i] == '-') {
        ++i;
    }
    while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
        ++i;
    }
    if (i == start) {
        throw std::runtime_error("ブロックID/データ値が見つかりません: " + text);
    }
    return std::stoi(text.substr(start, i - start));
}

std::string find_block_label(int id) {
    for (const auto& entry : get_block_catalog()) {
        if (entry.id == id) {
            return entry.label;
        }
    }
    return std::to_string(id) + ": Block " + std::to_string(id);
}

std::string format_rule_display(const world_converter::block_mapping::BlockChangeRule& rule) {
    const std::string from_data = rule.from_data.empty() ? "All" : std::to_string(rule.from_data.front());
    const std::string to_data = (rule.to_data < 0) ? "Keep" : std::to_string(rule.to_data);
    return find_block_label(rule.from_block) + " [" + from_data + "] -> " +
           find_block_label(rule.to_block) + " [" + to_data + "]";
}

bool is_unimplemented_block_id(int id) {
    return id == 137 || id == 210 || id == 211 || id == 217 || id == 255;
}

struct DiscoveredWorld {
    std::string name;
    fs::path path;
};

struct GuiConversionConfig {
    fs::path java_dir;
    fs::path out_path;
    bool convert_overworld = true;
    bool convert_nether = true;
    bool convert_the_end = true;
    bool convert_entities = false;
    bool convert_tile_entities = false;
    bool new_gen = false; // Hidden internal option
    world_converter::block_mapping::BlockMapperOptions mapper_opts;

    // World settings (.ext 4J_HOSTOPTIONS + level.dat)
    std::string world_title;
    bool allow_commands = false;
    bool hardcore = false;
    bool difficulty_locked = false;
    world_converter::save_format::WiiUHostOptions host_options;
};

struct ConversionResult {
    bool success = false;
    std::string log_text;
};

std::vector<fs::path> find_minecraft_saves_dirs() {
    std::vector<fs::path> candidates;
#if defined(_WIN32)
    if (const char* appdata = std::getenv("APPDATA")) {
        candidates.push_back(fs::path(appdata) / ".minecraft" / "saves");
    }
#elif defined(__APPLE__)
    if (const char* home = std::getenv("HOME")) {
        candidates.push_back(fs::path(home) / "Library" / "Application Support" / "minecraft" / "saves");
    }
#else
    if (const char* home = std::getenv("HOME")) {
        candidates.push_back(fs::path(home) / ".minecraft" / "saves");
    }
#endif
    std::vector<fs::path> existing;
    for (const auto& p : candidates) {
        std::error_code ec;
        if (fs::is_directory(p, ec)) {
            existing.push_back(p);
        }
    }
    return existing;
}

std::vector<DiscoveredWorld> discover_je_worlds() {
    std::vector<DiscoveredWorld> worlds;
    for (const auto& saves_dir : find_minecraft_saves_dirs()) {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(saves_dir, ec)) {
            if (entry.is_directory(ec) && fs::is_regular_file(entry.path() / "level.dat", ec)) {
                worlds.push_back(DiscoveredWorld{
                    path_to_u8(entry.path().filename()),
                    entry.path()});
            }
        }
    }
    std::sort(worlds.begin(), worlds.end(), [](const DiscoveredWorld& a, const DiscoveredWorld& b) {
        return a.name < b.name;
    });
    return worlds;
}

std::vector<uint8_t> read_file_bytes(const fs::path& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        throw std::runtime_error("ファイルを開けません: " + path_to_u8(path));
    }
    const std::streamsize size = ifs.tellg();
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(size));
    if (size > 0 && !ifs.read(reinterpret_cast<char*>(buf.data()), size)) {
        throw std::runtime_error("ファイルの読み込みに失敗しました: " + path_to_u8(path));
    }
    return buf;
}

void write_file_bytes(const fs::path& path, const std::vector<uint8_t>& bytes) {
    if (path.has_parent_path()) {
        fs::create_directories(path.parent_path());
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        throw std::runtime_error("出力ファイルを作成できません: " + path_to_u8(path));
    }
    if (!bytes.empty()) {
        ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    if (!ofs) {
        throw std::runtime_error("出力ファイルの書き込みに失敗しました: " + path_to_u8(path));
    }
}

std::string wiiu_region_entry_name(world_converter::java::Dimension dim, int rx, int rz) {
    const std::string base = "r." + std::to_string(rx) + "." + std::to_string(rz) + ".mcr";
    switch (dim) {
        case world_converter::java::Dimension::Overworld: return base;
        case world_converter::java::Dimension::Nether: return "DIM-1" + base;
        case world_converter::java::Dimension::TheEnd: return "DIM1/" + base;
    }
    return base;
}

world_converter::block_mapping::BlockChangeRule parse_block_change(const std::string& spec) {
    std::vector<std::string> parts;
    std::stringstream ss(spec);
    std::string item;
    while (std::getline(ss, item, ':')) {
        parts.push_back(item);
    }
    if (parts.size() < 2 || parts.size() > 3) {
        throw std::runtime_error("ブロック置換ルールの形式が不正です (from[@data]:to[:data]): " + spec);
    }
    world_converter::block_mapping::BlockChangeRule rule;
    const auto at_pos = parts[0].find('@');
    if (at_pos == std::string::npos) {
        rule.from_block = std::stoi(parts[0]);
    } else {
        rule.from_block = std::stoi(parts[0].substr(0, at_pos));
        rule.from_data.push_back(std::stoi(parts[0].substr(at_pos + 1)));
    }
    rule.to_block = static_cast<uint8_t>(std::stoi(parts[1]));
    if (parts.size() == 3) {
        rule.to_data = std::stoi(parts[2]);
    }
    return rule;
}

ConversionResult run_conversion(const GuiConversionConfig& cfg,
                                const std::function<void(const std::string&)>& log_cb) {
    ConversionResult res;
    try {
        log_cb("[1/6] Java ワールド検証・level.dat 読み込み中...");
        world_converter::java::JavaWorldDirectory world(cfg.java_dir);
        if (!world.is_valid()) {
            throw std::runtime_error("有効な Java ワールドフォルダではありません (level.dat が見つかりません): " +
                                     path_to_u8(cfg.java_dir));
        }

        const auto java_level_doc = world.read_and_validate_level_dat();
        world_converter::save_format::WiiUSaveContainer out_container;
        out_container.version_flags = {0, 10, 0, 10};

        log_cb("[2/6] Wii U 用 level.dat 初期データを生成中...");
        world_converter::legacy_console::LevelDatConvertOptions level_opts;
        level_opts.fallback_world_name = "world";
        level_opts.world_name_override = "world";
        level_opts.new_gen = cfg.new_gen;
        level_opts.size_on_disk = 0;
        level_opts.game_type_override = static_cast<int32_t>(cfg.host_options.game_type);
        level_opts.difficulty_override = static_cast<int8_t>(cfg.host_options.difficulty);
        level_opts.difficulty_locked_override = cfg.difficulty_locked;
        level_opts.allow_commands_override = cfg.allow_commands;
        level_opts.has_been_in_creative_override = cfg.host_options.has_been_in_creative;
        level_opts.hardcore_override = cfg.hardcore;
        level_opts.map_features_override = cfg.host_options.structures;
        level_opts.spawn_bonus_chest_override = cfg.host_options.bonus_chest;
        level_opts.generator_name_override = "flat";
        level_opts.only_world_name_from_java = true;

        auto out_level_doc = world_converter::legacy_console::convert_level_dat(
            java_level_doc, level_opts, std::nullopt);
        auto out_level_bytes = world_converter::nbt::write_nbt(out_level_doc);

        log_cb("[3/6] ブロック・バイオーム置換マッパーを構築中...");
        const auto mapper = world_converter::block_mapping::BlockMapper::create_default_legacy(cfg.mapper_opts);
        size_t converted_chunks = 0;
        size_t missing_chunks = 0;

        log_cb("[4/6] 各ディメンションのチャンク変換・圧縮を開始...");
        auto dim_label = [](world_converter::java::Dimension d) -> const char* {
            switch (d) {
                case world_converter::java::Dimension::Overworld: return "Overworld";
                case world_converter::java::Dimension::Nether: return "Nether";
                case world_converter::java::Dimension::TheEnd: return "The End";
            }
            return "Unknown";
        };

        for (const auto dim : {world_converter::java::Dimension::Overworld,
                               world_converter::java::Dimension::Nether,
                               world_converter::java::Dimension::TheEnd}) {
            const bool enabled =
                (dim == world_converter::java::Dimension::Overworld && cfg.convert_overworld) ||
                (dim == world_converter::java::Dimension::Nether && cfg.convert_nether) ||
                (dim == world_converter::java::Dimension::TheEnd && cfg.convert_the_end);
            if (!enabled) {
                log_cb(std::string("  [") + dim_label(dim) + "] 対象外のためスキップ");
                continue;
            }
            const auto regions = world.existing_origin_regions(dim);
            if (regions.empty()) {
                log_cb(std::string("  [") + dim_label(dim) + "] 対象リージョンなし (スキップ)");
                continue;
            }
            for (const auto& [rx, rz] : regions) {
                const auto mca_path = world.region_file_path(dim, rx, rz);
                if (!mca_path) continue;

                const std::string entry_name = wiiu_region_entry_name(dim, rx, rz);
                log_cb(std::string("  [") + dim_label(dim) + "] " + entry_name + " を変換中...");

                const auto mca = world_converter::java::McaFile::open(*mca_path);
                const auto indices = world_converter::legacy_console::select_quadrant_chunks(dim, rx, rz, cfg.new_gen);

                world_converter::legacy_console::ConsoleRegionWriter writer;
                std::vector<std::optional<std::vector<uint8_t>>> payloads(indices.size());
                std::atomic<size_t> next_i{0};
                std::atomic<size_t> region_missing{0};
                std::atomic<size_t> region_converted{0};
                std::exception_ptr worker_error = nullptr;
                std::mutex error_mutex;

                const unsigned int hw = std::thread::hardware_concurrency();
                const size_t num_threads = std::min<size_t>(
                    indices.empty() ? 1 : indices.size(),
                    hw > 0 ? static_cast<size_t>(hw) : 4u);

                auto worker = [&]() {
                    try {
                        while (true) {
                            const size_t i = next_i.fetch_add(1, std::memory_order_relaxed);
                            if (i >= indices.size()) break;
                            const int idx = indices[i];
                            const auto raw_chunk = mca.read_raw_chunk(idx);
                            if (!raw_chunk) {
                                region_missing.fetch_add(1, std::memory_order_relaxed);
                                continue;
                            }
                            const auto anvil = world_converter::java::AnvilChunk::from_raw_chunk(*raw_chunk);
                            const auto tu17 = world_converter::legacy_console::convert_anvil_to_tu17(
                                anvil,
                                mapper,
                                world_converter::legacy_console::TU17Version::Version11,
                                cfg.convert_entities,
                                cfg.convert_tile_entities);
                            payloads[i] = world_converter::legacy_console::build_wiiu_chunk_payload(tu17);
                            region_converted.fetch_add(1, std::memory_order_relaxed);
                        }
                    } catch (...) {
                        std::lock_guard<std::mutex> lock(error_mutex);
                        if (!worker_error) worker_error = std::current_exception();
                    }
                };

                std::vector<std::thread> threads;
                threads.reserve(num_threads > 0 ? num_threads - 1 : 0);
                for (size_t t = 1; t < num_threads; ++t) {
                    threads.emplace_back(worker);
                }
                worker();
                for (auto& th : threads) {
                    th.join();
                }
                if (worker_error) {
                    std::rethrow_exception(worker_error);
                }

                for (size_t i = 0; i < indices.size(); ++i) {
                    if (payloads[i]) {
                        writer.set_chunk(indices[i], std::move(*payloads[i]));
                    }
                }
                const size_t r_conv = region_converted.load(std::memory_order_relaxed);
                const size_t r_miss = region_missing.load(std::memory_order_relaxed);
                converted_chunks += r_conv;
                missing_chunks += r_miss;
                const auto region_bytes = writer.build();
                log_cb("    -> 完了: 変換 " + std::to_string(r_conv) + " チャンク, 欠損 " +
                       std::to_string(r_miss) + " チャンク (" + std::to_string(region_bytes.size()) + " bytes)");
                out_container.add_file(entry_name, std::move(region_bytes));
            }
        }

        out_container.add_file("level.dat", out_level_bytes);

        log_cb("[5/6] コンテナサイズ計測および level.dat (SizeOnDisk) 更新中...");
        const auto pre_uncompressed = out_container.build_uncompressed();
        level_opts.size_on_disk = static_cast<int64_t>(pre_uncompressed.size());
        out_level_doc = world_converter::legacy_console::convert_level_dat(
            java_level_doc, level_opts, std::nullopt);
        out_level_bytes = world_converter::nbt::write_nbt(out_level_doc);

        world_converter::save_format::WiiUSaveContainer final_container;
        final_container.version_flags = out_container.version_flags;
        for (const auto& entry : out_container.files()) {
            if (entry.path == "level.dat") {
                final_container.add_file("level.dat", out_level_bytes, entry.reserved);
            } else {
                final_container.add_file(entry.path, entry.data, entry.reserved);
            }
        }

        log_cb("[6/6] セーブコンテナ結合・Zlib 圧縮・ファイルおよび .ext 書き出し中...");
        const auto uncompressed = final_container.build_uncompressed();
        const auto compressed = world_converter::save_format::WiiUSaveContainer::compress_wiiu(uncompressed);
        write_file_bytes(cfg.out_path, compressed);

        world_converter::save_format::WiiUExtMetadata ext_meta;
        ext_meta.extra_data = 0x8u | (10u << 4) | (1945u << 16); // ModernEnd=1, SaveVersion=10, SaveBuild=1945 (79900a8)
        ext_meta.save_title = cfg.world_title;
        if (ext_meta.save_title.empty()) {
            if (auto it = java_level_doc.root.find("Data"); it != java_level_doc.root.end()) {
                if (const auto* jdata = it->second.as_compound()) {
                    if (auto ln = jdata->find("LevelName"); ln != jdata->end()) {
                        if (const auto* s = ln->second.as_string(); s && !s->empty()) {
                            ext_meta.save_title = *s;
                        }
                    }
                }
            }
        }
        if (const auto* out_data = out_level_doc.root.at("Data").as_compound()) {
            if (auto it = out_data->find("RandomSeed"); it != out_data->end()) {
                if (const auto v = it->second.as_long()) ext_meta.seed = *v;
            }
        }
        if (ext_meta.save_title.empty()) {
            ext_meta.save_title = path_to_u8(cfg.java_dir.filename());
        }
        auto host_opts = cfg.host_options;
        host_opts.world_size = cfg.new_gen ? 1 : 0;
        if (const auto* out_data = out_level_doc.root.at("Data").as_compound()) {
            if (auto it = out_data->find("generatorName"); it != out_data->end()) {
                if (const auto* s = it->second.as_string()) host_opts.flat_world = (*s == "flat");
            }
        }
        ext_meta.host_options = host_opts.to_bitmask();

        std::vector<uint8_t> icon_png;
        const fs::path icon_path = cfg.java_dir / "icon.png";
        std::error_code ec;
        if (fs::is_regular_file(icon_path, ec)) {
            icon_png = read_file_bytes(icon_path);
        }
        const auto ext_bytes = world_converter::save_format::build_wiiu_ext_file(ext_meta, icon_png);
        fs::path ext_path = cfg.out_path;
        ext_path += ".ext";
        write_file_bytes(ext_path, ext_bytes);

        std::ostringstream oss;
        oss << "変換完了!\n"
            << "  出力先: " << path_to_u8(cfg.out_path) << "\n"
            << "  出力先 (.ext): " << path_to_u8(ext_path) << " (" << ext_bytes.size() << " bytes)\n"
            << "  変換チャンク数: " << converted_chunks << "\n"
            << "  欠損チャンク数: " << missing_chunks << "\n"
            << "  コンテナ内ファイル数: " << out_container.files().size() << "\n"
            << "  非圧縮サイズ: " << uncompressed.size() << " bytes\n"
            << "  圧縮後サイズ: " << compressed.size() << " bytes\n";
        res.success = true;
        res.log_text = oss.str();
    } catch (const std::exception& ex) {
        res.success = false;
        res.log_text = std::string("変換エラー: ") + ex.what() + "\n";
    }
    return res;
}

class WorldConverterFrame : public wxFrame {
public:
    WorldConverterFrame()
        : wxFrame(nullptr, wxID_ANY, u8("ReMCC - Java Edition -> Wii U"),
                  wxDefaultPosition, wxSize(1040, 760)) {
        SetMinSize(wxSize(940, 660));

        auto* top_sizer = new wxBoxSizer(wxVERTICAL);
        auto* notebook = new wxNotebook(this, wxID_ANY);

        auto* panel = new wxPanel(notebook);
        auto* root = new wxBoxSizer(wxVERTICAL);

        // 1. Source Java Edition World
        auto* src_box = new wxStaticBoxSizer(wxVERTICAL, panel, u8("1. 変換元 Java Edition ワールドフォルダ"));
        auto* row_saved = new wxBoxSizer(wxHORIZONTAL);
        row_saved->Add(new wxStaticText(panel, wxID_ANY, u8("ワールド選択:")),
                       0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        saved_choice_ = new wxBitmapComboBox(panel, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                                             0, nullptr, wxCB_READONLY);
        row_saved->Add(saved_choice_, 1, wxEXPAND | wxRIGHT, 6);
        auto* btn_browse_dir = new wxButton(panel, wxID_ANY, u8("フォルダを選択..."));
        row_saved->Add(btn_browse_dir, 0);
        src_box->Add(row_saved, 0, wxEXPAND | wxALL, 4);

        auto* row_path = new wxBoxSizer(wxHORIZONTAL);
        row_path->Add(new wxStaticText(panel, wxID_ANY, u8("フォルダパス:")),
                      0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        java_dir_ctrl_ = new wxTextCtrl(panel, wxID_ANY);
        row_path->Add(java_dir_ctrl_, 1, wxEXPAND);
        src_box->Add(row_path, 0, wxEXPAND | wxALL, 4);

        root->Add(src_box, 0, wxEXPAND | wxALL, 8);

        // 2. Conversion Options (including searchable block replacement with default unimplemented rules)
        auto* opt_box = new wxStaticBoxSizer(wxVERTICAL, panel, u8("2. 変換オプション"));
        auto* dim_row = new wxBoxSizer(wxHORIZONTAL);
        dim_row->Add(new wxStaticText(panel, wxID_ANY, u8("変換ディメンジョン:")),
                     0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
        chk_dim_overworld_ = new wxCheckBox(panel, wxID_ANY, u8("Overworld (現世)"));
        chk_dim_overworld_->SetValue(true);
        chk_dim_nether_ = new wxCheckBox(panel, wxID_ANY, u8("Nether (ネザー)"));
        chk_dim_nether_->SetValue(true);
        chk_dim_end_ = new wxCheckBox(panel, wxID_ANY, u8("The End (エンド)"));
        chk_dim_end_->SetValue(true);
        dim_row->Add(chk_dim_overworld_, 0, wxRIGHT, 14);
        dim_row->Add(chk_dim_nether_, 0, wxRIGHT, 14);
        dim_row->Add(chk_dim_end_, 0);
        opt_box->Add(dim_row, 0, wxALL, 4);

        auto* chk_row = new wxBoxSizer(wxHORIZONTAL);
        chk_entities_ = new wxCheckBox(panel, wxID_ANY, u8("エンティティを変換する"));
        chk_entities_->SetValue(false);
        chk_tile_entities_ = new wxCheckBox(panel, wxID_ANY, u8("ブロックエンティティを変換する"));
        chk_tile_entities_->SetValue(false);
        chk_row->Add(chk_entities_, 0, wxRIGHT, 16);
        chk_row->Add(chk_tile_entities_, 0);
        opt_box->Add(chk_row, 0, wxALL, 4);

        wxArrayString biome_choices;
        for (const auto& b : get_biome_catalog()) {
            biome_choices.Add(u8(b.label));
        }

        auto* biome_row = new wxBoxSizer(wxHORIZONTAL);
        chk_replace_biome_ = new wxCheckBox(panel, wxID_ANY, u8("バイオームを置換する (全置換先):"));
        biome_combo_ = new wxComboBox(panel, wxID_ANY, u8("1: Plains (平原)"),
                                      wxDefaultPosition, wxSize(260, -1), biome_choices, wxCB_DROPDOWN);
        biome_combo_->AutoComplete(biome_choices);
        biome_row->Add(chk_replace_biome_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        biome_row->Add(biome_combo_, 0, wxALIGN_CENTER_VERTICAL);
        opt_box->Add(biome_row, 0, wxALL, 4);

        chk_replace_blocks_ = new wxCheckBox(panel, wxID_ANY, u8("ブロックを置換する (初期設定: 未実装ブロックを空気に変換)"));
        chk_replace_blocks_->SetValue(true);
        opt_box->Add(chk_replace_blocks_, 0, wxLEFT | wxRIGHT | wxTOP, 4);

        wxArrayString block_choices;
        for (const auto& entry : get_block_catalog()) {
            block_choices.Add(u8(entry.label));
        }

        wxArrayString from_data_choices;
        from_data_choices.Add("All");
        for (int d = 0; d <= 15; ++d) {
            from_data_choices.Add(std::to_string(d));
        }

        wxArrayString to_data_choices;
        to_data_choices.Add("Keep");
        for (int d = 0; d <= 15; ++d) {
            to_data_choices.Add(std::to_string(d));
        }

        auto* rule_row = new wxBoxSizer(wxHORIZONTAL);
        rule_row->Add(new wxStaticText(panel, wxID_ANY, u8("元:")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
        from_block_combo_ = new wxComboBox(panel, wxID_ANY, u8("159: Terracotta (テラコッタ / 色付き粘土)"),
                                           wxDefaultPosition, wxSize(260, -1), block_choices, wxCB_DROPDOWN);
        from_block_combo_->AutoComplete(block_choices);
        rule_row->Add(from_block_combo_, 1, wxRIGHT, 4);

        from_data_combo_ = new wxComboBox(panel, wxID_ANY, "All",
                                          wxDefaultPosition, wxSize(72, -1), from_data_choices, wxCB_DROPDOWN);
        from_data_combo_->AutoComplete(from_data_choices);
        rule_row->Add(from_data_combo_, 0, wxRIGHT, 8);

        rule_row->Add(new wxStaticText(panel, wxID_ANY, u8("先:")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
        to_block_combo_ = new wxComboBox(panel, wxID_ANY, u8("0: Air (空気)"),
                                         wxDefaultPosition, wxSize(240, -1), block_choices, wxCB_DROPDOWN);
        to_block_combo_->AutoComplete(block_choices);
        rule_row->Add(to_block_combo_, 1, wxRIGHT, 4);

        to_data_combo_ = new wxComboBox(panel, wxID_ANY, "0",
                                        wxDefaultPosition, wxSize(72, -1), to_data_choices, wxCB_DROPDOWN);
        to_data_combo_->AutoComplete(to_data_choices);
        rule_row->Add(to_data_combo_, 0, wxRIGHT, 6);

        auto* btn_add_rule = new wxButton(panel, wxID_ANY, u8("追加"));
        auto* btn_update_rule = new wxButton(panel, wxID_ANY, u8("更新"));
        auto* btn_del_rule = new wxButton(panel, wxID_ANY, u8("削除"));
        auto* btn_reset_rules = new wxButton(panel, wxID_ANY, u8("リセット"));
        rule_row->Add(btn_add_rule, 0, wxRIGHT, 4);
        rule_row->Add(btn_update_rule, 0, wxRIGHT, 4);
        rule_row->Add(btn_del_rule, 0, wxRIGHT, 4);
        rule_row->Add(btn_reset_rules, 0);
        opt_box->Add(rule_row, 0, wxEXPAND | wxALL, 4);

        rules_list_ = new wxListBox(panel, wxID_ANY, wxDefaultPosition, wxSize(-1, 110));
        reset_default_rules();
        opt_box->Add(rules_list_, 0, wxEXPAND | wxALL, 4);

        root->Add(opt_box, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

        // 3. Output
        auto* out_box = new wxStaticBoxSizer(wxVERTICAL, panel, u8("3. 出力先設定"));
        auto* out_dir_row = new wxBoxSizer(wxHORIZONTAL);
        out_dir_row->Add(new wxStaticText(panel, wxID_ANY, u8("出力先フォルダ:")),
                         0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        out_dir_ctrl_ = new wxTextCtrl(panel, wxID_ANY, path_to_wx(fs::current_path() / "output"));
        out_dir_row->Add(out_dir_ctrl_, 1, wxEXPAND | wxRIGHT, 6);
        auto* btn_browse_out = new wxButton(panel, wxID_ANY, u8("フォルダを選択..."));
        out_dir_row->Add(btn_browse_out, 0);
        out_box->Add(out_dir_row, 0, wxEXPAND | wxALL, 4);

        auto* out_name_row = new wxBoxSizer(wxHORIZONTAL);
        out_name_row->Add(new wxStaticText(panel, wxID_ANY, u8("出力ファイル名:")),
                          0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        out_name_ctrl_ = new wxTextCtrl(panel, wxID_ANY, "");
        out_name_ctrl_->SetHint(u8("空欄の場合は変換元 JE ワールド名を使用 (拡張子なし)"));
        out_name_row->Add(out_name_ctrl_, 1, wxEXPAND);
        out_box->Add(out_name_row, 0, wxEXPAND | wxALL, 4);

        root->Add(out_box, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

        // 4. Run & Log
        auto* run_row = new wxBoxSizer(wxHORIZONTAL);
        run_row->AddStretchSpacer(1);
        run_btn_ = new wxButton(panel, wxID_ANY, u8("Wii U 形式へ変換実行"));
        run_row->Add(run_btn_, 0);
        root->Add(run_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

        auto* log_box = new wxStaticBoxSizer(wxVERTICAL, panel, u8("実行ログ"));
        log_ctrl_ = new wxTextCtrl(panel, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                                   wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH2);
        log_box->Add(log_ctrl_, 1, wxEXPAND | wxALL, 4);
        root->Add(log_box, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

        panel->SetSizer(root);
        notebook->AddPage(panel, u8("変換設定"));

        // --- Tab 2: World Settings (.ext / level.dat) ---
        auto* ws_panel = new wxPanel(notebook);
        auto* ws_root = new wxBoxSizer(wxVERTICAL);

        auto* basic_box = new wxStaticBoxSizer(wxVERTICAL, ws_panel, u8("基本ワールド設定 (level.dat / .ext)"));
        auto* title_row = new wxBoxSizer(wxHORIZONTAL);
        title_row->Add(new wxStaticText(ws_panel, wxID_ANY, u8("ワールド表示名:")),
                       0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        ws_title_ctrl_ = new wxTextCtrl(ws_panel, wxID_ANY, "");
        ws_title_ctrl_->SetHint(u8("空欄の場合は変換元 level.dat の LevelName を使用"));
        title_row->Add(ws_title_ctrl_, 1, wxEXPAND);
        basic_box->Add(title_row, 0, wxEXPAND | wxALL, 4);

        auto* mode_row = new wxBoxSizer(wxHORIZONTAL);
        mode_row->Add(new wxStaticText(ws_panel, wxID_ANY, u8("ゲームモード:")),
                      0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        wxArrayString gm_choices;
        gm_choices.Add(u8("0: サバイバル (Survival)"));
        gm_choices.Add(u8("1: クリエイティブ (Creative)"));
        gm_choices.Add(u8("2: アドベンチャー (Adventure)"));
        ws_gamemode_choice_ = new wxChoice(ws_panel, wxID_ANY, wxDefaultPosition, wxDefaultSize, gm_choices);
        ws_gamemode_choice_->SetSelection(2);
        mode_row->Add(ws_gamemode_choice_, 0, wxRIGHT, 16);

        mode_row->Add(new wxStaticText(ws_panel, wxID_ANY, u8("難易度:")),
                      0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        wxArrayString diff_choices;
        diff_choices.Add(u8("0: ピースフル (Peaceful)"));
        diff_choices.Add(u8("1: イージー (Easy)"));
        diff_choices.Add(u8("2: ノーマル (Normal)"));
        diff_choices.Add(u8("3: ハード (Hard)"));
        ws_diff_choice_ = new wxChoice(ws_panel, wxID_ANY, wxDefaultPosition, wxDefaultSize, diff_choices);
        ws_diff_choice_->SetSelection(0);
        mode_row->Add(ws_diff_choice_, 0, wxRIGHT, 16);

        ws_diff_locked_ = new wxCheckBox(ws_panel, wxID_ANY, u8("難易度固定 (DifficultyLocked)"));
        ws_hardcore_ = new wxCheckBox(ws_panel, wxID_ANY, u8("ハードコア"));
        mode_row->Add(ws_diff_locked_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
        mode_row->Add(ws_hardcore_, 0, wxALIGN_CENTER_VERTICAL);
        basic_box->Add(mode_row, 0, wxEXPAND | wxALL, 4);

        auto* gen_row = new wxBoxSizer(wxHORIZONTAL);
        ws_allow_commands_ = new wxCheckBox(ws_panel, wxID_ANY, u8("コマンド実行許可 (allowCommands)"));
        ws_has_creative_ = new wxCheckBox(ws_panel, wxID_ANY, u8("クリエイティブ履歴 (実績無効)"));
        ws_structures_ = new wxCheckBox(ws_panel, wxID_ANY, u8("構造物生成 (Structures)"));
        ws_structures_->SetValue(false);
        ws_bonus_chest_ = new wxCheckBox(ws_panel, wxID_ANY, u8("ボーナスチェスト"));
        gen_row->Add(ws_allow_commands_, 0, wxRIGHT, 14);
        gen_row->Add(ws_has_creative_, 0, wxRIGHT, 14);
        gen_row->Add(ws_structures_, 0, wxRIGHT, 14);
        gen_row->Add(ws_bonus_chest_, 0);
        basic_box->Add(gen_row, 0, wxALL, 4);
        ws_root->Add(basic_box, 0, wxEXPAND | wxALL, 8);

        auto* host_box = new wxStaticBoxSizer(wxVERTICAL, ws_panel, u8("ホストオプション / パーミッション (.ext 4J_HOSTOPTIONS)"));
        auto* host_grid = new wxGridSizer(0, 3, 6, 12);
        ws_pvp_ = new wxCheckBox(ws_panel, wxID_ANY, u8("PvP (対人攻撃許可)"));
        ws_pvp_->SetValue(true);
        ws_trust_players_ = new wxCheckBox(ws_panel, wxID_ANY, u8("プレイヤーを信頼 (TrustPlayers)"));
        ws_trust_players_->SetValue(true);
        ws_tnt_ = new wxCheckBox(ws_panel, wxID_ANY, u8("TNT 爆発許可"));
        ws_tnt_->SetValue(false);
        ws_fire_spreads_ = new wxCheckBox(ws_panel, wxID_ANY, u8("火の延焼 (FireSpreads)"));
        ws_fire_spreads_->SetValue(false);
        ws_friends_of_friends_ = new wxCheckBox(ws_panel, wxID_ANY, u8("フレンドのフレンド許可"));
        ws_friends_of_friends_->SetValue(true);
        ws_gamertags_ = new wxCheckBox(ws_panel, wxID_ANY, u8("ゲーマータグ表示"));
        ws_gamertags_->SetValue(true);
        ws_host_fly_ = new wxCheckBox(ws_panel, wxID_ANY, u8("ホスト特権: 飛行 (HostCanFly)"));
        ws_host_fly_->SetValue(true);
        ws_host_hunger_ = new wxCheckBox(ws_panel, wxID_ANY, u8("ホスト特権: 空腹無効"));
        ws_host_hunger_->SetValue(true);
        ws_host_invis_ = new wxCheckBox(ws_panel, wxID_ANY, u8("ホスト特権: 透明・無敵"));
        ws_host_invis_->SetValue(true);
        ws_disable_saving_ = new wxCheckBox(ws_panel, wxID_ANY, u8("セーブ無効 (DisableSaving)"));

        for (auto* cb : {ws_pvp_, ws_trust_players_, ws_tnt_, ws_fire_spreads_,
                         ws_friends_of_friends_, ws_gamertags_, ws_host_fly_,
                         ws_host_hunger_, ws_host_invis_, ws_disable_saving_}) {
            host_grid->Add(cb, 0, wxEXPAND);
        }
        host_box->Add(host_grid, 0, wxEXPAND | wxALL, 6);
        ws_root->Add(host_box, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

        auto* gr_box = new wxStaticBoxSizer(wxVERTICAL, ws_panel, u8("ゲームルール (.ext 4J_HOSTOPTIONS)"));
        auto* gr_grid = new wxGridSizer(0, 3, 6, 12);
        ws_keep_inventory_ = new wxCheckBox(ws_panel, wxID_ANY, u8("KeepInventory (死亡時アイテム保持)"));
        ws_mob_griefing_ = new wxCheckBox(ws_panel, wxID_ANY, u8("MobGriefing (モブによる破壊)"));
        ws_mob_griefing_->SetValue(false);
        ws_do_mob_spawning_ = new wxCheckBox(ws_panel, wxID_ANY, u8("DoMobSpawning (自然スポーン)"));
        ws_do_mob_spawning_->SetValue(false);
        ws_do_mob_loot_ = new wxCheckBox(ws_panel, wxID_ANY, u8("DoMobLoot (モブドロップ)"));
        ws_do_mob_loot_->SetValue(false);
        ws_do_tile_drops_ = new wxCheckBox(ws_panel, wxID_ANY, u8("DoTileDrops (ブロックドロップ)"));
        ws_do_tile_drops_->SetValue(true);
        ws_natural_regen_ = new wxCheckBox(ws_panel, wxID_ANY, u8("NaturalRegeneration (自然回復)"));
        ws_natural_regen_->SetValue(true);
        ws_do_daylight_ = new wxCheckBox(ws_panel, wxID_ANY, u8("DoDaylightCycle (時間経過)"));
        ws_do_daylight_->SetValue(false);
        ws_do_weather_ = new wxCheckBox(ws_panel, wxID_ANY, u8("DoWeatherCycle (天候変化)"));
        ws_do_weather_->SetValue(false);

        for (auto* cb : {ws_keep_inventory_, ws_mob_griefing_, ws_do_mob_spawning_,
                         ws_do_mob_loot_, ws_do_tile_drops_, ws_natural_regen_,
                         ws_do_daylight_, ws_do_weather_}) {
            gr_grid->Add(cb, 0, wxEXPAND);
        }
        gr_box->Add(gr_grid, 0, wxEXPAND | wxALL, 6);
        ws_root->Add(gr_box, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

        ws_panel->SetSizer(ws_root);
        notebook->AddPage(ws_panel, u8("ワールド設定 (.ext / level.dat)"));

        top_sizer->Add(notebook, 1, wxEXPAND);
        SetSizer(top_sizer);

        // Bindings
        saved_choice_->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent&) {
            const int idx = saved_choice_->GetSelection();
            if (idx != wxNOT_FOUND && static_cast<size_t>(idx) < worlds_.size()) {
                java_dir_ctrl_->SetValue(path_to_wx(worlds_[static_cast<size_t>(idx)].path));
                load_world_settings_from_je(worlds_[static_cast<size_t>(idx)].path);
            }
        });
        btn_browse_dir->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            wxDirDialog dlg(this, u8("Java Edition ワールドフォルダを選択"));
            if (dlg.ShowModal() == wxID_OK) {
                java_dir_ctrl_->SetValue(dlg.GetPath());
                load_world_settings_from_je(wx_to_path(dlg.GetPath()));
            }
        });
        btn_add_rule->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { add_rule_from_combos(); });
        btn_update_rule->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { update_selected_rule_from_combos(); });
        rules_list_->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) { load_selected_rule_to_combos(); });
        btn_del_rule->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const int sel = rules_list_->GetSelection();
            if (sel != wxNOT_FOUND) {
                const size_t idx = static_cast<size_t>(sel);
                if (idx < rule_specs_.size()) {
                    rule_specs_.erase(rule_specs_.begin() + static_cast<ptrdiff_t>(idx));
                }
                rules_list_->Delete(static_cast<unsigned int>(sel));
            }
        });
        btn_reset_rules->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { reset_default_rules(); });
        btn_browse_out->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            wxDirDialog dlg(this, u8("出力先フォルダを選択"), out_dir_ctrl_->GetValue());
            if (dlg.ShowModal() == wxID_OK) {
                out_dir_ctrl_->SetValue(dlg.GetPath());
            }
        });
        run_btn_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { start_conversion(); });

        refresh_saved_worlds();
        load_gui_options();
        Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& ev) {
            save_gui_options();
            ev.Skip();
        });
    }

private:
    void save_gui_options() {
        try {
            std::ostringstream oss;
            oss << "{\n"
                << "  \"out_dir\": \"" << json_escape(path_to_u8(wx_to_path(out_dir_ctrl_->GetValue()))) << "\",\n"
                << "  \"convert_overworld\": " << (chk_dim_overworld_->GetValue() ? "true" : "false") << ",\n"
                << "  \"convert_nether\": " << (chk_dim_nether_->GetValue() ? "true" : "false") << ",\n"
                << "  \"convert_the_end\": " << (chk_dim_end_->GetValue() ? "true" : "false") << ",\n"
                << "  \"convert_entities\": " << (chk_entities_->GetValue() ? "true" : "false") << ",\n"
                << "  \"convert_tile_entities\": " << (chk_tile_entities_->GetValue() ? "true" : "false") << ",\n"
                << "  \"replace_biome\": " << (chk_replace_biome_->GetValue() ? "true" : "false") << ",\n"
                << "  \"biome\": \"" << json_escape(std::string(biome_combo_->GetValue().ToUTF8().data())) << "\",\n"
                << "  \"replace_blocks\": " << (chk_replace_blocks_->GetValue() ? "true" : "false") << ",\n"
                << "  \"block_rules\": [";
            for (size_t i = 0; i < rule_specs_.size(); ++i) {
                if (i > 0) oss << ", ";
                oss << "\"" << json_escape(rule_specs_[i]) << "\"";
            }
            oss << "]\n}\n";

            const std::string text = oss.str();
            const std::vector<uint8_t> bytes(text.begin(), text.end());
            write_file_bytes(get_gui_config_path(), bytes);
        } catch (...) {
        }
    }

    void load_gui_options() {
        try {
            const fs::path cfg_path = get_gui_config_path();
            std::error_code ec;
            if (!fs::is_regular_file(cfg_path, ec)) {
                return;
            }
            const auto bytes = read_file_bytes(cfg_path);
            std::unordered_map<std::string, bool> bools;
            std::unordered_map<std::string, std::string> strings;
            std::unordered_map<std::string, std::vector<std::string>> arrays;
            SimpleJsonObjectParser parser(std::string(bytes.begin(), bytes.end()));
            if (!parser.parse(bools, strings, arrays)) {
                return;
            }

            if (auto it = bools.find("convert_overworld"); it != bools.end()) chk_dim_overworld_->SetValue(it->second);
            if (auto it = bools.find("convert_nether"); it != bools.end()) chk_dim_nether_->SetValue(it->second);
            if (auto it = bools.find("convert_the_end"); it != bools.end()) chk_dim_end_->SetValue(it->second);
            if (auto it = bools.find("convert_entities"); it != bools.end()) chk_entities_->SetValue(it->second);
            if (auto it = bools.find("convert_tile_entities"); it != bools.end()) chk_tile_entities_->SetValue(it->second);
            if (auto it = bools.find("replace_biome"); it != bools.end()) chk_replace_biome_->SetValue(it->second);
            if (auto it = bools.find("replace_blocks"); it != bools.end()) chk_replace_blocks_->SetValue(it->second);

            if (auto it = strings.find("biome"); it != strings.end() && !it->second.empty()) {
                biome_combo_->SetValue(u8(it->second));
            }
            if (auto it = strings.find("out_dir"); it != strings.end() && !it->second.empty()) {
                out_dir_ctrl_->SetValue(u8(it->second));
            }
            if (auto it = arrays.find("block_rules"); it != arrays.end()) {
                rule_specs_.clear();
                rules_list_->Clear();
                for (const auto& spec : it->second) {
                    try {
                        add_rule_spec(spec);
                    } catch (...) {
                    }
                }
            }
        } catch (...) {
        }
    }
    void reset_default_rules() {
        rule_specs_.clear();
        rules_list_->Clear();
        add_rule_spec("137:0:0");
        add_rule_spec("210:0:0");
        add_rule_spec("211:0:0");
        add_rule_spec("217:0:0");
        add_rule_spec("255:0:0");
    }

    void add_rule_spec(const std::string& spec) {
        const auto rule = parse_block_change(spec);
        rule_specs_.push_back(spec);
        rules_list_->Append(u8(format_rule_display(rule)));
    }

    std::string build_rule_spec_from_combos() {
        const std::string from_str = from_block_combo_->GetValue().ToUTF8().data();
        const std::string from_data_str = from_data_combo_->GetValue().ToUTF8().data();
        const std::string to_str = to_block_combo_->GetValue().ToUTF8().data();
        const std::string to_data_str = to_data_combo_->GetValue().ToUTF8().data();

        const int from_id = parse_leading_int(from_str);
        const int to_id = parse_leading_int(to_str);

        std::string rule = std::to_string(from_id);
        if (!from_data_str.empty() && from_data_str.find("All") == std::string::npos &&
            from_data_str.find("指定なし") == std::string::npos) {
            rule += "@" + std::to_string(parse_leading_int(from_data_str));
        }
        rule += ":" + std::to_string(to_id);
        if (!to_data_str.empty() && to_data_str.find("Keep") == std::string::npos &&
            to_data_str.find("そのまま") == std::string::npos) {
            rule += ":" + std::to_string(parse_leading_int(to_data_str));
        }
        return rule;
    }

    void add_rule_from_combos() {
        try {
            add_rule_spec(build_rule_spec_from_combos());
        } catch (const std::exception& ex) {
            wxMessageBox(u8(std::string("ルール追加エラー: ") + ex.what()),
                         u8("エラー"), wxOK | wxICON_WARNING, this);
        }
    }

    void update_selected_rule_from_combos() {
        const int sel = rules_list_->GetSelection();
        if (sel == wxNOT_FOUND || static_cast<size_t>(sel) >= rule_specs_.size()) {
            wxMessageBox(u8("変更するルールをリストから選択してください。"),
                         u8("未選択"), wxOK | wxICON_INFORMATION, this);
            return;
        }
        try {
            const std::string spec = build_rule_spec_from_combos();
            const auto rule = parse_block_change(spec);
            rule_specs_[static_cast<size_t>(sel)] = spec;
            rules_list_->SetString(static_cast<unsigned int>(sel), u8(format_rule_display(rule)));
            rules_list_->SetSelection(sel);
        } catch (const std::exception& ex) {
            wxMessageBox(u8(std::string("ルール更新エラー: ") + ex.what()),
                         u8("エラー"), wxOK | wxICON_WARNING, this);
        }
    }

    void load_selected_rule_to_combos() {
        const int sel = rules_list_->GetSelection();
        if (sel == wxNOT_FOUND || static_cast<size_t>(sel) >= rule_specs_.size()) {
            return;
        }
        try {
            const auto rule = parse_block_change(rule_specs_[static_cast<size_t>(sel)]);
            from_block_combo_->SetValue(u8(find_block_label(rule.from_block)));
            from_data_combo_->SetValue(
                rule.from_data.empty() ? wxString("All") : wxString(std::to_string(rule.from_data.front())));
            to_block_combo_->SetValue(u8(find_block_label(rule.to_block)));
            to_data_combo_->SetValue(
                (rule.to_data < 0) ? wxString("Keep") : wxString(std::to_string(rule.to_data)));
        } catch (const std::exception&) {
        }
    }

    void append_log(const std::string& text) {
        log_ctrl_->AppendText(u8(text));
        if (text.empty() || text.back() != '\n') {
            log_ctrl_->AppendText("\n");
        }
    }

    wxBitmap load_world_icon(const fs::path& world_dir) {
        const fs::path icon_path = world_dir / "icon.png";
        std::error_code ec;
        if (fs::is_regular_file(icon_path, ec)) {
            wxImage img(path_to_wx(icon_path), wxBITMAP_TYPE_PNG);
            if (img.IsOk()) {
                img.Rescale(24, 24, wxIMAGE_QUALITY_HIGH);
                return wxBitmap(img);
            }
        }
        return wxArtProvider::GetBitmap(wxART_FOLDER, wxART_OTHER, wxSize(24, 24));
    }

    void load_world_settings_from_je(const fs::path& world_dir) {
        try {
            world_converter::java::JavaWorldDirectory jw(world_dir);
            if (!jw.is_valid()) return;
            const auto doc = jw.read_and_validate_level_dat();
            const auto it = doc.root.find("Data");
            if (it == doc.root.end()) return;
            const auto* d = it->second.as_compound();
            if (!d) return;

            if (auto ln = d->find("LevelName"); ln != d->end()) {
                if (const auto* s = ln->second.as_string()) ws_title_ctrl_->SetValue(u8(*s));
            }
        } catch (...) {
        }
    }

    void refresh_saved_worlds() {
        worlds_ = discover_je_worlds();
        saved_choice_->Clear();
        for (const auto& w : worlds_) {
            saved_choice_->Append(u8(w.name), load_world_icon(w.path));
        }
        if (!worlds_.empty()) {
            saved_choice_->SetSelection(0);
            java_dir_ctrl_->SetValue(path_to_wx(worlds_[0].path));
            load_world_settings_from_je(worlds_[0].path);
        }
    }

    void start_conversion() {
        const wxString java_dir_wx = java_dir_ctrl_->GetValue();
        const wxString out_dir_wx = out_dir_ctrl_->GetValue();
        const wxString out_name_wx = out_name_ctrl_->GetValue().Trim(true).Trim(false);
        if (java_dir_wx.empty() || out_dir_wx.empty()) {
            wxMessageBox(u8("変換元ワールドフォルダと出力先フォルダを指定してください。"),
                         u8("入力不足"), wxOK | wxICON_WARNING, this);
            return;
        }

        const fs::path java_path = wx_to_path(java_dir_wx);
        fs::path out_name_path = out_name_wx.empty() ? java_path.filename() : wx_to_path(out_name_wx);
        if (out_name_path.empty()) {
            out_name_path = "converted_wiiu";
        }

        GuiConversionConfig cfg;
        cfg.java_dir = java_path;
        cfg.out_path = wx_to_path(out_dir_wx) / out_name_path;
        cfg.convert_overworld = chk_dim_overworld_->GetValue();
        cfg.convert_nether = chk_dim_nether_->GetValue();
        cfg.convert_the_end = chk_dim_end_->GetValue();
        cfg.convert_entities = chk_entities_->GetValue();
        cfg.convert_tile_entities = chk_tile_entities_->GetValue();

        // Populate World Settings (.ext / level.dat)
        cfg.world_title = ws_title_ctrl_->GetValue().Trim(true).Trim(false).ToUTF8().data();
        cfg.allow_commands = ws_allow_commands_->GetValue();
        cfg.hardcore = ws_hardcore_->GetValue();
        cfg.difficulty_locked = ws_diff_locked_->GetValue();
        cfg.host_options.game_type = static_cast<uint8_t>(std::max(0, ws_gamemode_choice_->GetSelection()));
        cfg.host_options.difficulty = static_cast<uint8_t>(std::max(0, ws_diff_choice_->GetSelection()));
        cfg.host_options.has_been_in_creative = ws_has_creative_->GetValue();
        cfg.host_options.structures = ws_structures_->GetValue();
        cfg.host_options.bonus_chest = ws_bonus_chest_->GetValue();
        cfg.host_options.pvp = ws_pvp_->GetValue();
        cfg.host_options.trust_players = ws_trust_players_->GetValue();
        cfg.host_options.tnt = ws_tnt_->GetValue();
        cfg.host_options.fire_spreads = ws_fire_spreads_->GetValue();
        cfg.host_options.friends_of_friends = ws_friends_of_friends_->GetValue();
        cfg.host_options.gamertags = ws_gamertags_->GetValue();
        cfg.host_options.host_can_fly = ws_host_fly_->GetValue();
        cfg.host_options.host_can_change_hunger = ws_host_hunger_->GetValue();
        cfg.host_options.host_can_be_invisible = ws_host_invis_->GetValue();
        cfg.host_options.disable_saving = ws_disable_saving_->GetValue();
        cfg.host_options.keep_inventory = ws_keep_inventory_->GetValue();
        cfg.host_options.mob_griefing = ws_mob_griefing_->GetValue();
        cfg.host_options.do_mob_spawning = ws_do_mob_spawning_->GetValue();
        cfg.host_options.do_mob_loot = ws_do_mob_loot_->GetValue();
        cfg.host_options.do_tile_drops = ws_do_tile_drops_->GetValue();
        cfg.host_options.natural_regeneration = ws_natural_regen_->GetValue();
        cfg.host_options.do_daylight_cycle = ws_do_daylight_->GetValue();
        cfg.host_options.do_weather_cycle = ws_do_weather_->GetValue();

        try {
            if (chk_replace_biome_->GetValue()) {
                cfg.mapper_opts.replace_biomes = true;
                const std::string bid_str = biome_combo_->GetValue().ToUTF8().data();
                const int bid = bid_str.empty() ? 1 : parse_leading_int(bid_str);
                cfg.mapper_opts.biome_changes.push_back(
                    world_converter::block_mapping::BiomeChangeRule{1000, static_cast<uint8_t>(bid)});
            }
            if (chk_replace_blocks_->GetValue()) {
                cfg.mapper_opts.replace_blocks = true;
                for (const auto& line : rule_specs_) {
                    if (!line.empty()) {
                        const auto rule = parse_block_change(line);
                        if (is_unimplemented_block_id(rule.from_block)) {
                            const uint8_t to_d = (rule.to_data >= 0) ? static_cast<uint8_t>(rule.to_data & 0x0F) : 0;
                            cfg.mapper_opts.set_unimplemented_replacement(
                                static_cast<uint8_t>(rule.from_block), rule.to_block, to_d);
                        } else {
                            cfg.mapper_opts.block_changes.push_back(rule);
                        }
                    }
                }
            }
        } catch (const std::exception& ex) {
            wxMessageBox(u8(std::string("設定エラー: ") + ex.what()),
                         u8("エラー"), wxOK | wxICON_ERROR, this);
            return;
        }

        save_gui_options();
        run_btn_->Disable();
        append_log("変換を開始します: " + path_to_u8(cfg.java_dir) + " -> " + path_to_u8(cfg.out_path));

        std::thread([this, cfg]() {
            auto log_cb = [this](const std::string& msg) {
                CallAfter([this, msg]() { append_log(msg); });
            };
            ConversionResult result = run_conversion(cfg, log_cb);
            CallAfter([this, result = std::move(result)]() {
                run_btn_->Enable();
                append_log(result.log_text);
                if (result.success) {
                    wxMessageBox(u8("Wii U 形式への変換が完了しました。"),
                                 u8("完了"), wxOK | wxICON_INFORMATION, this);
                } else {
                    wxMessageBox(u8(result.log_text),
                                 u8("変換エラー"), wxOK | wxICON_ERROR, this);
                }
            });
        }).detach();
    }

    wxBitmapComboBox* saved_choice_ = nullptr;
    wxTextCtrl* java_dir_ctrl_ = nullptr;
    wxCheckBox* chk_dim_overworld_ = nullptr;
    wxCheckBox* chk_dim_nether_ = nullptr;
    wxCheckBox* chk_dim_end_ = nullptr;
    wxCheckBox* chk_entities_ = nullptr;
    wxCheckBox* chk_tile_entities_ = nullptr;
    wxCheckBox* chk_replace_biome_ = nullptr;
    wxComboBox* biome_combo_ = nullptr;
    wxCheckBox* chk_replace_blocks_ = nullptr;
    wxComboBox* from_block_combo_ = nullptr;
    wxComboBox* from_data_combo_ = nullptr;
    wxComboBox* to_block_combo_ = nullptr;
    wxComboBox* to_data_combo_ = nullptr;
    wxListBox* rules_list_ = nullptr;
    std::vector<std::string> rule_specs_;
    wxTextCtrl* out_dir_ctrl_ = nullptr;
    wxTextCtrl* out_name_ctrl_ = nullptr;
    wxButton* run_btn_ = nullptr;
    wxTextCtrl* log_ctrl_ = nullptr;

    // World settings tab controls
    wxTextCtrl* ws_title_ctrl_ = nullptr;
    wxChoice* ws_gamemode_choice_ = nullptr;
    wxChoice* ws_diff_choice_ = nullptr;
    wxCheckBox* ws_diff_locked_ = nullptr;
    wxCheckBox* ws_hardcore_ = nullptr;
    wxCheckBox* ws_allow_commands_ = nullptr;
    wxCheckBox* ws_has_creative_ = nullptr;
    wxCheckBox* ws_structures_ = nullptr;
    wxCheckBox* ws_bonus_chest_ = nullptr;
    wxCheckBox* ws_pvp_ = nullptr;
    wxCheckBox* ws_trust_players_ = nullptr;
    wxCheckBox* ws_tnt_ = nullptr;
    wxCheckBox* ws_fire_spreads_ = nullptr;
    wxCheckBox* ws_friends_of_friends_ = nullptr;
    wxCheckBox* ws_gamertags_ = nullptr;
    wxCheckBox* ws_host_fly_ = nullptr;
    wxCheckBox* ws_host_hunger_ = nullptr;
    wxCheckBox* ws_host_invis_ = nullptr;
    wxCheckBox* ws_disable_saving_ = nullptr;
    wxCheckBox* ws_keep_inventory_ = nullptr;
    wxCheckBox* ws_mob_griefing_ = nullptr;
    wxCheckBox* ws_do_mob_spawning_ = nullptr;
    wxCheckBox* ws_do_mob_loot_ = nullptr;
    wxCheckBox* ws_do_tile_drops_ = nullptr;
    wxCheckBox* ws_natural_regen_ = nullptr;
    wxCheckBox* ws_do_daylight_ = nullptr;
    wxCheckBox* ws_do_weather_ = nullptr;

    std::vector<DiscoveredWorld> worlds_;
};

class WorldConverterApp : public wxApp {
public:
    bool OnInit() override {
        wxInitAllImageHandlers();
        auto* frame = new WorldConverterFrame();
        frame->Show(true);
        return true;
    }
};

} // namespace

wxIMPLEMENT_APP(WorldConverterApp);
