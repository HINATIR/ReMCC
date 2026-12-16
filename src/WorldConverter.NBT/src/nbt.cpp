#include "world_converter/nbt/nbt.hpp"
#include "world_converter/core/binary_io.hpp"

#include <cstring>
#include <stdexcept>

namespace world_converter::nbt {

namespace {

class NbtReader {
public:
    explicit NbtReader(std::span<const uint8_t> data) : data_(data) {}

    uint8_t read_u8() {
        if (pos_ >= data_.size()) {
            throw std::runtime_error("read_nbt: unexpected EOF");
        }
        return data_[pos_++];
    }

    int8_t read_i8() { return static_cast<int8_t>(read_u8()); }

    int16_t read_i16() {
        const auto val = core::read_i16_be(data_, pos_);
        pos_ += 2;
        return val;
    }

    int32_t read_i32() {
        const auto val = core::read_i32_be(data_, pos_);
        pos_ += 4;
        return val;
    }

    int64_t read_i64() {
        if (pos_ + 8 > data_.size()) {
            throw std::runtime_error("read_nbt: unexpected EOF in i64");
        }
        uint64_t val = 0;
        for (int i = 0; i < 8; ++i) {
            val = (val << 8) | data_[pos_++];
        }
        return static_cast<int64_t>(val);
    }

    float read_f32() {
        const uint32_t raw = static_cast<uint32_t>(read_i32());
        float f = 0.0f;
        std::memcpy(&f, &raw, sizeof(f));
        return f;
    }

    double read_f64() {
        const uint64_t raw = static_cast<uint64_t>(read_i64());
        double d = 0.0;
        std::memcpy(&d, &raw, sizeof(d));
        return d;
    }

    std::string read_string() {
        const uint16_t len = static_cast<uint16_t>(read_i16());
        if (pos_ + len > data_.size()) {
            throw std::runtime_error("read_nbt: string exceeds buffer");
        }
        std::string s(reinterpret_cast<const char*>(data_.data() + pos_), len);
        pos_ += len;
        return s;
    }

    NbtTag read_payload(TagType type) {
        switch (type) {
            case TagType::End:
                return NbtTag{std::monostate{}};
            case TagType::Byte:
                return NbtTag{read_i8()};
            case TagType::Short:
                return NbtTag{read_i16()};
            case TagType::Int:
                return NbtTag{read_i32()};
            case TagType::Long:
                return NbtTag{read_i64()};
            case TagType::Float:
                return NbtTag{read_f32()};
            case TagType::Double:
                return NbtTag{read_f64()};
            case TagType::ByteArray: {
                const int32_t len = read_i32();
                if (len < 0 || pos_ + static_cast<size_t>(len) > data_.size()) {
                    throw std::runtime_error("read_nbt: invalid byte array length");
                }
                NbtByteArray arr(data_.begin() + static_cast<std::ptrdiff_t>(pos_),
                                 data_.begin() + static_cast<std::ptrdiff_t>(pos_ + static_cast<size_t>(len)));
                pos_ += static_cast<size_t>(len);
                return NbtTag{std::move(arr)};
            }
            case TagType::String:
                return NbtTag{read_string()};
            case TagType::List: {
                const auto elem_type = static_cast<TagType>(read_u8());
                const int32_t count = read_i32();
                if (count < 0) {
                    throw std::runtime_error("read_nbt: negative list count");
                }
                NbtList list;
                list.element_type = elem_type;
                list.elements.reserve(static_cast<size_t>(count));
                for (int32_t i = 0; i < count; ++i) {
                    list.elements.push_back(read_payload(elem_type));
                }
                return NbtTag{std::move(list)};
            }
            case TagType::Compound: {
                NbtCompound comp;
                while (true) {
                    const auto child_type = static_cast<TagType>(read_u8());
                    if (child_type == TagType::End) {
                        break;
                    }
                    std::string name = read_string();
                    NbtTag val = read_payload(child_type);
                    comp.insert_or_assign(std::move(name), std::move(val));
                }
                return NbtTag{std::move(comp)};
            }
            case TagType::IntArray: {
                const int32_t len = read_i32();
                if (len < 0 || pos_ + static_cast<size_t>(len) * 4 > data_.size()) {
                    throw std::runtime_error("read_nbt: invalid int array length");
                }
                NbtIntArray arr;
                arr.reserve(static_cast<size_t>(len));
                for (int32_t i = 0; i < len; ++i) {
                    arr.push_back(read_i32());
                }
                return NbtTag{std::move(arr)};
            }
            case TagType::LongArray: {
                const int32_t len = read_i32();
                if (len < 0 || pos_ + static_cast<size_t>(len) * 8 > data_.size()) {
                    throw std::runtime_error("read_nbt: invalid long array length");
                }
                NbtLongArray arr;
                arr.reserve(static_cast<size_t>(len));
                for (int32_t i = 0; i < len; ++i) {
                    arr.push_back(read_i64());
                }
                return NbtTag{std::move(arr)};
            }
        }
        throw std::runtime_error("read_nbt: unknown tag type");
    }

private:
    std::span<const uint8_t> data_;
    size_t pos_ = 0;
};

void write_i64_be(std::vector<uint8_t>& out, int64_t val) {
    const uint64_t u = static_cast<uint64_t>(val);
    for (int shift = 56; shift >= 0; shift -= 8) {
        out.push_back(static_cast<uint8_t>((u >> shift) & 0xFF));
    }
}

void write_string_be(std::vector<uint8_t>& out, const std::string& s) {
    if (s.size() > 65535) {
        throw std::runtime_error("write_nbt: string too long");
    }
    core::write_u16_be(out, static_cast<uint16_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

void write_payload(std::vector<uint8_t>& out, const NbtTag& tag) {
    switch (tag.type()) {
        case TagType::End:
            break;
        case TagType::Byte:
            out.push_back(static_cast<uint8_t>(std::get<int8_t>(tag.value)));
            break;
        case TagType::Short:
            core::write_i16_be(out, std::get<int16_t>(tag.value));
            break;
        case TagType::Int:
            core::write_i32_be(out, std::get<int32_t>(tag.value));
            break;
        case TagType::Long:
            write_i64_be(out, std::get<int64_t>(tag.value));
            break;
        case TagType::Float: {
            uint32_t raw = 0;
            const float f = std::get<float>(tag.value);
            std::memcpy(&raw, &f, sizeof(raw));
            core::write_u32_be(out, raw);
            break;
        }
        case TagType::Double: {
            uint64_t raw = 0;
            const double d = std::get<double>(tag.value);
            std::memcpy(&raw, &d, sizeof(raw));
            write_i64_be(out, static_cast<int64_t>(raw));
            break;
        }
        case TagType::ByteArray: {
            const auto& arr = std::get<NbtByteArray>(tag.value);
            core::write_i32_be(out, static_cast<int32_t>(arr.size()));
            out.insert(out.end(), arr.begin(), arr.end());
            break;
        }
        case TagType::String:
            write_string_be(out, std::get<std::string>(tag.value));
            break;
        case TagType::List: {
            const auto& list = std::get<NbtList>(tag.value);
            const TagType elem_type = list.elements.empty() ? list.element_type : list.elements.front().type();
            out.push_back(static_cast<uint8_t>(elem_type));
            core::write_i32_be(out, static_cast<int32_t>(list.elements.size()));
            for (const auto& elem : list.elements) {
                write_payload(out, elem);
            }
            break;
        }
        case TagType::Compound: {
            const auto& comp = std::get<NbtCompound>(tag.value);
            for (const auto& [name, child] : comp) {
                out.push_back(static_cast<uint8_t>(child.type()));
                write_string_be(out, name);
                write_payload(out, child);
            }
            out.push_back(static_cast<uint8_t>(TagType::End));
            break;
        }
        case TagType::IntArray: {
            const auto& arr = std::get<NbtIntArray>(tag.value);
            core::write_i32_be(out, static_cast<int32_t>(arr.size()));
            for (int32_t v : arr) {
                core::write_i32_be(out, v);
            }
            break;
        }
        case TagType::LongArray: {
            const auto& arr = std::get<NbtLongArray>(tag.value);
            core::write_i32_be(out, static_cast<int32_t>(arr.size()));
            for (int64_t v : arr) {
                write_i64_be(out, v);
            }
            break;
        }
    }
}

} // namespace

TagType NbtTag::type() const noexcept {
    return static_cast<TagType>(value.index());
}

NbtDocument read_nbt(std::span<const uint8_t> data) {
    NbtReader reader(data);
    const auto root_type = static_cast<TagType>(reader.read_u8());
    if (root_type != TagType::Compound) {
        throw std::runtime_error("read_nbt: root tag must be TAG_Compound");
    }
    NbtDocument doc;
    doc.root_name = reader.read_string();
    NbtTag root_tag = reader.read_payload(TagType::Compound);
    doc.root = std::move(std::get<NbtCompound>(root_tag.value));
    return doc;
}

std::vector<uint8_t> write_nbt(const NbtDocument& doc) {
    std::vector<uint8_t> out;
    out.push_back(static_cast<uint8_t>(TagType::Compound));
    write_string_be(out, doc.root_name);
    write_payload(out, NbtTag{doc.root});
    return out;
}

} // namespace world_converter::nbt
