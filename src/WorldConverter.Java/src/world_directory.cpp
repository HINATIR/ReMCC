#include "world_converter/java/world_directory.hpp"
#include "world_converter/core/compression.hpp"

#include <array>
#include <fstream>
#include <stdexcept>
#include <string>

namespace world_converter::java {

namespace {

bool has_mca_files(const std::filesystem::path& dir) {
    if (!std::filesystem::exists(dir) || !std::filesystem::is_directory(dir)) {
        return false;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".mca") {
            return true;
        }
    }
    return false;
}

} // namespace

JavaWorldDirectory::JavaWorldDirectory(std::filesystem::path root)
    : root_(std::move(root)) {}

bool JavaWorldDirectory::is_valid() const {
    return std::filesystem::is_directory(root_) &&
           std::filesystem::is_regular_file(level_dat_path());
}

std::filesystem::path JavaWorldDirectory::level_dat_path() const {
    return root_ / "level.dat";
}

nbt::NbtDocument JavaWorldDirectory::read_and_validate_level_dat() const {
    const auto path = level_dat_path();
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        throw std::runtime_error("JavaWorldDirectory: failed to open " + path.string());
    }
    ifs.seekg(0, std::ios::end);
    const std::streamoff size = ifs.tellg();
    if (size <= 0) {
        throw std::runtime_error("JavaWorldDirectory: level.dat is empty");
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!ifs.read(reinterpret_cast<char*>(bytes.data()), size)) {
        throw std::runtime_error("JavaWorldDirectory: failed to read level.dat");
    }
    return parse_and_validate_level_dat(bytes);
}

nbt::NbtDocument JavaWorldDirectory::parse_and_validate_level_dat(std::span<const uint8_t> raw_bytes) {
    std::vector<uint8_t> nbt_bytes;
    if (raw_bytes.size() >= 2 && raw_bytes[0] == 0x1F && raw_bytes[1] == 0x8B) {
        nbt_bytes = core::decompress_gzip(raw_bytes);
    } else if (raw_bytes.size() >= 2 && (raw_bytes[0] & 0x0F) == 8 &&
               (((static_cast<uint16_t>(raw_bytes[0]) << 8) | raw_bytes[1]) % 31 == 0)) {
        nbt_bytes = core::decompress_zlib(raw_bytes);
    } else {
        nbt_bytes.assign(raw_bytes.begin(), raw_bytes.end());
    }

    nbt::NbtDocument doc = nbt::read_nbt(nbt_bytes);
    auto data_it = doc.root.find("Data");
    if (data_it != doc.root.end()) {
        if (const auto* data = data_it->second.as_compound()) {
            if (auto ver_it = data->find("Version"); ver_it != data->end()) {
                if (const auto* ver = ver_it->second.as_compound()) {
                    if (auto id_it = ver->find("Id"); id_it != ver->end()) {
                        if (auto id = id_it->second.as_int()) {
                            if (*id > kMaxSupportedJavaDataVersion) {
                                throw std::runtime_error(
                                    "Unsupported Java Edition world version: DataVersion " +
                                    std::to_string(*id) + " (1.13+ is not supported; max is 1.12.2 / 1343)");
                            }
                        }
                    }
                }
            }
        }
    }
    return doc;
}

std::optional<std::filesystem::path> JavaWorldDirectory::dimension_region_dir(Dimension dim) const {
    if (dim == Dimension::Overworld) {
        auto dir = root_ / "region";
        if (std::filesystem::is_directory(dir)) {
            return dir;
        }
        return std::nullopt;
    }

    const char* dim_folder = (dim == Dimension::Nether) ? "DIM-1" : "DIM1";
    auto base = root_ / dim_folder;
    if (!std::filesystem::is_directory(base)) {
        return std::nullopt;
    }

    auto nested = base / "region";
    if (std::filesystem::is_directory(nested)) {
        return nested;
    }
    if (has_mca_files(base)) {
        return base;
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> JavaWorldDirectory::region_file_path(Dimension dim, int rx, int rz) const {
    auto dir = dimension_region_dir(dim);
    if (!dir) {
        return std::nullopt;
    }
    auto path = *dir / ("r." + std::to_string(rx) + "." + std::to_string(rz) + ".mca");
    if (std::filesystem::is_regular_file(path)) {
        return path;
    }
    return std::nullopt;
}

std::vector<std::pair<int, int>> JavaWorldDirectory::existing_origin_regions(Dimension dim) const {
    static constexpr std::array<std::pair<int, int>, 4> kOriginQuadrants = {{
        {0, 0},
        {-1, 0},
        {0, -1},
        {-1, -1},
    }};

    std::vector<std::pair<int, int>> result;
    for (const auto& [rx, rz] : kOriginQuadrants) {
        if (region_file_path(dim, rx, rz).has_value()) {
            result.emplace_back(rx, rz);
        }
    }
    return result;
}

} // namespace world_converter::java
