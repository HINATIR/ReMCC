add_executable(WorldConverter.Tests
    test_main.cpp
)
target_link_libraries(WorldConverter.Tests
    PRIVATE
        WorldConverter.Core
        WorldConverter.NBT
        WorldConverter.BlockMapping
        WorldConverter.Java
        WorldConverter.LegacyConsole
        WorldConverter.SaveFormat
)

add_test(NAME WorldConverter.ModuleSmokeTests COMMAND WorldConverter.Tests)
