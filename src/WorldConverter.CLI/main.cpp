#include <algorithm>
#include <array>
#include <atomic>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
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

struct CliOptions {
    std::filesystem::path java_dir;
    std::filesystem::path out_path;
    std::filesystem::path template_path;
    bool convert_entities = true;
    bool convert_tile_entities = true;
    bool new_gen = false;
    world_converter::block_mapping::BlockMapperOptions mapper_opts;
};

void parse_id_and_data(const std::string& spec, uint8_t& out_id, uint8_t& out_data) {
    const auto colon = spec.find(':');
    if (colon == std::string::npos) {
        out_id = static_cast<uint8_t>(std::stoi(spec));
        out_data = 0;
    } else {
        out_id = static_cast<uint8_t>(std::stoi(spec.substr(0, colon)));
        out_data = static_cast<uint8_t>(std::stoi(spec.substr(colon + 1)));
    }
}

world_converter::block_mapping::BlockChangeRule parse_block_change(const std::string& spec) {
    // Format: from_id[@from_data]:to_id[:to_data]
    std::vector<std::string> parts;
    std::stringstream ss(spec);
    std::string item;
    while (std::getline(ss, item, ':')) {
        parts.push_back(item);
    }
    if (parts.size() < 2 || parts.size() > 3) {
        throw std::runtime_error("Invalid --replace-block format (expected from[@data]:to[:data]): " + spec);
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

CliOptions parse_args(int argc, char* argv[]) {
    CliOptions opts;
    std::vector<std::string> positional;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto next_val = [&](const char* flag) -> std::string {
            if (i + 1 >= argc) {
                throw std::runtime_error(std::string("Missing value for ") + flag);
            }
            return argv[++i];
        };

        if (arg == "--no-entities") {
            opts.convert_entities = false;
        } else if (arg == "--no-tile-entities") {
            opts.convert_tile_entities = false;
        } else if (arg == "--new-gen") {
            opts.new_gen = true;
        } else if (arg == "--template") {
            opts.template_path = next_val("--template");
        } else if (arg == "--replace-biome") {
            opts.mapper_opts.replace_biomes = true;
            opts.mapper_opts.biome_changes.push_back(
                world_converter::block_mapping::BiomeChangeRule{
                    1000, static_cast<uint8_t>(std::stoi(next_val("--replace-biome")))});
        } else if (arg == "--replace-block") {
            opts.mapper_opts.replace_blocks = true;
            opts.mapper_opts.block_changes.push_back(parse_block_change(next_val("--replace-block")));
        } else if (arg == "--command-blocks") {
            uint8_t id = 0, data = 0;
            parse_id_and_data(next_val("--command-blocks"), id, data);
            opts.mapper_opts.set_command_blocks_replacement(id, data);
        } else if (arg == "--structure-void") {
            uint8_t id = 0, data = 0;
            parse_id_and_data(next_val("--structure-void"), id, data);
            opts.mapper_opts.set_unimplemented_replacement(217, id, data);
        } else if (arg == "--structure-block") {
            uint8_t id = 0, data = 0;
            parse_id_and_data(next_val("--structure-block"), id, data);
            opts.mapper_opts.set_unimplemented_replacement(255, id, data);
        } else if (arg == "--help" || arg == "-h") {
            std::cout
                << "Usage: remcc_cli <java_world_dir> <output_wiiu_save> [template_wiiu_save] [options]\n"
                << "Options:\n"
                << "  --template <path>             Optional Wii U template save file\n"
                << "  --no-entities                 Do not convert Entities\n"
                << "  --no-tile-entities            Do not convert TileEntities\n"
                << "  --replace-biome <id>          Replace all biomes with biome ID\n"
                << "  --replace-block <from:to[:d]> Add block replacement rule (repeatable)\n"
                << "  --command-blocks <id[:data]>  Replace Command Blocks (137,210,211)\n"
                << "  --structure-void <id[:data]>  Replace Structure Void (217)\n"
                << "  --structure-block <id[:data]> Replace Structure Block (255)\n"
                << "  --new-gen                     Use NewGen quadrant chunk sizes\n";
            std::exit(0);
        } else if (!arg.empty() && arg[0] == '-') {
            throw std::runtime_error("Unknown option: " + arg);
        } else {
            positional.push_back(arg);
        }
    }

    if (positional.size() < 2) {
        throw std::runtime_error(
            "Expected <java_world_dir> and <output_wiiu_save> (run with --help for usage)");
    }
    opts.java_dir = positional[0];
    opts.out_path = positional[1];
    if (positional.size() >= 3 && opts.template_path.empty()) {
        opts.template_path = positional[2];
    }
    return opts;
}

std::vector<uint8_t> read_file_bytes(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        throw std::runtime_error("Failed to open input file: " + path.string());
    }
    ifs.seekg(0, std::ios::end);
    const auto sz = static_cast<size_t>(ifs.tellg());
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> data(sz);
    if (sz > 0 && !ifs.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(sz))) {
        throw std::runtime_error("Failed to read file: " + path.string());
    }
    return data;
}

void write_file_bytes(const std::filesystem::path& path, std::span<const uint8_t> data) {
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        throw std::runtime_error("Failed to open output file: " + path.string());
    }
    if (!data.empty()) {
        ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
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

int32_t clamp_spawn_xz(int32_t v) {
    return (v > 431 || v < -432) ? 0 : v;
}

void update_level_dat(world_converter::nbt::NbtCompound& dst_data,
                      const world_converter::nbt::NbtCompound& src_data,
                      const std::string& fallback_name) {
    for (const char* key : {"RandomSeed", "Time", "DayTime", "GameType",
                            "raining", "rainTime", "thundering", "thunderTime"}) {
        if (auto it = src_data.find(key); it != src_data.end()) {
            dst_data.insert_or_assign(key, it->second);
        }
    }

    std::string level_name = fallback_name;
    if (auto it = src_data.find("LevelName"); it != src_data.end()) {
        if (const auto* s = it->second.as_string(); s && !s->empty()) {
            level_name = *s;
        }
    }
    dst_data.insert_or_assign("LevelName", world_converter::nbt::NbtTag{level_name});

    int32_t sx = 0, sy = 64, sz = 0;
    if (auto it = src_data.find("SpawnX"); it != src_data.end()) {
        if (auto v = it->second.as_int()) sx = clamp_spawn_xz(*v);
    }
    if (auto it = src_data.find("SpawnY"); it != src_data.end()) {
        if (auto v = it->second.as_int()) sy = *v;
    }
    if (auto it = src_data.find("SpawnZ"); it != src_data.end()) {
        if (auto v = it->second.as_int()) sz = clamp_spawn_xz(*v);
    }
    dst_data.insert_or_assign("SpawnX", world_converter::nbt::NbtTag{sx});
    dst_data.insert_or_assign("SpawnY", world_converter::nbt::NbtTag{sy});
    dst_data.insert_or_assign("SpawnZ", world_converter::nbt::NbtTag{sz});
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        const CliOptions opts = parse_args(argc, argv);

        world_converter::java::JavaWorldDirectory world(opts.java_dir);
        if (!world.is_valid()) {
            std::cerr << "Error: Invalid Java world directory (missing level.dat): " << opts.java_dir << "\n";
            return 1;
        }

        const auto java_level_doc = world.read_and_validate_level_dat();
        const auto* java_data = java_level_doc.root.at("Data").as_compound();
        if (!java_data) {
            throw std::runtime_error("Java level.dat missing Data compound");
        }

        world_converter::save_format::WiiUSaveContainer out_container;
        out_container.version_flags = {0, 10, 0, 10};

        std::optional<world_converter::nbt::NbtDocument> tpl_level_doc;

        std::vector<world_converter::save_format::WiiUFileEntry> template_aux_files;
        if (!opts.template_path.empty()) {
            const auto tpl_raw = read_file_bytes(opts.template_path);
            const auto tpl_uncomp = world_converter::save_format::WiiUSaveContainer::decompress_wiiu(tpl_raw);
            const auto tpl = world_converter::save_format::WiiUSaveContainer::parse_uncompressed(tpl_uncomp);
            out_container.version_flags = tpl.version_flags;

            for (const auto& entry : tpl.files()) {
                if (entry.path == "level.dat") {
                    tpl_level_doc = world_converter::nbt::read_nbt(entry.data);
                } else if (!entry.path.ends_with(".mcr") &&
                           !entry.path.starts_with("players/") &&
                           !entry.path.starts_with("players\\")) {
                    template_aux_files.push_back(entry);
                }
            }
        }

        world_converter::legacy_console::LevelDatConvertOptions level_opts;
        level_opts.fallback_world_name = opts.java_dir.filename().string();
        level_opts.new_gen = opts.new_gen;
        level_opts.size_on_disk = 0;

        auto out_level_doc = world_converter::legacy_console::convert_level_dat(
            java_level_doc, level_opts, tpl_level_doc);
        auto out_level_bytes = world_converter::nbt::write_nbt(out_level_doc);

        const auto mapper = world_converter::block_mapping::BlockMapper::create_default_legacy(opts.mapper_opts);

        size_t converted_chunks = 0;
        size_t missing_chunks = 0;

        for (const auto dim : {world_converter::java::Dimension::Overworld,
                               world_converter::java::Dimension::Nether,
                               world_converter::java::Dimension::TheEnd}) {
            const auto regions = world.existing_origin_regions(dim);
            for (const auto& [rx, rz] : regions) {
                const auto mca_path = world.region_file_path(dim, rx, rz);
                if (!mca_path) continue;

                const auto mca = world_converter::java::McaFile::open(*mca_path);
                const auto indices = world_converter::legacy_console::select_quadrant_chunks(dim, rx, rz, opts.new_gen);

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
                            if (i >= indices.size()) {
                                break;
                            }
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
                                opts.convert_entities,
                                opts.convert_tile_entities);
                            payloads[i] = world_converter::legacy_console::build_wiiu_chunk_payload(tu17);
                            region_converted.fetch_add(1, std::memory_order_relaxed);
                        }
                    } catch (...) {
                        std::lock_guard<std::mutex> lock(error_mutex);
                        if (!worker_error) {
                            worker_error = std::current_exception();
                        }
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
                converted_chunks += region_converted.load(std::memory_order_relaxed);
                missing_chunks += region_missing.load(std::memory_order_relaxed);

                out_container.add_file(wiiu_region_entry_name(dim, rx, rz), writer.build());
            }
        }

        out_container.add_file("level.dat", out_level_bytes);
        for (auto& aux : template_aux_files) {
            out_container.add_file(std::move(aux.path), std::move(aux.data), aux.reserved);
        }

        // First pass computes exact uncompressed container size; patch SizeOnDisk (fixed 8-byte TAG_Long) and rebuild.
        const auto pre_uncompressed = out_container.build_uncompressed();
        level_opts.size_on_disk = static_cast<int64_t>(pre_uncompressed.size());
        out_level_doc = world_converter::legacy_console::convert_level_dat(
            java_level_doc, level_opts, tpl_level_doc);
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

        const auto uncompressed = final_container.build_uncompressed();
        const auto compressed = world_converter::save_format::WiiUSaveContainer::compress_wiiu(uncompressed);
        write_file_bytes(opts.out_path, compressed);

        // Generate paired <out_path>.ext file
        world_converter::save_format::WiiUExtMetadata ext_meta;
        if (const auto* out_data = out_level_doc.root.at("Data").as_compound()) {
            if (auto it = out_data->find("LevelName"); it != out_data->end()) {
                if (const auto* s = it->second.as_string()) ext_meta.save_title = *s;
            }
            if (auto it = out_data->find("RandomSeed"); it != out_data->end()) {
                if (const auto v = it->second.as_long()) ext_meta.seed = *v;
            }
        }
        if (ext_meta.save_title.empty()) {
            ext_meta.save_title = opts.java_dir.filename().string();
        }
        world_converter::save_format::WiiUHostOptions host_opts;
        if (const auto* out_data = out_level_doc.root.at("Data").as_compound()) {
            if (auto it = out_data->find("Difficulty"); it != out_data->end()) {
                if (const auto v = it->second.as_byte()) host_opts.difficulty = static_cast<uint8_t>(*v & 0x3);
            }
            if (auto it = out_data->find("GameType"); it != out_data->end()) {
                if (const auto v = it->second.as_int()) host_opts.game_type = static_cast<uint8_t>(*v & 0x3);
            }
            if (auto it = out_data->find("hasBeenInCreative"); it != out_data->end()) {
                if (const auto v = it->second.as_byte()) host_opts.has_been_in_creative = (*v != 0);
            }
            if (auto it = out_data->find("MapFeatures"); it != out_data->end()) {
                if (const auto v = it->second.as_byte()) host_opts.structures = (*v != 0);
            }
            if (auto it = out_data->find("generatorName"); it != out_data->end()) {
                if (const auto* s = it->second.as_string()) host_opts.flat_world = (*s == "flat");
            }
        }
        host_opts.world_size = opts.new_gen ? 3 : 1;
        ext_meta.host_options = host_opts.to_bitmask();

        std::vector<uint8_t> icon_png;
        const auto icon_path = opts.java_dir / "icon.png";
        if (std::filesystem::is_regular_file(icon_path)) {
            icon_png = read_file_bytes(icon_path);
        }
        const auto ext_bytes = world_converter::save_format::build_wiiu_ext_file(ext_meta, icon_png);
        auto ext_path = opts.out_path;
        ext_path += ".ext";
        write_file_bytes(ext_path, ext_bytes);

        std::cout << "Conversion complete!\n"
                  << "  Output:            " << opts.out_path << "\n"
                  << "  Output (.ext):     " << ext_path << "\n"
                  << "  Converted chunks:  " << converted_chunks << "\n"
                  << "  Missing chunks:    " << missing_chunks << "\n"
                  << "  Container files:   " << out_container.files().size() << "\n"
                  << "  Uncompressed size: " << uncompressed.size() << " bytes\n"
                  << "  Compressed size:   " << compressed.size() << " bytes\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Conversion failed: " << ex.what() << "\n";
        return 1;
    }
}
