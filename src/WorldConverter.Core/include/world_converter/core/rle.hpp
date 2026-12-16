#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace world_converter::core {

/// Encodes data using MCCToolChest's 0xFF-escaped Run-Length Encoding (FDmXjDMMsth).
std::vector<uint8_t> encode_rle_ff(std::span<const uint8_t> input);

/// Decodes data compressed with encode_rle_ff (MNZXjXRVhYm).
std::vector<uint8_t> decode_rle_ff(std::span<const uint8_t> input);

} // namespace world_converter::core
