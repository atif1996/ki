cmake_minimum_required(VERSION 4.4)

# Turns on `import std;`, experimental in CMake 4.4.
set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "f35a9ac6-8463-4d38-8eec-5d6008153e7d")

project(ki_subproject_check LANGUAGES CXX)

# As ki sets them: every module in a program, `std` included, must be compiled alike.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_MODULE_STD ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")

add_subdirectory("${KI_SOURCE_DIR}" ki)

if(TARGET ki_tests OR TARGET ki_integration_tests)
  message(FATAL_ERROR "ki built its test suite while used as a subproject")
endif()

add_executable(subproject_check "${KI_SOURCE_DIR}/tests/consumer/main.cpp")
target_link_libraries(subproject_check PRIVATE ki::ki ki::access_log ki::log ki::test)
