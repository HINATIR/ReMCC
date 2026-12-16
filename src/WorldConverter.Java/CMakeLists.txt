add_library(WorldConverter.Java STATIC
    src/module_info.cpp
    src/world_directory.cpp
    src/mca_file.cpp
    src/anvil_chunk.cpp
)
target_include_directories(WorldConverter.Java
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(WorldConverter.Java
    PUBLIC
        WorldConverter.Core
        WorldConverter.NBT
)
