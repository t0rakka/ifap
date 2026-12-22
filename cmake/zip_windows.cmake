# Rebuild the Windows drop folder and zip from scratch.
# Invoked by the zip target. Expects:
#   IFAP_EXE, IFAP_BUILD_DIR, IFAP_DATA_DIR, IFAP_STAGE_DIR, IFAP_ZIP_FILE

if(NOT IFAP_EXE OR NOT IFAP_BUILD_DIR OR NOT IFAP_DATA_DIR OR NOT IFAP_STAGE_DIR OR NOT IFAP_ZIP_FILE)
    message(FATAL_ERROR "zip_windows.cmake is missing a required path.")
endif()

find_program(MANGO_COMPRESS mango-compress)
if(NOT MANGO_COMPRESS)
    message(FATAL_ERROR "mango-compress was not found on PATH.")
endif()

file(REMOVE_RECURSE "${IFAP_STAGE_DIR}")
file(REMOVE "${IFAP_ZIP_FILE}")
file(MAKE_DIRECTORY "${IFAP_STAGE_DIR}")

if(NOT EXISTS "${IFAP_EXE}")
    message(FATAL_ERROR "ifap executable is missing: ${IFAP_EXE}")
endif()

file(COPY "${IFAP_EXE}" DESTINATION "${IFAP_STAGE_DIR}")

file(GLOB runtime_dlls "${IFAP_BUILD_DIR}/*.dll")
if(NOT runtime_dlls)
    message(FATAL_ERROR "No DLLs found next to ifap.exe in ${IFAP_BUILD_DIR}")
endif()
file(COPY ${runtime_dlls} DESTINATION "${IFAP_STAGE_DIR}")

set(hbs "${IFAP_STAGE_DIR}/ifap.hbs")
execute_process(
    COMMAND "${MANGO_COMPRESS}" --method zstd --level 10 --output "${hbs}" "${IFAP_DATA_DIR}"
    RESULT_VARIABLE compress_result
    OUTPUT_VARIABLE compress_output
    ERROR_VARIABLE compress_error
)
if(NOT compress_result EQUAL 0 OR NOT EXISTS "${hbs}")
    message(FATAL_ERROR "mango-compress failed (${compress_result}):\n${compress_output}\n${compress_error}")
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" -E tar cf "${IFAP_ZIP_FILE}" --format=zip .
    WORKING_DIRECTORY "${IFAP_STAGE_DIR}"
    RESULT_VARIABLE zip_result
)
if(NOT zip_result EQUAL 0 OR NOT EXISTS "${IFAP_ZIP_FILE}")
    message(FATAL_ERROR "Failed to create ${IFAP_ZIP_FILE}")
endif()

message(STATUS "Wrote ${IFAP_ZIP_FILE}")
