add_library(WorldConverter.BlockMapping STATIC
    src/module_info.cpp
    src/block_mapper.cpp
)
target_include_directories(WorldConverter.BlockMapping
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(WorldConverter.BlockMapping
    PUBLIC
        WorldConverter.Core
)
