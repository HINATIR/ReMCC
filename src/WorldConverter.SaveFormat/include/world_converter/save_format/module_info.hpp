#pragma once
#include <string_view>

namespace world_converter::save_format {

/// Returns the module identifier for WorldConverter.SaveFormat.
std::string_view module_name() noexcept;

} // namespace world_converter::save_format
