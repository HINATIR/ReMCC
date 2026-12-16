#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace world_converter::save_format {

/// Single file entry inside the uncompressed Wii U save container.
struct WiiUFileEntry {
    std::string path;
    std::vector<uint8_t> data;
    std::array<uint8_t, 8> reserved{};
};

/// Builds and parses Wii U Legacy Console Edition save containers.
class WiiUSaveContainer {
public:
    static constexpr size_t kHeaderBytes = 12;
    static constexpr size_t kIndexRecordBytes = 144;

    std::array<uint8_t, 4> version_flags{0, 7, 0, 9};

    void add_file(std::string path, std::vector<uint8_t> data, std::array<uint8_t, 8> reserved = {});

    [[nodiscard]] const std::vector<WiiUFileEntry>& files() const noexcept { return files_; }

    /// Serializes the 12-byte header, concatenated file payloads, and 144-byte index table.
    [[nodiscard]] std::vector<uint8_t> build_uncompressed() const;

    /// Wraps an uncompressed container with the CompressWII 8-byte header + Zlib stream.
    [[nodiscard]] static std::vector<uint8_t> compress_wiiu(std::span<const uint8_t> uncompressed);

    /// Decompresses a CompressWII-wrapped Wii U save file.
    [[nodiscard]] static std::vector<uint8_t> decompress_wiiu(std::span<const uint8_t> compressed);

    /// Parses an uncompressed Wii U save container back into its entries.
    [[nodiscard]] static WiiUSaveContainer parse_uncompressed(std::span<const uint8_t> container);

private:
    std::vector<WiiUFileEntry> files_;
};

} // namespace world_converter::save_format
