if(WIN32)
    add_executable(remcc_gui WIN32 main.cpp)
else()
    add_executable(remcc_gui main.cpp)
endif()

target_link_libraries(remcc_gui PRIVATE
    WorldConverter.Core
    WorldConverter.NBT
    WorldConverter.BlockMapping
    WorldConverter.Java
    WorldConverter.LegacyConsole
    WorldConverter.SaveFormat
    wx::core
    wx::base
)

set_target_properties(remcc_gui PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/Release"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/Release"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/Release"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/Release"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}/Release"
)
