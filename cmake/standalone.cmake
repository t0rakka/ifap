# Pinned public archives. Update each commit and its archive SHA-256 together.
include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
if(POLICY CMP0168)
    cmake_policy(SET CMP0168 NEW)
endif()

# Populate before project() so the vcpkg toolchain sees Mango's manifest.
# Defer add_subdirectory until compilers are enabled and exclude install rules.
function(fetch_source name revision checksum)
    FetchContent_Declare(${name}
        URL "https://codeload.github.com/t0rakka/${name}/tar.gz/${revision}"
        URL_HASH "SHA256=${checksum}"
        SOURCE_SUBDIR _defer_configuration)
    FetchContent_MakeAvailable(${name})
    set(${name}_SOURCE_DIR "${${name}_SOURCE_DIR}" PARENT_SCOPE)
    set(${name}_BINARY_DIR "${${name}_BINARY_DIR}" PARENT_SCOPE)
endfunction()

fetch_source(mango 55d89b7fab13931aee2bf2264e1f28ef84c66f87
    91cd469720dcaeff16509229967a0b35514f45e1e6b5e224bf4f3fd47849f4bf)
fetch_source(iris 53b25d72ec8415f7e75e8e28bc1c4678f092a4cc
    9ad5a39067838ff8af21180f2785b36b158348e97ba29e009bac43c13ad7a492)

if(VCPKG_MANIFEST_MODE)
    set(VCPKG_MANIFEST_DIR "${mango_SOURCE_DIR}" CACHE PATH "Pinned Mango manifest" FORCE)
    set(VCPKG_MANIFEST_NO_DEFAULT_FEATURES ON CACHE BOOL "Skip Mango examples")
    set(VCPKG_MANIFEST_FEATURES "base;image;vulkan" CACHE STRING "Mango dependencies")
endif()

function(add_standalone_libraries audio)
    # Iris exports installed targets by default. This build only needs build-tree targets.
    set(CMAKE_SKIP_INSTALL_RULES ON)
    set(BUILD_SHARED_LIBS OFF)
    set(MANGO_BUILD_WINDOW ON)
    set(MANGO_BUILD_VULKAN ON)
    set(MANGO_BUILD_AUDIO ${audio})
    set(MANGO_BUILD_TOOLS ON)
    add_subdirectory("${mango_SOURCE_DIR}" "${mango_BINARY_DIR}" EXCLUDE_FROM_ALL)
    # Static archives leave final linking to the app. Mango's private codec
    # search paths include pkg-config locations outside standard linker paths.
    get_target_property(codec_dirs mango-image LINK_DIRECTORIES)
    if(codec_dirs)
        target_link_directories(mango-image INTERFACE ${codec_dirs})
    endif()
    if(NOT TARGET mango::vulkan)
        message(FATAL_ERROR "Vulkan headers and loader are required. See README.md.")
    endif()
    add_subdirectory("${iris_SOURCE_DIR}" "${iris_BINARY_DIR}" EXCLUDE_FROM_ALL)
endfunction()
