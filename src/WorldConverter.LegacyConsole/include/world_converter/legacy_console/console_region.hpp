#pragma once

#include "world_converter/java/world_directory.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace world_converter::legacy_console {

/// Returns the sorted list of chunk indices (0..1023) to convert for an origin quadrant.
std::vector<int> select_quadrant_chunks(java::Dimension dim, int rx, int rz, bool new_gen);

/// Builds a 4096-byte sector-aligned Console region (.mcr) binary from chunk payloads.
class ConsoleRegionWriter {
public:
    static constexpr size_t kSectorBytes = 4096;
    static constexpr size_t kChunkCount = 1024;

    /// Stores a compressed chunk payload at chunk index (0..1023).
    void set_chunk(int index, std::vector<uint8_t> payload);

    /// Serializes the complete region file (4096-byte header + padded chunk sectors).
    [[nodiscard]] std::vector<uint8_t> build() const;

private:
    std::array<std::vector<uint8_t>, kChunkCount> chunks_;
};

} // namespace world_converter::legacy_console
