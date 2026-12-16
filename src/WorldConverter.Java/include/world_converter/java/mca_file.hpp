#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <vector>

namespace world_converter::java {

/// Compression scheme byte stored in an MCA chunk header.
enum class ChunkCompression : uint8_t {
    GZip = 1,
    Zlib = 2,
    Uncompressed = 3,
    Unknown = 255
};

/// Single 4-byte entry from the 4096-byte MCA location table.
struct McaChunkLocation {
    uint32_t sector_offset = 0; // In 4096-byte sectors; 0 means missing.
    uint8_t sector_count = 0;   // In 4096-byte sectors.

    [[nodiscard]] constexpr bool is_present() const noexcept {
        return sector_offset != 0;
    }
};

/// Raw compressed chunk payload read from an MCA file.
struct McaRawChunk {
    int index = 0;   // 0..1023
    int local_x = 0; // 0..31
    int local_z = 0; // 0..31
    ChunkCompression compression = ChunkCompression::Unknown;
    std::vector<uint8_t> compressed_payload;
};

/// Reader for Minecraft Java Edition Anvil (.mca) region files.
class McaFile {
public:
    static constexpr size_t kSectorBytes = 4096;
    static constexpr size_t kChunkCount = 1024;

    /// Loads an .mca file from disk into memory-backed location & stream access.
    static McaFile open(const std::filesystem::path& path);

    /// Parses an .mca file from an input stream.
    static McaFile from_stream(std::istream& stream);

    /// Returns the location entry for chunk index (0..1023).
    [[nodiscard]] const McaChunkLocation& location(int index) const;

    /// Returns the location entry for region-local coordinates (0..31, 0..31).
    [[nodiscard]] const McaChunkLocation& location(int local_x, int local_z) const;

    /// Reads the raw compressed chunk payload for index (0..1023), or nullopt if missing.
    [[nodiscard]] std::optional<McaRawChunk> read_raw_chunk(int index) const;

    /// Reads the raw compressed chunk payload for (local_x, local_z), or nullopt if missing.
    [[nodiscard]] std::optional<McaRawChunk> read_raw_chunk(int local_x, int local_z) const;

    /// Returns the number of present chunks in the location table.
    [[nodiscard]] size_t present_chunk_count() const noexcept;

private:
    std::array<McaChunkLocation, kChunkCount> locations_{};
    std::vector<uint8_t> data_;
};

} // namespace world_converter::java
