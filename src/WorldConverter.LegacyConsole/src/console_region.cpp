#include "world_converter/legacy_console/console_region.hpp"

#include <algorithm>
#include <ctime>
#include <stdexcept>

namespace world_converter::legacy_console {

namespace {

std::vector<int> quadrant_top_left(int size) {
    std::vector<int> list;
    list.reserve(static_cast<size_t>(size * size));
    for (int i = 0; i < size; ++i) {
        int num = i * 32;
        for (int j = 0; j < size; ++j) {
            list.push_back(num++);
        }
    }
    std::sort(list.begin(), list.end());
    return list;
}

std::vector<int> quadrant_bottom_left(int size) {
    std::vector<int> list;
    list.reserve(static_cast<size_t>(size * size));
    for (int i = 0; i < size; ++i) {
        int num = 992 - i * 32;
        for (int j = 0; j < size; ++j) {
            list.push_back(num++);
        }
    }
    std::sort(list.begin(), list.end());
    return list;
}

std::vector<int> quadrant_top_right(int size) {
    std::vector<int> list;
    list.reserve(static_cast<size_t>(size * size));
    for (int i = 0; i < size; ++i) {
        int num = 31 + i * 32;
        for (int j = 0; j < size; ++j) {
            list.push_back(num--);
        }
    }
    std::sort(list.begin(), list.end());
    return list;
}

std::vector<int> quadrant_bottom_right(int size) {
    std::vector<int> list;
    list.reserve(static_cast<size_t>(size * size));
    for (int i = 0; i < size; ++i) {
        int num = 1023 - i * 32;
        for (int j = 0; j < size; ++j) {
            list.push_back(num--);
        }
    }
    std::sort(list.begin(), list.end());
    return list;
}

int quadrant_size(java::Dimension dim, bool new_gen) {
    switch (dim) {
        case java::Dimension::Overworld: return new_gen ? 32 : 27;
        case java::Dimension::Nether: return new_gen ? 11 : 9;
        case java::Dimension::TheEnd: return 32;
    }
    return 27;
}

} // namespace

std::vector<int> select_quadrant_chunks(java::Dimension dim, int rx, int rz, bool new_gen) {
    const int size = quadrant_size(dim, new_gen);
    if (rx == 0 && rz == 0) return quadrant_top_left(size);
    if (rx == 0 && rz == -1) return quadrant_bottom_left(size);
    if (rx == -1 && rz == 0) return quadrant_top_right(size);
    if (rx == -1 && rz == -1) return quadrant_bottom_right(size);
    return {};
}

void ConsoleRegionWriter::set_chunk(int index, std::vector<uint8_t> payload) {
    if (index < 0 || index >= static_cast<int>(kChunkCount)) {
        throw std::out_of_range("ConsoleRegionWriter::set_chunk: index out of range");
    }
    chunks_[static_cast<size_t>(index)] = std::move(payload);
}

std::vector<uint8_t> ConsoleRegionWriter::build() const {
    // 8192-byte region header: 4096-byte location table (sector 0) + 4096-byte timestamp table (sector 1).
    std::vector<uint8_t> out(2 * kSectorBytes, 0);
    const std::time_t now = std::time(nullptr);
    const uint32_t ts = (now > 0) ? static_cast<uint32_t>(now) : 1u;

    for (size_t i = 0; i < kChunkCount; ++i) {
        const auto& payload = chunks_[i];
        if (payload.empty()) {
            continue;
        }
        const uint32_t sector_offset = static_cast<uint32_t>(out.size() / kSectorBytes);
        const size_t rem = payload.size() % kSectorBytes;
        const size_t pad = (rem == 0) ? 0 : (kSectorBytes - rem);
        const uint8_t sector_count = static_cast<uint8_t>((payload.size() + pad) / kSectorBytes);

        out.insert(out.end(), payload.begin(), payload.end());
        out.insert(out.end(), pad, 0);

        const size_t hdr = i * 4;
        out[hdr] = static_cast<uint8_t>((sector_offset >> 16) & 0xFF);
        out[hdr + 1] = static_cast<uint8_t>((sector_offset >> 8) & 0xFF);
        out[hdr + 2] = static_cast<uint8_t>(sector_offset & 0xFF);
        out[hdr + 3] = sector_count;

        const size_t ts_off = kSectorBytes + i * 4;
        out[ts_off] = static_cast<uint8_t>((ts >> 24) & 0xFF);
        out[ts_off + 1] = static_cast<uint8_t>((ts >> 16) & 0xFF);
        out[ts_off + 2] = static_cast<uint8_t>((ts >> 8) & 0xFF);
        out[ts_off + 3] = static_cast<uint8_t>(ts & 0xFF);
    }

    return out;
}

} // namespace world_converter::legacy_console
