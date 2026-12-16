#include "world_converter/core/rle.hpp"

#include <algorithm>
#include <stdexcept>

namespace world_converter::core {

std::vector<uint8_t> encode_rle_ff(std::span<const uint8_t> input) {
    std::vector<uint8_t> out;
    out.reserve(input.size());

    size_t i = 0;
    while (i < input.size()) {
        const uint8_t b = input[i];
        size_t run = 1;
        while (i + run < input.size() && input[i + run] == b && run < 256) {
            ++run;
        }

        if (b == 0xFF) {
            if (run <= 3) {
                // count = run - 1 (0, 1, or 2) -> decoder repeats 0xFF (count + 1) times.
                out.push_back(0xFF);
                out.push_back(static_cast<uint8_t>(run - 1));
            } else {
                // count >= 3 -> decoder reads explicit value byte.
                out.push_back(0xFF);
                out.push_back(static_cast<uint8_t>(run - 1));
                out.push_back(0xFF);
            }
            i += run;
        } else if (run >= 4) {
            out.push_back(0xFF);
            out.push_back(static_cast<uint8_t>(run - 1));
            out.push_back(b);
            i += run;
        } else {
            out.push_back(b);
            ++i;
        }
    }
    return out;
}

std::vector<uint8_t> decode_rle_ff(std::span<const uint8_t> input) {
    std::vector<uint8_t> out;
    out.reserve(input.size());

    size_t i = 0;
    while (i < input.size()) {
        const uint8_t b = input[i++];
        if (b != 0xFF) {
            out.push_back(b);
            continue;
        }
        if (i >= input.size()) {
            throw std::runtime_error("decode_rle_ff: truncated escape sequence");
        }
        const uint8_t count = input[i++];
        uint8_t value = 0xFF;
        if (count >= 3) {
            if (i >= input.size()) {
                throw std::runtime_error("decode_rle_ff: truncated run value");
            }
            value = input[i++];
        }
        out.insert(out.end(), static_cast<size_t>(count) + 1, value);
    }
    return out;
}

} // namespace world_converter::core
