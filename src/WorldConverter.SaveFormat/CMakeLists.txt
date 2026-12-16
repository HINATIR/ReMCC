add_library(WorldConverter.SaveFormat STATIC
    src/module_info.cpp
    src/wiiu_save.cpp
    src/wiiu_ext.cpp
)
target_include_directories(WorldConverter.SaveFormat
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(WorldConverter.SaveFormat
    PUBLIC
        WorldConverter.Core
        WorldConverter.NBT
)
