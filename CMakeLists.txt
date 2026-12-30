cmake_minimum_required(VERSION 3.19)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(STANDALONE "Build pinned Mango and Iris from source" OFF)
if(STANDALONE)
    include(cmake/standalone.cmake)
endif()

project(ifap LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

file(GLOB sources
    "source/*.cpp"
    "source/*.hpp"
    "source/render/*.cpp"
    "source/render/*.hpp"
    "source/render/*/*.cpp"
    "source/render/*/*.hpp"
    "source/resource/ifap.rc"
)

add_executable(ifap WIN32 ${sources})

target_include_directories(ifap PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/source)

if(APPLE)
    enable_language(OBJCXX)
    target_sources(ifap PRIVATE source/trash_mac.mm)
    target_link_libraries(ifap PRIVATE "-framework Foundation")
    set_target_properties(ifap PROPERTIES OBJCXX_STANDARD 20)
elseif(WIN32)
    target_link_libraries(ifap PRIVATE ole32 shell32 uuid)
endif()

if(MSVC)
    target_compile_options(ifap PRIVATE
        /utf-8 /W3
        $<$<CONFIG:Release>:/Ox>
    )
    target_compile_definitions(ifap PRIVATE UNICODE _UNICODE)
else()
    target_compile_options(ifap PRIVATE
        -Wall
        $<$<CONFIG:Release>:-O3>
    )
    if(NOT WIN32)
        target_compile_options(ifap PRIVATE -Wno-switch)
    endif()
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|i[3-6]86)$")
        target_compile_options(ifap PRIVATE -mavx)
    endif()
endif()

if(STANDALONE)
    add_standalone_libraries(OFF)
    set(compressor_arg "-DMANGO_COMPRESS=$<TARGET_FILE:mango-compress>")
else()
    find_package(mango REQUIRED)
    find_package(iris 0.1 CONFIG REQUIRED)
endif()
target_link_libraries(ifap PRIVATE mango::mango iris::iris)

# Hand-off zip for Windows drops: exe, runtime DLLs, and packed assets.
# Installed builds use mango-compress on PATH. Each run replaces build/zip and build/ifap.zip.
if(WIN32)
    add_custom_target(zip
        COMMAND ${CMAKE_COMMAND}
            -DIFAP_EXE=$<TARGET_FILE:ifap>
            -DIFAP_BUILD_DIR=$<TARGET_FILE_DIR:ifap>
            -DIFAP_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/data
            -DIFAP_STAGE_DIR=${CMAKE_CURRENT_BINARY_DIR}/zip
            -DIFAP_ZIP_FILE=${CMAKE_CURRENT_BINARY_DIR}/ifap.zip
            ${compressor_arg}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/zip_windows.cmake
        DEPENDS ifap
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        COMMENT "Creating ifap.zip"
        VERBATIM
    )
endif()

message(STATUS "Compiler: ${CMAKE_CXX_COMPILER_ID}")
message(STATUS "Build: ${CMAKE_BUILD_TYPE}")
