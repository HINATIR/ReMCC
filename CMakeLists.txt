cmake_minimum_required(VERSION 3.20)
project(ReMCC VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /utf-8)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

set(wxBUILD_SHARED OFF CACHE BOOL "" FORCE)
set(wxBUILD_TESTS OFF CACHE BOOL "" FORCE)
set(wxBUILD_SAMPLES OFF CACHE BOOL "" FORCE)

add_subdirectory(third_party/wxWidgets EXCLUDE_FROM_ALL)

add_subdirectory(src/WorldConverter.Core)
add_subdirectory(src/WorldConverter.NBT)
add_subdirectory(src/WorldConverter.BlockMapping)
add_subdirectory(src/WorldConverter.Java)
add_subdirectory(src/WorldConverter.LegacyConsole)
add_subdirectory(src/WorldConverter.SaveFormat)
add_subdirectory(src/WorldConverter.CLI)
add_subdirectory(src/WorldConverter.GUI)

enable_testing()
add_subdirectory(tests/WorldConverter.Tests)
