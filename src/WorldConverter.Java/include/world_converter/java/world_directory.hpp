#pragma once

#include "world_converter/nbt/nbt.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace world_converter::java {

/// Maximum supported Java Edition DataVersion (1.12.2 = 1343).
inline constexpr int32_t kMaxSupportedJavaDataVersion = 1343;

/// Minecraft Java Edition dimension identifiers.
enum class Dimension {
    Overworld,
    Nether,
    TheEnd
};

/// Resolves standard Java Edition world files and region paths.
class JavaWorldDirectory {
public:
    explicit JavaWorldDirectory(std::filesystem::path root);

    /// Validates that the root directory and level.dat exist.
    [[nodiscard]] bool is_valid() const;

    /// Returns the path to level.dat.
    [[nodiscard]] std::filesystem::path level_dat_path() const;

    /// Reads and validates level.dat (GZip/Zlib/raw NBT); throws if Java 1.13+ (DataVersion > 1343).
    [[nodiscard]] nbt::NbtDocument read_and_validate_level_dat() const;

    /// Validates level.dat bytes; throws if Java 1.13+ (DataVersion > 1343).
    static nbt::NbtDocument parse_and_validate_level_dat(std::span<const uint8_t> raw_bytes);

    /// Resolves the region directory for a dimension, returning nullopt if absent.
    [[nodiscard]] std::optional<std::filesystem::path> dimension_region_dir(Dimension dim) const;

    /// Returns the path to r.<rx>.<rz>.mca in the given dimension, if the region directory exists.
    [[nodiscard]] std::optional<std::filesystem::path> region_file_path(Dimension dim, int rx, int rz) const;

    /// Lists the 4 origin-quadrant region coordinates (0,0), (-1,0), (0,-1), (-1,-1) that exist on disk.
    [[nodiscard]] std::vector<std::pair<int, int>> existing_origin_regions(Dimension dim) const;

private:
    std::filesystem::path root_;
};

} // namespace world_converter::java
