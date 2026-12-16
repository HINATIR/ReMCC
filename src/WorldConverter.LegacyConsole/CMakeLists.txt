add_library(WorldConverter.LegacyConsole STATIC
    src/module_info.cpp
    src/tu17_converter.cpp
    src/console_region.cpp
    src/entity_converter.cpp
    src/level_dat_converter.cpp
)
target_include_directories(WorldConverter.LegacyConsole
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(WorldConverter.LegacyConsole
    PUBLIC
        WorldConverter.Core
        WorldConverter.NBT
        WorldConverter.BlockMapping
        WorldConverter.Java
)
