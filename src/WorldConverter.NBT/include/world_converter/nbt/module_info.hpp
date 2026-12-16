#pragma once
#include <string_view>

namespace world_converter::nbt {

/// Returns the module identifier for WorldConverter.NBT.
std::string_view module_name() noexcept;

} // namespace world_converter::nbt
