#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace world_converter::nbt {

enum class TagType : uint8_t {
    End = 0,
    Byte = 1,
    Short = 2,
    Int = 3,
    Long = 4,
    Float = 5,
    Double = 6,
    ByteArray = 7,
    String = 8,
    List = 9,
    Compound = 10,
    IntArray = 11,
    LongArray = 12
};

struct NbtTag;

using NbtByteArray = std::vector<uint8_t>;
using NbtIntArray = std::vector<int32_t>;
using NbtLongArray = std::vector<int64_t>;
using NbtCompound = std::map<std::string, NbtTag>;

struct NbtList {
    TagType element_type = TagType::End;
    std::vector<NbtTag> elements;
};

struct NbtTag {
    using Value = std::variant<
        std::monostate,
        int8_t,
        int16_t,
        int32_t,
        int64_t,
        float,
        double,
        NbtByteArray,
        std::string,
        NbtList,
        NbtCompound,
        NbtIntArray,
        NbtLongArray
    >;

    Value value;

    [[nodiscard]] TagType type() const noexcept;

    [[nodiscard]] const NbtCompound* as_compound() const noexcept {
        return std::get_if<NbtCompound>(&value);
    }
    [[nodiscard]] NbtCompound* as_compound() noexcept {
        return std::get_if<NbtCompound>(&value);
    }
    [[nodiscard]] const NbtList* as_list() const noexcept {
        return std::get_if<NbtList>(&value);
    }
    [[nodiscard]] NbtList* as_list() noexcept {
        return std::get_if<NbtList>(&value);
    }
    [[nodiscard]] const NbtByteArray* as_byte_array() const noexcept {
        return std::get_if<NbtByteArray>(&value);
    }
    [[nodiscard]] const NbtIntArray* as_int_array() const noexcept {
        return std::get_if<NbtIntArray>(&value);
    }
    [[nodiscard]] const std::string* as_string() const noexcept {
        return std::get_if<std::string>(&value);
    }
    [[nodiscard]] std::optional<int32_t> as_int() const noexcept {
        if (const auto* p = std::get_if<int32_t>(&value)) return *p;
        return std::nullopt;
    }
    [[nodiscard]] std::optional<int8_t> as_byte() const noexcept {
        if (const auto* p = std::get_if<int8_t>(&value)) return *p;
        return std::nullopt;
    }
    [[nodiscard]] std::optional<int16_t> as_short() const noexcept {
        if (const auto* p = std::get_if<int16_t>(&value)) return *p;
        return std::nullopt;
    }
    [[nodiscard]] std::optional<int64_t> as_long() const noexcept {
        if (const auto* p = std::get_if<int64_t>(&value)) return *p;
        return std::nullopt;
    }
};

struct NbtDocument {
    std::string root_name;
    NbtCompound root;
};

/// Parses a Big-Endian NBT stream from raw bytes.
NbtDocument read_nbt(std::span<const uint8_t> data);

/// Serializes an NbtDocument to Big-Endian NBT bytes.
std::vector<uint8_t> write_nbt(const NbtDocument& doc);

} // namespace world_converter::nbt
