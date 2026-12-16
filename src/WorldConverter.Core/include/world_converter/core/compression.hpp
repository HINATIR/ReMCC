#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace world_converter::core {

/// Computes RFC 1950 Adler-32 checksum.
uint32_t adler32(std::span<const uint8_t> data) noexcept;

/// Computes IEEE 802.3 CRC-32 checksum.
uint32_t crc32(std::span<const uint8_t> data) noexcept;

/// Decompresses a raw RFC 1951 DEFLATE stream.
std::vector<uint8_t> inflate_deflate(std::span<const uint8_t> compressed);

/// Decompresses an RFC 1950 Zlib stream (verifies header and Adler-32).
std::vector<uint8_t> decompress_zlib(std::span<const uint8_t> compressed);

/// Decompresses an RFC 1952 GZip stream (verifies header, CRC-32, and ISIZE).
std::vector<uint8_t> decompress_gzip(std::span<const uint8_t> compressed);

/// Compresses data into a valid RFC 1950 Zlib stream.
std::vector<uint8_t> compress_zlib(std::span<const uint8_t> uncompressed);

} // namespace world_converter::core
