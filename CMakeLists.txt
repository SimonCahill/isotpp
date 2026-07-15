cmake_minimum_required(VERSION 3.16)

project(isotpp LANGUAGES CXX VERSION 1.0 DESCRIPTION "A C++ implementation of the ISOTP CAN transmission protocol")
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED True)
set(CMAKE_CXX_EXTENSIONS OFF)

set(ISOTPP_SOURCES
    src/isotpp.cpp
    src/types/isotp_frames.cpp
)

option(isotpp_BUILD_STATIC "Build a static library" OFF)
option(isotpp_BUILD_TEST "Build the test suite" OFF)
option(isotpp_DEBUG "Build without optimisation and with debug symbols" OFF)
option(isotpp_SUPER_OPTIMISED "Build with -O3" OFF)
option(isotpp_ENABLE_COVERAGE "Instrument GCC builds for gcov coverage" OFF)

if (isotpp_BUILD_STATIC)
    add_library(${PROJECT_NAME} STATIC ${ISOTPP_SOURCES})
else()
    add_library(${PROJECT_NAME} SHARED ${ISOTPP_SOURCES})
endif()

if (WIN32 AND NOT isotpp_BUILD_STATIC)
    set_target_properties(${PROJECT_NAME} PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
endif()

if (isotpp_ENABLE_COVERAGE)
    if (NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        message(FATAL_ERROR "Coverage instrumentation currently requires GCC")
    endif()
    target_compile_options(${PROJECT_NAME} PRIVATE --coverage -O0 -g)
    target_link_options(${PROJECT_NAME} PRIVATE --coverage)
endif()

if (isotpp_DEBUG)
    target_compile_definitions(${PROJECT_NAME} PRIVATE DEBUG _DEBUG isotpp_DEBUG)
    if (MSVC)
        target_compile_options(${PROJECT_NAME} PRIVATE /Od /Zi)
    else()
        target_compile_options(${PROJECT_NAME} PRIVATE -O0 -g)
    endif()
elseif(isotpp_SUPER_OPTIMISED)
    if (MSVC)
        target_compile_options(${PROJECT_NAME} PRIVATE /O2)
    else()
        target_compile_options(${PROJECT_NAME} PRIVATE -O3)
    endif()
endif()

target_include_directories(${PROJECT_NAME}
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

find_package(Threads REQUIRED)
target_link_libraries(${PROJECT_NAME} PUBLIC Threads::Threads)

if (isotpp_BUILD_TEST)
    enable_testing()
    add_executable(isotpp_tests tests/test_isotpp.cpp)
    target_link_libraries(isotpp_tests PRIVATE isotpp)
    add_executable(isotpp_windows_macro_compatibility tests/test_windows_macro_compatibility.cpp)
    target_include_directories(isotpp_windows_macro_compatibility PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    if (isotpp_ENABLE_COVERAGE)
        target_compile_options(isotpp_tests PRIVATE --coverage -O0 -g)
        target_link_options(isotpp_tests PRIVATE --coverage)
    endif()
    add_test(NAME isotpp_tests COMMAND isotpp_tests)
    add_test(NAME isotpp_windows_macro_compatibility COMMAND isotpp_windows_macro_compatibility)
endif()
