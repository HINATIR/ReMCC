add_library(WorldConverter.NBT STATIC
    src/module_info.cpp
    src/nbt.cpp
)
target_include_directories(WorldConverter.NBT
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(WorldConverter.NBT
    PUBLIC
        WorldConverter.Core
)
