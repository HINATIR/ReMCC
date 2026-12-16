add_executable(remcc_cli
    main.cpp
)
target_link_libraries(remcc_cli
    PRIVATE
        WorldConverter.Core
        WorldConverter.NBT
        WorldConverter.BlockMapping
        WorldConverter.Java
        WorldConverter.LegacyConsole
        WorldConverter.SaveFormat
)

set_target_properties(remcc_cli PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/Release"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/Release"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/Release"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/Release"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}/Release"
)
