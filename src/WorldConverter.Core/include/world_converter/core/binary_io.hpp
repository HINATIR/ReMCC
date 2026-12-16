#pragma once

#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace world_converter::core {

/// Reads an unsigned 16-bit big-endian integer from a 2-byte span.
inline uint16_t read_u16_be(std::span<const uint8_t> data, size_t offset = 0) {
    if (offset + 2 > data.size()) {
        throw std::out_of_range("read_u16_be: insufficient bytes");
    }
    return static_cast<uint16_t>((static_cast<uint16_t>(data[offset]) << 8) |
                                 static_cast<uint16_t>(data[offset + 1]));
}

/// Reads a signed 16-bit big-endian integer from a 2-byte span.
inline int16_t read_i16_be(std::span<const uint8_t> data, size_t offset = 0) {
    return static_cast<int16_t>(read_u16_be(data, offset));
}

/// Reads an unsigned 24-bit big-endian integer from a 3-byte span.
inline uint32_t read_u24_be(std::span<const uint8_t> data, size_t offset = 0) {
    if (offset + 3 > data.size()) {
        throw std::out_of_range("read_u24_be: insufficient bytes");
    }
    return (static_cast<uint32_t>(data[offset]) << 16) |
           (static_cast<uint32_t>(data[offset + 1]) << 8) |
           static_cast<uint32_t>(data[offset + 2]);
}

/// Reads an unsigned 32-bit big-endian integer from a 4-byte span.
inline uint32_t read_u32_be(std::span<const uint8_t> data, size_t offset = 0) {
    if (offset + 4 > data.size()) {
        throw std::out_of_range("read_u32_be: insufficient bytes");
    }
    return (static_cast<uint32_t>(data[offset]) << 24) |
           (static_cast<uint32_t>(data[offset + 1]) << 16) |
           (static_cast<uint32_t>(data[offset + 2]) << 8) |
           static_cast<uint32_t>(data[offset + 3]);
}

/// Reads a signed 32-bit big-endian integer from a 4-byte span.
inline int32_t read_i32_be(std::span<const uint8_t> data, size_t offset = 0) {
    return static_cast<int32_t>(read_u32_be(data, offset));
}

/// Appends an unsigned 16-bit big-endian integer to a byte buffer.
inline void write_u16_be(std::vector<uint8_t>& out, uint16_t value) {
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(value & 0xFF));
}

/// Appends a signed 16-bit big-endian integer to a byte buffer.
inline void write_i16_be(std::vector<uint8_t>& out, int16_t value) {
    write_u16_be(out, static_cast<uint16_t>(value));
}

/// Appends an unsigned 24-bit big-endian integer to a byte buffer.
inline void write_u24_be(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(value & 0xFF));
}

/// Appends an unsigned 32-bit big-endian integer to a byte buffer.
inline void write_u32_be(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>((value >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(value & 0xFF));
}

/// Appends a signed 32-bit big-endian integer to a byte buffer.
inline void write_i32_be(std::vector<uint8_t>& out, int32_t value) {
    write_u32_be(out, static_cast<uint32_t>(value));
}

} // namespace world_converter::core
