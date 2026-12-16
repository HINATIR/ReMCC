add_library(WorldConverter.Core STATIC
    src/module_info.cpp
    src/rle.cpp
    src/compression.cpp
)
target_include_directories(WorldConverter.Core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
