#include "world_converter/save_format/wiiu_save.hpp"
#include "world_converter/core/binary_io.hpp"
#include "world_converter/core/compression.hpp"

#include <algorithm>
#include <stdexcept>

namespace world_converter::save_format {

namespace {

void encode_entry_path(const std::string& path, std::span<uint8_t> dst128) {
    std::fill(dst128.begin(), dst128.end(), 0);
    // Real Wii U saves store paths in 16-bit Big-Endian (UTF-16BE) code units.
    size_t out_pos = 0;
    for (unsigned char ch : path) {
        if (out_pos + 2 > 126) {
            break;
        }
        dst128[out_pos++] = 0;
        dst128[out_pos++] = ch;
    }
}

std::string decode_entry_path(std::span<const uint8_t> src128) {
    std::string out;
    int zero_run = 0;
    for (size_t i = 0; i < 128; ++i) {
        if (src128[i] != 0) {
            out.push_back(static_cast<char>(src128[i]));
            zero_run = 0;
        } else {
            ++zero_run;
        }
        if (zero_run > 1) {
            break;
        }
    }
    return out;
}

} // namespace

void WiiUSaveContainer::add_file(std::string path, std::vector<uint8_t> data, std::array<uint8_t, 8> reserved) {
    files_.push_back(WiiUFileEntry{std::move(path), std::move(data), reserved});
}

std::vector<uint8_t> WiiUSaveContainer::build_uncompressed() const {
    std::vector<uint8_t> out(kHeaderBytes, 0);

    struct RecordMeta {
        uint32_t offset = 0;
        uint32_t length = 0;
    };
    std::vector<RecordMeta> metas;
    metas.reserve(files_.size());

    for (const auto& entry : files_) {
        const uint32_t offset = static_cast<uint32_t>(out.size());
        const uint32_t length = static_cast<uint32_t>(entry.data.size());
        out.insert(out.end(), entry.data.begin(), entry.data.end());
        metas.push_back(RecordMeta{offset, length});
    }

    const uint32_t index_offset = static_cast<uint32_t>(out.size());
    for (size_t i = 0; i < files_.size(); ++i) {
        std::array<uint8_t, kIndexRecordBytes> rec{};
        encode_entry_path(files_[i].path, std::span<uint8_t>(rec.data(), 128));

        std::vector<uint8_t> tmp;
        core::write_u32_be(tmp, metas[i].length);
        core::write_u32_be(tmp, metas[i].offset);
        std::copy(tmp.begin(), tmp.end(), rec.begin() + 128);
        std::copy(files_[i].reserved.begin(), files_[i].reserved.end(), rec.begin() + 136);

        out.insert(out.end(), rec.begin(), rec.end());
    }

    // Patch 12-byte header: IndexOffset (BE), FileCount (BE), version_flags[4].
    std::vector<uint8_t> hdr;
    core::write_u32_be(hdr, index_offset);
    core::write_u32_be(hdr, static_cast<uint32_t>(files_.size()));
    std::copy(hdr.begin(), hdr.end(), out.begin());
    std::copy(version_flags.begin(), version_flags.end(), out.begin() + 8);

    return out;
}

std::vector<uint8_t> WiiUSaveContainer::compress_wiiu(std::span<const uint8_t> uncompressed) {
    const std::vector<uint8_t> zlib = core::compress_zlib(uncompressed);
    std::vector<uint8_t> out;
    out.reserve(8 + zlib.size());
    core::write_i32_be(out, 0);
    core::write_i32_be(out, static_cast<int32_t>(uncompressed.size()));
    out.insert(out.end(), zlib.begin(), zlib.end());
    return out;
}

std::vector<uint8_t> WiiUSaveContainer::decompress_wiiu(std::span<const uint8_t> compressed) {
    if (compressed.size() < 8) {
        throw std::runtime_error("WiiUSaveContainer::decompress_wiiu: input too short");
    }
    const int32_t expected_len = core::read_i32_be(compressed, 4);
    std::vector<uint8_t> out = core::decompress_zlib(compressed.subspan(8));
    if (expected_len >= 0 && out.size() != static_cast<size_t>(expected_len)) {
        throw std::runtime_error("WiiUSaveContainer::decompress_wiiu: uncompressed size mismatch");
    }
    return out;
}

WiiUSaveContainer WiiUSaveContainer::parse_uncompressed(std::span<const uint8_t> container) {
    if (container.size() < kHeaderBytes) {
        throw std::runtime_error("WiiUSaveContainer::parse_uncompressed: header too short");
    }
    const uint32_t index_offset = core::read_u32_be(container, 0);
    const uint32_t file_count = core::read_u32_be(container, 4);

    WiiUSaveContainer result;
    std::copy_n(container.begin() + 8, 4, result.version_flags.begin());

    if (index_offset > container.size()) {
        throw std::runtime_error("WiiUSaveContainer::parse_uncompressed: index_offset out of bounds");
    }
    const size_t table_bytes = container.size() - index_offset;
    const size_t entry_count = table_bytes / kIndexRecordBytes;
    if (entry_count < file_count) {
        throw std::runtime_error("WiiUSaveContainer::parse_uncompressed: truncated index table");
    }

    for (uint32_t i = 0; i < file_count; ++i) {
        const size_t rec_off = static_cast<size_t>(index_offset) + static_cast<size_t>(i) * kIndexRecordBytes;
        const auto rec = container.subspan(rec_off, kIndexRecordBytes);

        std::string path = decode_entry_path(rec.subspan(0, 128));
        const uint32_t length = core::read_u32_be(rec, 128);
        const uint32_t offset = core::read_u32_be(rec, 132);
        if (static_cast<size_t>(offset) + static_cast<size_t>(length) > index_offset) {
            throw std::runtime_error("WiiUSaveContainer::parse_uncompressed: file payload out of bounds");
        }

        std::vector<uint8_t> data(
            container.begin() + static_cast<std::ptrdiff_t>(offset),
            container.begin() + static_cast<std::ptrdiff_t>(offset + length));
        std::array<uint8_t, 8> reserved{};
        std::copy_n(rec.begin() + 136, 8, reserved.begin());

        result.add_file(std::move(path), std::move(data), reserved);
    }

    return result;
}

} // namespace world_converter::save_format
