cmake_minimum_required(VERSION 4.4)

# Turns on `import std;`, experimental in CMake 4.4.
set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "f35a9ac6-8463-4d38-8eec-5d6008153e7d")

project(ki_consumer LANGUAGES CXX)

# As ki sets them: every module in a program, `std` included, must be compiled alike.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_MODULE_STD ON)

find_package(ki CONFIG REQUIRED)

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE ki::ki ki::access_log ki::log ki::test)
