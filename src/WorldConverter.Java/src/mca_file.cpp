#include "world_converter/java/mca_file.hpp"
#include "world_converter/core/binary_io.hpp"

#include <fstream>
#include <stdexcept>
#include <string>

namespace world_converter::java {

namespace {

int to_chunk_index(int local_x, int local_z) {
    if (local_x < 0 || local_x >= 32 || local_z < 0 || local_z >= 32) {
        throw std::out_of_range("McaFile: local chunk coordinates must be in 0..31");
    }
    return local_x + local_z * 32;
}

ChunkCompression parse_compression(uint8_t value) noexcept {
    switch (value) {
        case 1: return ChunkCompression::GZip;
        case 2: return ChunkCompression::Zlib;
        case 3: return ChunkCompression::Uncompressed;
        default: return ChunkCompression::Unknown;
    }
}

} // namespace

McaFile McaFile::open(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        throw std::runtime_error("McaFile::open: failed to open " + path.string());
    }
    return from_stream(ifs);
}

McaFile McaFile::from_stream(std::istream& stream) {
    stream.seekg(0, std::ios::end);
    const std::streamoff size = stream.tellg();
    if (size < static_cast<std::streamoff>(kSectorBytes)) {
        throw std::runtime_error("McaFile::from_stream: file smaller than 4096-byte header");
    }
    stream.seekg(0, std::ios::beg);

    McaFile mca;
    mca.data_.resize(static_cast<size_t>(size));
    if (!stream.read(reinterpret_cast<char*>(mca.data_.data()), size)) {
        throw std::runtime_error("McaFile::from_stream: failed to read region bytes");
    }

    for (size_t i = 0; i < kChunkCount; ++i) {
        const size_t entry_offset = i * 4;
        mca.locations_[i].sector_offset = core::read_u24_be(mca.data_, entry_offset);
        mca.locations_[i].sector_count = mca.data_[entry_offset + 3];
    }
    return mca;
}

const McaChunkLocation& McaFile::location(int index) const {
    if (index < 0 || index >= static_cast<int>(kChunkCount)) {
        throw std::out_of_range("McaFile::location: index must be in 0..1023");
    }
    return locations_[static_cast<size_t>(index)];
}

const McaChunkLocation& McaFile::location(int local_x, int local_z) const {
    return location(to_chunk_index(local_x, local_z));
}

std::optional<McaRawChunk> McaFile::read_raw_chunk(int index) const {
    const auto& loc = location(index);
    if (!loc.is_present()) {
        return std::nullopt;
    }

    const size_t byte_offset = static_cast<size_t>(loc.sector_offset) * kSectorBytes;
    if (byte_offset + 5 > data_.size()) {
        throw std::runtime_error("McaFile::read_raw_chunk: chunk header out of bounds");
    }

    const uint32_t length = core::read_u32_be(data_, byte_offset);
    if (length < 1) {
        throw std::runtime_error("McaFile::read_raw_chunk: invalid chunk length 0");
    }

    const size_t payload_size = static_cast<size_t>(length - 1);
    const size_t payload_offset = byte_offset + 5;
    if (payload_offset + payload_size > data_.size()) {
        throw std::runtime_error("McaFile::read_raw_chunk: chunk payload exceeds file size");
    }

    McaRawChunk chunk;
    chunk.index = index;
    chunk.local_x = index % 32;
    chunk.local_z = index / 32;
    chunk.compression = parse_compression(data_[byte_offset + 4]);
    chunk.compressed_payload.assign(
        data_.begin() + static_cast<std::ptrdiff_t>(payload_offset),
        data_.begin() + static_cast<std::ptrdiff_t>(payload_offset + payload_size));
    return chunk;
}

std::optional<McaRawChunk> McaFile::read_raw_chunk(int local_x, int local_z) const {
    return read_raw_chunk(to_chunk_index(local_x, local_z));
}

size_t McaFile::present_chunk_count() const noexcept {
    size_t count = 0;
    for (const auto& loc : locations_) {
        if (loc.is_present()) {
            ++count;
        }
    }
    return count;
}

} // namespace world_converter::java
