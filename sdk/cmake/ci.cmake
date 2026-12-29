# Based on the LiberNT sources (sdk/cmake/ci.cmake)
# Copyright 2026 Ahmed ARIF
# SPDX-License-Identifier: GPL-2.0-or-later

# The kernel carries the SHA-256 of the drivers that this same build installs, so
# that it recognizes them by their contents, whatever their name and place are.
find_program(NT6_PYTHON NAMES python3 python NO_CMAKE_FIND_ROOT_PATH)
if(NOT NT6_PYTHON)
    message(FATAL_ERROR "NT6_DRIVER_SIGNING needs Python 3")
endif()

get_property(_ci_targets GLOBAL PROPERTY CI_SYSTEM_TARGETS)
list(REMOVE_DUPLICATES _ci_targets)
list(SORT _ci_targets)
set(_ci_files "")
set(_ci_inputs "")
foreach(_ci_target IN LISTS _ci_targets)
    get_target_property(_ci_type ${_ci_target} REACTOS_MODULE_TYPE)
    get_target_property(_ci_source ${_ci_target} SOURCE_DIR)
    # win32k loads the keyboard layouts like the drivers
    if((_ci_type IN_LIST KERNEL_MODULE_TYPES AND NOT _ci_type STREQUAL "kernel") OR
       _ci_source STREQUAL "${REACTOS_SOURCE_DIR}/dll/keyboard")
        list(APPEND _ci_files "$<TARGET_FILE:${_ci_target}>")
        string(APPEND _ci_inputs "$<TARGET_FILE:${_ci_target}>\n")
    endif()
endforeach()

file(GENERATE OUTPUT "${REACTOS_BINARY_DIR}/sdk/lib/ci/ci_catalog.txt" CONTENT "${_ci_inputs}")
add_custom_command(
    OUTPUT "${REACTOS_BINARY_DIR}/sdk/lib/ci/ci_catalog.h"
    COMMAND "${NT6_PYTHON}" "${REACTOS_SOURCE_DIR}/sdk/lib/ci/catalog.py"
        "${REACTOS_BINARY_DIR}/sdk/lib/ci/ci_catalog.txt"
        "${REACTOS_BINARY_DIR}/sdk/lib/ci/ci_catalog.h"
    DEPENDS ${_ci_files} "${REACTOS_BINARY_DIR}/sdk/lib/ci/ci_catalog.txt" "${REACTOS_SOURCE_DIR}/sdk/lib/ci/catalog.py"
    COMMENT "Cataloging the drivers of the system"
    VERBATIM)
add_custom_target(ci_catalog DEPENDS "${REACTOS_BINARY_DIR}/sdk/lib/ci/ci_catalog.h")
foreach(_ci_kernel ntoskrnl ntkrnlmp)
    add_dependencies(${_ci_kernel} ci_catalog)
    target_compile_definitions(${_ci_kernel} PRIVATE NT6_DRIVER_SIGNING)
    target_include_directories(${_ci_kernel} PRIVATE "${REACTOS_BINARY_DIR}/sdk/lib/ci")
    target_link_libraries(${_ci_kernel} ci)
endforeach()
