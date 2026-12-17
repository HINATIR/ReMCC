#include "world_converter/legacy_console/entity_converter.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace world_converter::legacy_console {

namespace {

std::string to_lower_ascii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::string strip_minecraft_prefix(const std::string& s) {
    constexpr std::string_view kPrefix = "minecraft:";
    if (s.size() >= kPrefix.size() &&
        to_lower_ascii(s.substr(0, kPrefix.size())) == kPrefix) {
        return s.substr(kPrefix.size());
    }
    return s;
}

std::string extract_json_text_simple(const std::string& raw) {
    // Minimal JSON text component extractor for Sign Text1..Text4: {"text":"..."}
    std::string trimmed = raw;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) {
        trimmed.erase(trimmed.begin());
    }
    if (trimmed.empty() || trimmed == "null") {
        return "";
    }
    if (trimmed.front() != '{') {
        if (trimmed.size() >= 2 && trimmed.front() == '"' && trimmed.back() == '"') {
            return trimmed.substr(1, trimmed.size() - 2);
        }
        return trimmed;
    }
    const auto pos = trimmed.find("\"text\"");
    if (pos == std::string::npos) {
        return "";
    }
    const auto colon = trimmed.find(':', pos + 6);
    if (colon == std::string::npos) {
        return "";
    }
    const auto q1 = trimmed.find('"', colon + 1);
    if (q1 == std::string::npos) {
        return "";
    }
    std::string out;
    for (size_t i = q1 + 1; i < trimmed.size(); ++i) {
        if (trimmed[i] == '\\' && i + 1 < trimmed.size()) {
            out.push_back(trimmed[++i]);
        } else if (trimmed[i] == '"') {
            break;
        } else {
            out.push_back(trimmed[i]);
        }
    }
    return out;
}

void convert_item_list_tag(nbt::NbtCompound& parent, const char* key);

bool convert_item_compound(nbt::NbtCompound& item) {
    auto it = item.find("id");
    if (it == item.end()) {
        return false;
    }
    bool ok = false;
    if (const auto* s = it->second.as_string()) {
        const auto mapped = map_item_id(*s);
        if (!mapped) {
            return false;
        }
        item.insert_or_assign("id", nbt::NbtTag{*mapped});
        ok = true;
    } else if (it->second.as_short().has_value()) {
        ok = true;
    } else if (auto v = it->second.as_int()) {
        item.insert_or_assign("id", nbt::NbtTag{static_cast<int16_t>(*v)});
        ok = true;
    }
    if (!ok) {
        return false;
    }

    if (auto tag_it = item.find("tag"); tag_it != item.end()) {
        if (auto* tag_comp = tag_it->second.as_compound()) {
            if (auto bet_it = tag_comp->find("BlockEntityTag"); bet_it != tag_comp->end()) {
                if (auto* bet_comp = bet_it->second.as_compound()) {
                    convert_item_list_tag(*bet_comp, "Items");
                }
            }
        }
    }
    return true;
}

void convert_item_list_tag(nbt::NbtCompound& parent, const char* key) {
    auto it = parent.find(key);
    if (it == parent.end()) {
        return;
    }
    auto* list = it->second.as_list();
    if (!list) {
        return;
    }
    std::vector<nbt::NbtTag> kept;
    kept.reserve(list->elements.size());
    for (auto& elem : list->elements) {
        if (auto* comp = elem.as_compound()) {
            if (comp->empty() || !comp->contains("id")) {
                kept.push_back(std::move(elem));
                continue;
            }
            if (convert_item_compound(*comp)) {
                kept.push_back(std::move(elem));
            }
        }
    }
    list->elements = std::move(kept);
}

void convert_single_entity(nbt::NbtCompound& ent);

void convert_passengers(nbt::NbtCompound& ent) {
    if (auto it = ent.find("Passengers"); it != ent.end()) {
        if (auto* list = it->second.as_list()) {
            std::vector<nbt::NbtTag> kept;
            for (auto& elem : list->elements) {
                if (auto* child = elem.as_compound()) {
                    auto id_it = child->find("id");
                    if (id_it != child->end()) {
                        if (const auto* s = id_it->second.as_string()) {
                            if (map_entity_id(*s).has_value()) {
                                convert_single_entity(*child);
                                kept.push_back(std::move(elem));
                            }
                        }
                    }
                }
            }
            list->elements = std::move(kept);
        }
    }
}

void convert_single_entity(nbt::NbtCompound& ent) {
    if (auto id_it = ent.find("id"); id_it != ent.end()) {
        if (const auto* s = id_it->second.as_string()) {
            if (auto mapped = map_entity_id(*s)) {
                ent.insert_or_assign("id", nbt::NbtTag{*mapped});
            }
        }
    }

    convert_item_list_tag(ent, "Items");
    convert_item_list_tag(ent, "ArmorItems");
    convert_item_list_tag(ent, "HandItems");
    convert_item_list_tag(ent, "Equipment");

    if (auto it = ent.find("Item"); it != ent.end()) {
        if (auto* item_comp = it->second.as_compound()) {
            (void)convert_item_compound(*item_comp);
        }
    }

    // Villager Offers.Recipes
    if (auto off_it = ent.find("Offers"); off_it != ent.end()) {
        if (auto* offers = off_it->second.as_compound()) {
            if (auto rec_it = offers->find("Recipes"); rec_it != offers->end()) {
                if (auto* recipes = rec_it->second.as_list()) {
                    for (auto& elem : recipes->elements) {
                        if (auto* recipe = elem.as_compound()) {
                            for (const char* slot : {"buy", "buyB", "sell"}) {
                                if (auto s_it = recipe->find(slot); s_it != recipe->end()) {
                                    if (auto* item = s_it->second.as_compound()) {
                                        (void)convert_item_compound(*item);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    convert_passengers(ent);
}

} // namespace

std::optional<std::string> map_entity_id(const std::string& pc_id) {
    static const std::unordered_map<std::string, std::string> kMap = {
        {"item", "Item"},
        {"xp_orb", "XPOrb"},
        {"xporb", "XPOrb"},
        {"leash_knot", "LeashKnot"},
        {"leashknot", "LeashKnot"},
        {"painting", "Painting"},
        {"arrow", "Arrow"},
        {"spectral_arrow", "Arrow"},
        {"snowball", "Snowball"},
        {"egg", "ThrownEgg"},
        {"thrownegg", "ThrownEgg"},
        {"fireball", "Fireball"},
        {"small_fireball", "SmallFireball"},
        {"dragon_fireball", "minecraft:dragon_fireball"},
        {"dragonfireball", "minecraft:dragon_fireball"},
        {"shulker_bullet", "minecraft:shulker_bullet"},
        {"shulkerbullet", "minecraft:shulker_bullet"},
        {"llama_spit", "minecraft:llama_spit"},
        {"llamaspit", "minecraft:llama_spit"},
        {"area_effect_cloud", "minecraft:area_effect_cloud"},
        {"areaeffectcloud", "minecraft:area_effect_cloud"},
        {"lightning_bolt", "LightningBolt"},
        {"lightningbolt", "LightningBolt"},
        {"ender_pearl", "ThrownEnderpearl"},
        {"thrownenderpearl", "ThrownEnderpearl"},
        {"eye_of_ender_signal", "EyeOfEnderSignal"},
        {"eyeofendersignal", "EyeOfEnderSignal"},
        {"potion", "ThrownPotion"},
        {"thrownpotion", "ThrownPotion"},
        {"xp_bottle", "ThrownExpBottle"},
        {"thrownexpbottle", "ThrownExpBottle"},
        {"item_frame", "ItemFrame"},
        {"itemframe", "ItemFrame"},
        {"wither_skull", "WitherSkull"},
        {"witherskull", "WitherSkull"},
        {"tnt", "PrimedTnt"},
        {"primedtnt", "PrimedTnt"},
        {"falling_block", "FallingSand"},
        {"fallingsand", "FallingSand"},
        {"fireworks_rocket", "FireworksRocketEntity"},
        {"fireworksrocketentity", "FireworksRocketEntity"},
        {"armor_stand", "ArmorStand"},
        {"armorstand", "ArmorStand"},
        {"boat", "Boat"},
        {"minecart", "MinecartRideable"},
        {"minecartrideable", "MinecartRideable"},
        {"chest_minecart", "MinecartChest"},
        {"minecartchest", "MinecartChest"},
        {"furnace_minecart", "MinecartFurnace"},
        {"minecartfurnace", "MinecartFurnace"},
        {"tnt_minecart", "MinecartTNT"},
        {"minecarttnt", "MinecartTNT"},
        {"hopper_minecart", "MinecartHopper"},
        {"minecarthopper", "MinecartHopper"},
        {"spawner_minecart", "MinecartSpawner"},
        {"minecartspawner", "MinecartSpawner"},
        {"creeper", "Creeper"},
        {"skeleton", "Skeleton"},
        {"wither_skeleton", "Skeleton"},
        {"stray", "Skeleton"},
        {"spider", "Spider"},
        {"giant", "Giant"},
        {"zombie", "Zombie"},
        {"husk", "Zombie"},
        {"zombie_villager", "Zombie"},
        {"zombievillager", "Zombie"},
        {"slime", "Slime"},
        {"ghast", "Ghast"},
        {"zombie_pigman", "PigZombie"},
        {"pigzombie", "PigZombie"},
        {"enderman", "Enderman"},
        {"cave_spider", "CaveSpider"},
        {"cavespider", "CaveSpider"},
        {"silverfish", "Silverfish"},
        {"blaze", "Blaze"},
        {"magma_cube", "LavaSlime"},
        {"lavaslime", "LavaSlime"},
        {"ender_dragon", "EnderDragon"},
        {"enderdragon", "EnderDragon"},
        {"wither", "WitherBoss"},
        {"witherboss", "WitherBoss"},
        {"bat", "Bat"},
        {"witch", "Witch"},
        {"endermite", "Endermite"},
        {"guardian", "Guardian"},
        {"elder_guardian", "Guardian"},
        {"shulker", "minecraft:shulker"},
        {"pig", "Pig"},
        {"sheep", "Sheep"},
        {"cow", "Cow"},
        {"chicken", "Chicken"},
        {"squid", "Squid"},
        {"wolf", "Wolf"},
        {"mooshroom", "MushroomCow"},
        {"mushroomcow", "MushroomCow"},
        {"snowman", "SnowMan"},
        {"ocelot", "Ozelot"},
        {"ozelot", "Ozelot"},
        {"iron_golem", "VillagerGolem"},
        {"villager_golem", "VillagerGolem"},
        {"villagergolem", "VillagerGolem"},
        {"horse", "EntityHorse"},
        {"donkey", "EntityHorse"},
        {"mule", "EntityHorse"},
        {"zombie_horse", "EntityHorse"},
        {"skeleton_horse", "EntityHorse"},
        {"entityhorse", "EntityHorse"},
        {"rabbit", "Rabbit"},
        {"polar_bear", "minecraft:polar_bear"},
        {"polarbear", "minecraft:polar_bear"},
        {"llama", "minecraft:llama"},
        {"parrot", "minecraft:parrot"},
        {"vex", "minecraft:vex"},
        {"vindication_illager", "minecraft:vindication_illager"},
        {"vindicationillager", "minecraft:vindication_illager"},
        {"evocation_illager", "minecraft:evocation_illager"},
        {"evocationillager", "minecraft:evocation_illager"},
        {"evocation_fangs", "minecraft:evocation_fangs"},
        {"evocationfangs", "minecraft:evocation_fangs"},
        {"illusion_illager", "minecraft:illusion_illager"},
        {"illusionillager", "minecraft:illusion_illager"},
        {"villager", "Villager"},
        {"ender_crystal", "EnderCrystal"},
        {"endercrystal", "EnderCrystal"},
    };

    const std::string key = to_lower_ascii(strip_minecraft_prefix(pc_id));
    if (auto it = kMap.find(key); it != kMap.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::optional<std::string> map_tile_entity_id(const std::string& pc_id) {
    static const std::unordered_map<std::string, std::string> kMap = {
        {"furnace", "Furnace"},
        {"chest", "Chest"},
        {"trapped_chest", "Chest"},
        {"ender_chest", "EnderChest"},
        {"enderchest", "EnderChest"},
        {"jukebox", "RecordPlayer"},
        {"recordplayer", "RecordPlayer"},
        {"dispenser", "Trap"},
        {"trap", "Trap"},
        {"dropper", "Dropper"},
        {"sign", "Sign"},
        {"mob_spawner", "MobSpawner"},
        {"mobspawner", "MobSpawner"},
        {"noteblock", "Music"},
        {"note_block", "Music"},
        {"music", "Music"},
        {"piston", "Piston"},
        {"brewing_stand", "Cauldron"},
        {"cauldron", "Cauldron"},
        {"enchanting_table", "EnchantTable"},
        {"enchanttable", "EnchantTable"},
        {"end_portal", "Airportal"},
        {"airportal", "Airportal"},
        {"beacon", "Beacon"},
        {"skull", "Skull"},
        {"daylight_detector", "DLDetector"},
        {"dldetector", "DLDetector"},
        {"hopper", "Hopper"},
        {"comparator", "Comparator"},
        {"flower_pot", "FlowerPot"},
        {"flowerpot", "FlowerPot"},
        {"banner", "Banner"},
        {"end_gateway", "minecraft:end_gateway"},
        {"endgateway", "minecraft:end_gateway"},
        {"bed", "minecraft:bed"},
        {"shulker_box", "minecraft:shulker_box"},
        {"shulkerbox", "minecraft:shulker_box"},
    };

    const std::string key = to_lower_ascii(strip_minecraft_prefix(pc_id));
    if (auto it = kMap.find(key); it != kMap.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::optional<int16_t> map_item_id(const std::string& pc_item_id) {
    static const std::unordered_map<std::string, int16_t> kMap = {
        // Blocks (0..255)
        {"air", 0}, {"stone", 1}, {"grass", 2}, {"dirt", 3}, {"cobblestone", 4},
        {"planks", 5}, {"sapling", 6}, {"bedrock", 7}, {"flowing_water", 8}, {"water", 9},
        {"flowing_lava", 10}, {"lava", 11}, {"sand", 12}, {"gravel", 13},
        {"gold_ore", 14}, {"iron_ore", 15}, {"coal_ore", 16}, {"log", 17}, {"leaves", 18},
        {"sponge", 19}, {"glass", 20}, {"lapis_ore", 21}, {"lapis_block", 22},
        {"dispenser", 23}, {"sandstone", 24}, {"noteblock", 25}, {"golden_rail", 27},
        {"detector_rail", 28}, {"sticky_piston", 29}, {"web", 30}, {"tallgrass", 31},
        {"deadbush", 32}, {"piston", 33}, {"wool", 35}, {"yellow_flower", 37},
        {"red_flower", 38}, {"brown_mushroom", 39}, {"red_mushroom", 40}, {"gold_block", 41},
        {"iron_block", 42}, {"stone_slab", 44}, {"brick_block", 45}, {"tnt", 46},
        {"bookshelf", 47}, {"mossy_cobblestone", 48}, {"obsidian", 49}, {"torch", 50},
        {"mob_spawner", 52}, {"oak_stairs", 53}, {"chest", 54}, {"diamond_ore", 56},
        {"diamond_block", 57}, {"crafting_table", 58}, {"farmland", 60}, {"furnace", 61},
        {"ladder", 65}, {"rail", 66}, {"stone_stairs", 67}, {"lever", 69},
        {"stone_pressure_plate", 70}, {"wooden_pressure_plate", 72}, {"redstone_ore", 73},
        {"redstone_torch", 76}, {"stone_button", 77}, {"snow_layer", 78}, {"ice", 79},
        {"snow", 80}, {"cactus", 81}, {"clay", 82}, {"jukebox", 84}, {"fence", 85},
        {"pumpkin", 86}, {"netherrack", 87}, {"soul_sand", 88}, {"glowstone", 89},
        {"lit_pumpkin", 91}, {"stained_glass", 95}, {"trapdoor", 96}, {"monster_egg", 97},
        {"stonebrick", 98}, {"brown_mushroom_block", 99}, {"red_mushroom_block", 100},
        {"iron_bars", 101}, {"glass_pane", 102}, {"melon_block", 103}, {"vine", 106},
        {"fence_gate", 107}, {"brick_stairs", 108}, {"stone_brick_stairs", 109},
        {"mycelium", 110}, {"waterlily", 111}, {"nether_brick", 112},
        {"nether_brick_fence", 113}, {"nether_brick_stairs", 114}, {"enchanting_table", 116},
        {"end_portal_frame", 120}, {"end_stone", 121}, {"dragon_egg", 122},
        {"redstone_lamp", 123}, {"wooden_slab", 126}, {"sandstone_stairs", 128},
        {"emerald_ore", 129}, {"ender_chest", 130}, {"tripwire_hook", 131},
        {"emerald_block", 133}, {"spruce_stairs", 134}, {"birch_stairs", 135},
        {"jungle_stairs", 136}, {"beacon", 138},
        {"cobblestone_wall", 139}, {"wooden_button", 143}, {"anvil", 145},
        {"trapped_chest", 146}, {"light_weighted_pressure_plate", 147},
        {"heavy_weighted_pressure_plate", 148}, {"daylight_detector", 151},
        {"redstone_block", 152}, {"quartz_ore", 153}, {"hopper", 154}, {"quartz_block", 155},
        {"quartz_stairs", 156}, {"activator_rail", 157}, {"dropper", 158},
        {"stained_hardened_clay", 159}, {"stained_glass_pane", 160}, {"leaves2", 161},
        {"log2", 162}, {"acacia_stairs", 163}, {"dark_oak_stairs", 164}, {"slime", 165},
        {"barrier", 166}, {"iron_trapdoor", 167}, {"prismarine", 168}, {"sea_lantern", 169},
        {"hay_block", 170}, {"carpet", 171}, {"hardened_clay", 172}, {"coal_block", 173},
        {"packed_ice", 174}, {"double_plant", 175}, {"red_sandstone", 179},
        {"red_sandstone_stairs", 180}, {"stone_slab2", 182},
        {"spruce_fence_gate", 183}, {"birch_fence_gate", 184}, {"jungle_fence_gate", 185},
        {"dark_oak_fence_gate", 186}, {"acacia_fence_gate", 187},
        {"spruce_fence", 188}, {"birch_fence", 189}, {"jungle_fence", 190},
        {"dark_oak_fence", 191}, {"acacia_fence", 192}, {"end_rod", 198},
        {"chorus_plant", 199}, {"chorus_flower", 200}, {"purpur_block", 201},
        {"purpur_pillar", 202}, {"purpur_stairs", 203}, {"purpur_slab", 205},
        {"end_bricks", 206}, {"grass_path", 208}, {"magma", 213}, {"nether_wart_block", 214},
        {"red_nether_brick", 215}, {"bone_block", 216},
        {"observer", 218},
        {"white_shulker_box", 219}, {"orange_shulker_box", 220}, {"magenta_shulker_box", 221},
        {"light_blue_shulker_box", 222}, {"yellow_shulker_box", 223}, {"lime_shulker_box", 224},
        {"pink_shulker_box", 225}, {"gray_shulker_box", 226}, {"silver_shulker_box", 227},
        {"cyan_shulker_box", 228}, {"purple_shulker_box", 229}, {"blue_shulker_box", 230},
        {"brown_shulker_box", 231}, {"green_shulker_box", 232}, {"red_shulker_box", 233},
        {"black_shulker_box", 234},
        {"white_glazed_terracotta", 235}, {"orange_glazed_terracotta", 236},
        {"magenta_glazed_terracotta", 237}, {"light_blue_glazed_terracotta", 238},
        {"yellow_glazed_terracotta", 239}, {"lime_glazed_terracotta", 240},
        {"pink_glazed_terracotta", 241}, {"gray_glazed_terracotta", 242},
        {"silver_glazed_terracotta", 243}, {"cyan_glazed_terracotta", 244},
        {"purple_glazed_terracotta", 245}, {"blue_glazed_terracotta", 246},
        {"brown_glazed_terracotta", 247}, {"green_glazed_terracotta", 248},
        {"red_glazed_terracotta", 249}, {"black_glazed_terracotta", 250},
        {"concrete", 251}, {"concrete_powder", 252}, {"structure_block", 255},
        // Items (256+)
        {"iron_shovel", 256}, {"iron_pickaxe", 257}, {"iron_axe", 258},
        {"flint_and_steel", 259}, {"apple", 260}, {"bow", 261}, {"arrow", 262},
        {"coal", 263}, {"diamond", 264}, {"iron_ingot", 265}, {"gold_ingot", 266},
        {"iron_sword", 267}, {"wooden_sword", 268}, {"wooden_shovel", 269},
        {"wooden_pickaxe", 270}, {"wooden_axe", 271}, {"stone_sword", 272},
        {"stone_shovel", 273}, {"stone_pickaxe", 274}, {"stone_axe", 275},
        {"diamond_sword", 276}, {"diamond_shovel", 277}, {"diamond_pickaxe", 278},
        {"diamond_axe", 279}, {"stick", 280}, {"bowl", 281}, {"mushroom_stew", 282},
        {"golden_sword", 283}, {"golden_shovel", 284}, {"golden_pickaxe", 285},
        {"golden_axe", 286}, {"string", 287}, {"feather", 288}, {"gunpowder", 289},
        {"wooden_hoe", 290}, {"stone_hoe", 291}, {"iron_hoe", 292}, {"diamond_hoe", 293},
        {"golden_hoe", 294}, {"wheat_seeds", 295}, {"wheat", 296}, {"bread", 297},
        {"leather_helmet", 298}, {"leather_chestplate", 299}, {"leather_leggings", 300}, {"leather_boots", 301},
        {"chainmail_helmet", 302}, {"chainmail_chestplate", 303}, {"chainmail_leggings", 304}, {"chainmail_boots", 305},
        {"iron_helmet", 306}, {"iron_chestplate", 307}, {"iron_leggings", 308}, {"iron_boots", 309},
        {"diamond_helmet", 310}, {"diamond_chestplate", 311}, {"diamond_leggings", 312}, {"diamond_boots", 313},
        {"golden_helmet", 314}, {"golden_chestplate", 315}, {"golden_leggings", 316}, {"golden_boots", 317},
        {"flint", 318}, {"porkchop", 319}, {"cooked_porkchop", 320}, {"painting", 321},
        {"golden_apple", 322}, {"sign", 323}, {"wooden_door", 324}, {"bucket", 325},
        {"water_bucket", 326}, {"lava_bucket", 327}, {"minecart", 328}, {"saddle", 329},
        {"iron_door", 330}, {"redstone", 331}, {"snowball", 332}, {"boat", 333},
        {"leather", 334}, {"milk_bucket", 335}, {"brick", 336}, {"clay_ball", 337},
        {"reeds", 338}, {"paper", 339}, {"book", 340}, {"slime_ball", 341},
        {"chest_minecart", 342}, {"furnace_minecart", 343}, {"egg", 344},
        {"compass", 345}, {"fishing_rod", 346}, {"clock", 347},
        {"glowstone_dust", 348}, {"fish", 349}, {"cooked_fish", 350}, {"dye", 351},
        {"bone", 352}, {"sugar", 353}, {"cake", 354}, {"bed", 355},
        {"repeater", 356}, {"cookie", 357}, {"filled_map", 358}, {"shears", 359},
        {"melon", 360}, {"pumpkin_seeds", 361}, {"melon_seeds", 362},
        {"beef", 363}, {"cooked_beef", 364}, {"chicken", 365},
        {"cooked_chicken", 366}, {"rotten_flesh", 367}, {"ender_pearl", 368},
        {"blaze_rod", 369}, {"ghast_tear", 370}, {"gold_nugget", 371},
        {"nether_wart", 372}, {"potion", 373}, {"glass_bottle", 374},
        {"spider_eye", 375}, {"fermented_spider_eye", 376}, {"blaze_powder", 377},
        {"magma_cream", 378}, {"brewing_stand", 379}, {"cauldron", 380},
        {"ender_eye", 381}, {"speckled_melon", 382}, {"spawn_egg", 383},
        {"experience_bottle", 384}, {"fire_charge", 385}, {"writable_book", 386},
        {"written_book", 387}, {"emerald", 388}, {"item_frame", 389},
        {"flower_pot", 390}, {"carrot", 391}, {"potato", 392}, {"baked_potato", 393},
        {"poisonous_potato", 394}, {"map", 395}, {"golden_carrot", 396}, {"skull", 397},
        {"carrot_on_a_stick", 398}, {"nether_star", 399}, {"pumpkin_pie", 400},
        {"fireworks", 401}, {"firework_charge", 402}, {"enchanted_book", 403},
        {"comparator", 404}, {"netherbrick", 405}, {"quartz", 406},
        {"tnt_minecart", 407}, {"hopper_minecart", 408},
        {"prismarine_shard", 409}, {"prismarine_crystals", 410},
        {"rabbit", 411}, {"cooked_rabbit", 412}, {"rabbit_stew", 413},
        {"rabbit_foot", 414}, {"rabbit_hide", 415}, {"armor_stand", 416},
        {"iron_horse_armor", 417}, {"golden_horse_armor", 418}, {"diamond_horse_armor", 419},
        {"lead", 420}, {"name_tag", 421},
        {"mutton", 423}, {"cooked_mutton", 424}, {"banner", 425}, {"end_crystal", 426},
        {"spruce_door", 427}, {"birch_door", 428}, {"jungle_door", 429},
        {"acacia_door", 430}, {"dark_oak_door", 431}, {"chorus_fruit", 432},
        {"popped_chorus_fruit", 433}, {"beetroot", 434}, {"beetroot_seeds", 435},
        {"beetroot_soup", 436}, {"dragon_breath", 437}, {"splash_potion", 438},
        {"spectral_arrow", 439}, {"tipped_arrow", 440}, {"lingering_potion", 441},
        {"shield", 442}, {"elytra", 443},
        {"spruce_boat", 444}, {"birch_boat", 445}, {"jungle_boat", 446},
        {"acacia_boat", 447}, {"dark_oak_boat", 448},
        {"totem_of_undying", 449}, {"shulker_shell", 450}, {"iron_nugget", 452},
        {"record_13", 2256}, {"record_cat", 2257}, {"record_blocks", 2258},
        {"record_chirp", 2259}, {"record_far", 2260}, {"record_mall", 2261},
        {"record_mellohi", 2262}, {"record_stal", 2263}, {"record_strad", 2264},
        {"record_ward", 2265}, {"record_11", 2266}, {"record_wait", 2267},
    };

    const std::string key = to_lower_ascii(strip_minecraft_prefix(pc_item_id));
    if (auto it = kMap.find(key); it != kMap.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::vector<nbt::NbtCompound> convert_entities(
    const std::vector<nbt::NbtCompound>& entities,
    const EntityConvertOptions& /*options*/) {
    std::vector<nbt::NbtCompound> out;
    out.reserve(entities.size());
    for (const auto& src : entities) {
        auto id_it = src.find("id");
        if (id_it == src.end()) {
            continue;
        }
        const auto* id_str = id_it->second.as_string();
        if (!id_str || !map_entity_id(*id_str).has_value()) {
            continue;
        }
        nbt::NbtCompound copy = src;
        convert_single_entity(copy);
        out.push_back(std::move(copy));
    }
    return out;
}

std::vector<nbt::NbtCompound> convert_tile_entities(
    const std::vector<nbt::NbtCompound>& tile_entities,
    const EntityConvertOptions& options) {
    std::vector<nbt::NbtCompound> out;
    out.reserve(tile_entities.size());

    for (const auto& src : tile_entities) {
        auto id_it = src.find("id");
        if (id_it == src.end()) {
            continue;
        }
        const auto* id_str = id_it->second.as_string();
        if (!id_str) {
            continue;
        }
        const auto mapped_id = map_tile_entity_id(*id_str);
        if (!mapped_id) {
            continue;
        }

        if (options.classic_bounds_check && !options.is_the_end) {
            int32_t x = 0, z = 0;
            if (auto x_it = src.find("x"); x_it != src.end()) {
                if (auto v = x_it->second.as_int()) x = *v;
            }
            if (auto z_it = src.find("z"); z_it != src.end()) {
                if (auto v = z_it->second.as_int()) z = *v;
            }
            if (x > 431 || x < -432 || z > 431 || z < -432) {
                continue;
            }
        }

        nbt::NbtCompound te = src;
        te.insert_or_assign("id", nbt::NbtTag{*mapped_id});
        te.erase("keepPacked");

        if (*mapped_id == "Sign") {
            for (const char* line_key : {"Text1", "Text2", "Text3", "Text4"}) {
                if (auto t_it = te.find(line_key); t_it != te.end()) {
                    if (const auto* s = t_it->second.as_string()) {
                        te.insert_or_assign(line_key, nbt::NbtTag{extract_json_text_simple(*s)});
                    }
                }
            }
        } else if (*mapped_id == "MobSpawner") {
            if (auto sd_it = te.find("SpawnData"); sd_it != te.end()) {
                if (auto* sd = sd_it->second.as_compound()) {
                    if (auto eid = sd->find("id"); eid != sd->end()) {
                        if (const auto* s = eid->second.as_string()) {
                            sd->insert_or_assign("id", nbt::NbtTag{map_entity_id(*s).value_or("Pig")});
                        }
                    }
                }
            }
            if (!options.retain_spawner_settings) {
                te.insert_or_assign("Delay", nbt::NbtTag{int16_t{20}});
                te.insert_or_assign("MaxNearbyEntities", nbt::NbtTag{int16_t{6}});
                te.insert_or_assign("MaxSpawnDelay", nbt::NbtTag{int16_t{800}});
                te.insert_or_assign("MinSpawnDelay", nbt::NbtTag{int16_t{200}});
                te.insert_or_assign("RequiredPlayerRange", nbt::NbtTag{int16_t{16}});
                te.insert_or_assign("SpawnCount", nbt::NbtTag{int16_t{4}});
                te.insert_or_assign("SpawnRange", nbt::NbtTag{int16_t{4}});
            }
        }

        convert_item_list_tag(te, "Items");
        if (auto item_it = te.find("Item"); item_it != te.end()) {
            if (auto* item_comp = item_it->second.as_compound()) {
                (void)convert_item_compound(*item_comp);
            }
        }

        out.push_back(std::move(te));
    }

    return out;
}

} // namespace world_converter::legacy_console
